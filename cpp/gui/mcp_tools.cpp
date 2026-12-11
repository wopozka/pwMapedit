#include "mcp_tools.hpp"

#include <QBuffer>
#include <QCoreApplication>
#include <QGraphicsItem>
#include <QJsonDocument>
#include <QPixmap>
#include <QRegularExpression>
#include <QUndoCommand>
#include <QUndoStack>
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <set>
#include <stdexcept>
#include <unordered_map>

#include "commands.hpp"
#include "map_items.hpp"
#include "map_scene.hpp"
#include "map_view.hpp"
#include "misc.hpp"
#include "type_names.hpp"

namespace pwm::gui {

namespace {

// Blad wykonania narzedzia - wraca do agenta jako wynik z isError, zeby mogl poprawic wywolanie.
struct ToolError : std::runtime_error {
    explicit ToolError(const QString& text) : std::runtime_error(text.toStdString()) {}
};

constexpr int DEFAULT_LIMIT = 50;
constexpr int MAX_LIMIT = 500;
constexpr int MAX_GET = 50;
constexpr int MAX_BATCH = 1000;
constexpr int MAX_DATA_LEVEL = 4;  // MapObject::set_data czyta Data0..Data4
// Precyzja rekordu przy przebudowie obiektu - jak w MapScene::create_object: cyfry powyzej 6 nie podnosza
// precyzji zapisu mapy, a przebudowa nie zaokragla wspolrzednych.
constexpr int RECORD_PRECISION = 10;

const char* INSTRUCTIONS =
    "pwMapEdit – edytor map w formacie Polish Map (MP, cGPSmapper/UMP). Narzędzia działają na mapie otwartej "
    "w oknie programu: użytkownik widzi zmiany od razu, a każde wywołanie zmieniające mapę to jedna komenda "
    "undo (Ctrl+Z w programie albo narzędzie undo). Współrzędne: [lat, lon] w WGS84, obwiednie: "
    "[south, west, north, east]. Typy obiektów to kody Garmin (np. 0x2f06) – szukaj ich narzędziem list_types. "
    "Zacznij od map_info; obiekty znajdziesz przez query_objects, pełne rekordy MP przez get_objects, efekt "
    "sprawdzisz narzędziem screenshot. Zapis pliku należy do użytkownika.";

// Definicje narzedzi (tools/list). Opisy sa dla agenta - mowia, jak wolac narzedzie.
const char* TOOL_DEFINITIONS = R"json([
{
  "name": "map_info",
  "title": "Informacje o mapie",
  "description": "Plik, projekcja, precyzja współrzędnych, liczba obiektów, obwiednia mapy i widocznego obszaru, bieżący poziom mapy (0-4), sekcja [IMG ID] nagłówka (m.in. Levels) i stan undo.",
  "inputSchema": {"type": "object", "properties": {}},
  "annotations": {"readOnlyHint": true}
},
{
  "name": "list_types",
  "title": "Typy obiektów",
  "description": "Kody typów (Type) z nazwami dla danego rodzaju obiektu. Szukanie po fragmencie nazwy, kategorii, aliasu albo kodu, bez rozróżniania wielkości liter.",
  "inputSchema": {
    "type": "object",
    "properties": {
      "kind": {"type": "string", "enum": ["poi", "polyline", "polygon"]},
      "query": {"type": "string", "description": "fragment nazwy, kategorii, aliasu albo kodu, np. \"stacja\" albo \"0x2f\""},
      "limit": {"type": "integer", "minimum": 1, "maximum": 500, "default": 50}
    },
    "required": ["kind"]
  },
  "annotations": {"readOnlyHint": true}
},
{
  "name": "query_objects",
  "title": "Szukaj obiektów",
  "description": "Obiekty, których obwiednia przecina bbox (domyślnie widoczny obszar mapy). Zwraca id, rodzaj, typ, etykietę, poziomy Data, liczbę węzłów i obwiednię - bez współrzędnych (te daje get_objects). Wyniki stronicowane: offset i limit, next_offset wskazuje następną stronę.",
  "inputSchema": {
    "type": "object",
    "properties": {
      "bbox": {"type": "array", "items": {"type": "number"}, "minItems": 4, "maxItems": 4, "description": "[south, west, north, east]"},
      "kind": {"type": "string", "enum": ["poi", "polyline", "polygon"]},
      "type": {"type": ["string", "integer"], "description": "kod typu, np. \"0x6\""},
      "label": {"type": "string", "description": "fragment etykiety (Label), bez rozróżniania wielkości liter"},
      "limit": {"type": "integer", "minimum": 1, "maximum": 500, "default": 50},
      "offset": {"type": "integer", "minimum": 0, "default": 0}
    }
  },
  "annotations": {"readOnlyHint": true}
},
{
  "name": "get_objects",
  "title": "Rekordy obiektów",
  "description": "Pełne rekordy MP obiektów: pola i współrzędne DataN (w precyzji mapy). Najwyżej 50 obiektów naraz.",
  "inputSchema": {
    "type": "object",
    "properties": {
      "ids": {"type": "array", "items": {"type": "integer"}, "minItems": 1, "maxItems": 50}
    },
    "required": ["ids"]
  },
  "annotations": {"readOnlyHint": true}
},
{
  "name": "add_objects",
  "title": "Dodaj obiekty",
  "description": "Dodaje nowe obiekty; całe wywołanie to jedna komenda undo. coords: dla POI [lat, lon]; dla polilinii [[lat, lon], ...] (co najmniej 2 węzły); dla polygonu [[lat, lon], ...] (co najmniej 3 węzły, bez powtarzania pierwszego na końcu) albo kilka części [[[lat, lon], ...], ...] (dziury to osobne części). fields: dodatkowe pola rekordu MP, np. {\"EndLevel\": 1, \"DirIndicator\": 1, \"RouteParam\": \"3,0,0,0,0,0,0,0,0,0,0,0\", \"StreetDesc\": \"...\"}. Zwraca id nowych obiektów.",
  "inputSchema": {
    "type": "object",
    "properties": {
      "objects": {
        "type": "array",
        "minItems": 1,
        "maxItems": 1000,
        "items": {
          "type": "object",
          "properties": {
            "kind": {"type": "string", "enum": ["poi", "polyline", "polygon"]},
            "type": {"type": ["string", "integer"], "description": "kod typu, np. \"0x2f06\""},
            "coords": {"type": "array", "description": "[lat, lon] albo [[lat, lon], ...] albo [[[lat, lon], ...], ...]"},
            "level": {"type": "integer", "minimum": 0, "maximum": 4, "default": 0, "description": "poziom Data (Data0 - najdokładniejszy)"},
            "label": {"type": "string"},
            "fields": {"type": "object", "description": "pola rekordu MP: nazwa -> wartość"}
          },
          "required": ["kind", "type", "coords"]
        }
      }
    },
    "required": ["objects"]
  }
},
{
  "name": "update_objects",
  "title": "Zmień obiekty",
  "description": "Zmienia istniejące obiekty; całe wywołanie to jedna komenda undo. Dla każdego obiektu: type, label (null usuwa), fields (pola rekordu MP; wartość null usuwa pole), geometry {level, coords} - zastępuje wszystkie części danego poziomu Data (coords jak w add_objects; pusta tablica usuwa poziom; numeracja adresowa i HLevel tego poziomu są wtedy usuwane). Rodzaju obiektu (POI/polilinia/polygon) nie da się zmienić.",
  "inputSchema": {
    "type": "object",
    "properties": {
      "changes": {
        "type": "array",
        "minItems": 1,
        "maxItems": 1000,
        "items": {
          "type": "object",
          "properties": {
            "id": {"type": "integer"},
            "type": {"type": ["string", "integer"]},
            "label": {"type": ["string", "null"]},
            "fields": {"type": "object"},
            "geometry": {
              "type": "object",
              "properties": {
                "level": {"type": "integer", "minimum": 0, "maximum": 4},
                "coords": {"type": "array"}
              },
              "required": ["level", "coords"]
            }
          },
          "required": ["id"]
        }
      }
    },
    "required": ["changes"]
  }
},
{
  "name": "delete_objects",
  "title": "Usuń obiekty",
  "description": "Usuwa obiekty (jedna komenda undo).",
  "inputSchema": {
    "type": "object",
    "properties": {
      "ids": {"type": "array", "items": {"type": "integer"}, "minItems": 1, "maxItems": 1000}
    },
    "required": ["ids"]
  },
  "annotations": {"destructiveHint": true}
},
{
  "name": "undo",
  "title": "Cofnij",
  "description": "Cofa ostatnie komendy ze stosu undo programu (także zmiany użytkownika). Zwraca opisy cofniętych komend.",
  "inputSchema": {
    "type": "object",
    "properties": {"steps": {"type": "integer", "minimum": 1, "maximum": 100, "default": 1}}
  }
},
{
  "name": "redo",
  "title": "Ponów",
  "description": "Ponawia cofnięte komendy.",
  "inputSchema": {
    "type": "object",
    "properties": {"steps": {"type": "integer", "minimum": 1, "maximum": 100, "default": 1}}
  }
},
{
  "name": "show",
  "title": "Pokaż na mapie",
  "description": "Przesuwa i skaluje widok, żeby pokazać obiekty (ids) albo obszar (bbox). Obiekty z ids są zaznaczane, chyba że select=false.",
  "inputSchema": {
    "type": "object",
    "properties": {
      "ids": {"type": "array", "items": {"type": "integer"}, "maxItems": 1000},
      "bbox": {"type": "array", "items": {"type": "number"}, "minItems": 4, "maxItems": 4, "description": "[south, west, north, east]"},
      "select": {"type": "boolean", "default": true}
    }
  }
},
{
  "name": "screenshot",
  "title": "Zrzut widoku",
  "description": "Obraz PNG widocznego obszaru mapy (to, co widzi użytkownik) z obwiednią widoku - do sprawdzenia efektu.",
  "inputSchema": {
    "type": "object",
    "properties": {"max_size": {"type": "integer", "minimum": 200, "maximum": 2048, "default": 1024, "description": "najdłuższy bok obrazu w pikselach"}}
  },
  "annotations": {"readOnlyHint": true}
}
])json";

// ---------------------------------------------------------------- tekst i liczby
QString utf8(const std::string& cp1250) { return QString::fromStdString(encoding::cp1250_to_utf8(cp1250)); }

std::string to_cp1250(const QString& text) {
    bool ok = true;
    std::string s = encoding::utf8_to_cp1250(text.toStdString(), &ok);
    if (!ok) throw ToolError(QString("Tekst \"%1\" ma znaki spoza kodowania cp1250 pliku MP").arg(text));
    return s;
}

double round7(double v) { return std::round(v * 1e7) / 1e7; }

QString kind_name(ObjectKind kind) {
    switch (kind) {
        case ObjectKind::Poi: return "poi";
        case ObjectKind::Polyline: return "polyline";
        case ObjectKind::Polygon: return "polygon";
        case ObjectKind::Basic: break;
    }
    return "basic";
}

std::optional<ObjectKind> parse_kind(const QJsonValue& v, const char* name = "kind") {
    if (v.isUndefined() || v.isNull()) return std::nullopt;
    const QString s = v.toString().toLower();
    if (s == "poi") return ObjectKind::Poi;
    if (s == "polyline") return ObjectKind::Polyline;
    if (s == "polygon") return ObjectKind::Polygon;
    throw ToolError(QString("%1: poi, polyline albo polygon").arg(name));
}

ObjectKind required_kind(const QJsonValue& v) {
    if (std::optional<ObjectKind> kind = parse_kind(v)) return *kind;
    throw ToolError("Brak kind (poi, polyline albo polygon)");
}

long long parse_type(const QJsonValue& v) {
    if (v.isDouble()) {
        const double d = v.toDouble();
        if (d >= 0 && d == std::floor(d) && d < 1e12) return static_cast<long long>(d);
    } else if (v.isString()) {
        const QString s = v.toString().trimmed();
        bool ok = false;
        const long long t = s.startsWith("0x", Qt::CaseInsensitive) ? s.mid(2).toLongLong(&ok, 16) : s.toLongLong(&ok);
        if (ok && t >= 0) return t;
    }
    throw ToolError("type: kod typu jako tekst szesnastkowy (np. \"0x2f06\") albo liczba");
}

QString type_hex(long long type) { return "0x" + QString::number(type, 16); }

int int_arg(const QJsonObject& args, const char* name, int def, int min, int max) {
    const QJsonValue v = args.value(name);
    if (v.isUndefined() || v.isNull()) return def;
    const double d = v.toDouble(std::nan(""));
    if (!v.isDouble() || d != std::floor(d) || d < min || d > max)
        throw ToolError(QString("%1: liczba całkowita od %2 do %3").arg(name).arg(min).arg(max));
    return static_cast<int>(d);
}

// Nazwa typu z tabel panelu wlasciwosci (pusta, gdy nieznany).
QString type_name(ObjectKind kind, long long type) {
    using Names = std::unordered_map<long long, QString>;
    static const Names poi = [] {
        Names m;
        for (const PoiTypeName& t : poi_type_names()) m.emplace(t.type, QString::fromUtf8(t.name));
        return m;
    }();
    auto poly = [](const std::vector<PolyTypeName>& table) {
        Names m;
        for (const PolyTypeName& t : table) m.emplace(t.type, QString::fromUtf8(*t.name_pl ? t.name_pl : t.name_en));
        return m;
    };
    static const Names lines = poly(line_type_names());
    static const Names polygons = poly(polygon_type_names());
    const Names* names = kind == ObjectKind::Poi ? &poi : kind == ObjectKind::Polyline ? &lines : &polygons;
    if (kind == ObjectKind::Basic) return {};
    const auto it = names->find(type);
    return it == names->end() ? QString() : it->second;
}

// ---------------------------------------------------------------- geometria
QJsonArray bbox_json(const GeoBBox& b) {
    if (!b.valid) return {};
    return {round7(b.S), round7(b.W), round7(b.N), round7(b.E)};
}

GeoBBox parse_bbox(const QJsonValue& v) {
    const QJsonArray a = v.toArray();
    if (a.size() != 4 || !std::all_of(a.begin(), a.end(), [](const QJsonValue& x) { return x.isDouble(); }))
        throw ToolError("bbox: [south, west, north, east]");
    GeoBBox b;
    b.valid = true;
    b.S = a[0].toDouble();
    b.W = a[1].toDouble();
    b.N = a[2].toDouble();
    b.E = a[3].toDouble();
    if (b.S > b.N || b.W > b.E) throw ToolError("bbox: south <= north i west <= east");
    return b;
}

bool intersects(const GeoBBox& a, const GeoBBox& b) {
    return a.valid && b.valid && a.S <= b.N && b.S <= a.N && a.W <= b.E && b.W <= a.E;
}

using Part = std::vector<GeoPoint>;

GeoPoint parse_point(const QJsonValue& v) {
    const QJsonArray a = v.toArray();
    if (a.size() != 2 || !a[0].isDouble() || !a[1].isDouble())
        throw ToolError("coords: punkt to [lat, lon]");
    const GeoPoint p{a[0].toDouble(), a[1].toDouble()};
    if (std::abs(p.latitude) > 90 || std::abs(p.longitude) > 180)
        throw ToolError(QString("coords: [%1, %2] poza zakresem [lat, lon]").arg(p.latitude).arg(p.longitude));
    return p;
}

// coords: [lat, lon] (jeden punkt), [[lat, lon], ...] (jedna czesc) albo [[[lat, lon], ...], ...] (wiele czesci).
// Pusta tablica - brak czesci (usuniecie poziomu w update_objects).
std::vector<Part> parse_parts(const QJsonValue& v, ObjectKind kind) {
    if (!v.isArray()) throw ToolError("coords: tablica współrzędnych");
    const QJsonArray a = v.toArray();
    std::vector<Part> parts;
    if (a.isEmpty()) return parts;
    if (a[0].isDouble()) {
        parts.push_back({parse_point(a)});
    } else if (a[0].isArray() && !a[0].toArray().isEmpty() && a[0].toArray()[0].isDouble()) {
        Part part;
        for (const QJsonValue& p : a) part.push_back(parse_point(p));
        parts.push_back(std::move(part));
    } else {
        for (const QJsonValue& pv : a) {
            if (!pv.isArray()) throw ToolError("coords: część to [[lat, lon], ...]");
            Part part;
            for (const QJsonValue& p : pv.toArray()) part.push_back(parse_point(p));
            parts.push_back(std::move(part));
        }
    }
    for (Part& part : parts) {
        // polygon jest zamkniety bez powtarzania pierwszego wezla
        if (kind == ObjectKind::Polygon && part.size() > 3 && part.front().latitude == part.back().latitude &&
            part.front().longitude == part.back().longitude)
            part.pop_back();
        const size_t min_nodes = kind == ObjectKind::Poi ? 1 : kind == ObjectKind::Polyline ? 2 : 3;
        if (part.size() < min_nodes)
            throw ToolError(QString("coords: %1 wymaga co najmniej %2 węzłów w części").arg(kind_name(kind)).arg(min_nodes));
    }
    if (kind == ObjectKind::Poi && (parts.size() != 1 || parts.front().size() != 1))
        throw ToolError("coords: POI to jeden punkt [lat, lon]");
    return parts;
}

std::string data_line(int level, const Part& part) {
    std::string line = "Data" + std::to_string(level) + "=";
    for (size_t i = 0; i < part.size(); ++i) {
        if (i) line += ',';
        line += QString::asprintf("(%.10f,%.10f)", part[i].latitude, part[i].longitude).toStdString();
    }
    return line;
}

// ---------------------------------------------------------------- rekord MP
std::string line_key(const std::string& line) {
    if (line.empty() || line[0] == ';' || line[0] == '[') return {};
    const size_t eq = line.find('=');
    return eq == std::string::npos ? std::string() : line.substr(0, eq);
}

const QRegularExpression& geometry_key_re() {
    static const QRegularExpression re("^(Data|Numbers|HLevel)\\d+$", QRegularExpression::CaseInsensitiveOption);
    return re;
}

bool is_geometry_line(const std::string& line) {
    const std::string key = line_key(line);
    return !key.empty() && geometry_key_re().match(QString::fromStdString(key)).hasMatch();
}

bool same_key(const std::string& a, const std::string& b) {
    return a.size() == b.size() && QString::fromStdString(a).compare(QString::fromStdString(b), Qt::CaseInsensitive) == 0;
}

// Nazwa pola w pisowni, ktora rozumie MapObject::set_data (agent moze napisac "label" albo "endlevel").
std::string canonical_key(const QString& key) {
    static const char* KNOWN[] = {"Type",      "Label",      "Label2",     "Label3", "EndLevel",
                                  "DirIndicator", "RouteParam", "StreetDesc", "HouseNumber", "Phone"};
    for (const char* known : KNOWN)
        if (key.compare(QLatin1String(known), Qt::CaseInsensitive) == 0) return known;
    return key.toStdString();
}

std::string checked_key(const QString& key) {
    if (key.isEmpty() || key.trimmed() != key || key.contains(QRegularExpression("[=;\\[\\]\\r\\n]")))
        throw ToolError(QString("Niepoprawna nazwa pola \"%1\"").arg(key));
    if (geometry_key_re().match(key).hasMatch())
        throw ToolError(QString("Pole %1: współrzędne podaje się w coords albo geometry").arg(key));
    // pola, ktore program czyta, ale nie zapisuje (znany brak - patrz cpp/README.md) - zmiana by przepadla
    static const QRegularExpression unsaved("^(CityName|CountryName|RegionName|CountryCode|ZipCode|DistrictName|RoadID|Nod.*)$",
                                            QRegularExpression::CaseInsensitiveOption);
    if (unsaved.match(key).hasMatch())
        throw ToolError(QString("Pole %1 nie jest zapisywane przez pwMapEdit - zmiana by przepadła").arg(key));
    return canonical_key(key);
}

std::string field_value(const QString& key, const QJsonValue& v) {
    QString text;
    if (v.isString())
        text = v.toString();
    else if (v.isBool())
        text = v.toBool() ? "1" : "0";
    else if (v.isDouble())
        text = v.toDouble() == std::floor(v.toDouble()) ? QString::number(static_cast<long long>(v.toDouble()))
                                                         : QString::number(v.toDouble(), 'g', 15);
    else
        throw ToolError(QString("Pole %1: wartość to tekst, liczba albo null").arg(key));
    if (text.contains('\n') || text.contains('\r')) throw ToolError(QString("Pole %1: wartość bez znaków nowej linii").arg(key));
    return to_cp1250(text);
}

// Ustawia pole (zastepuje wszystkie linie o tej nazwie - pierwsza w jej miejscu) albo je usuwa (brak wartosci).
// Nowe pole trafia przed wspolrzedne.
void set_field(std::vector<std::string>& lines, const std::string& key, const std::optional<std::string>& value) {
    std::optional<size_t> pos;
    for (size_t i = 0; i < lines.size();) {
        if (same_key(line_key(lines[i]), key)) {
            if (!pos) pos = i;
            lines.erase(lines.begin() + static_cast<long>(i));
            continue;
        }
        ++i;
    }
    if (!value) return;
    if (!pos) {
        pos = lines.size();
        for (size_t i = 0; i < lines.size(); ++i)
            if (is_geometry_line(lines[i])) {
                pos = i;
                break;
            }
    }
    lines.insert(lines.begin() + static_cast<long>(*pos), key + "=" + *value);
}

// Zastepuje wszystkie czesci poziomu Data (linie DataN z nastepujacymi po nich Numbers i HLevel) nowymi.
// Zwraca true, gdy usunieto numeracje albo HLevel.
bool replace_level(std::vector<std::string>& lines, int level, const std::vector<Part>& parts) {
    std::vector<std::string> other;
    std::vector<std::pair<int, std::vector<std::string>>> blocks;
    std::optional<size_t> geometry_pos;
    for (const std::string& line : lines) {
        if (!is_geometry_line(line)) {
            other.push_back(line);
            continue;
        }
        if (!geometry_pos) geometry_pos = other.size();
        const std::string key = line_key(line);
        if (QString::fromStdString(key).startsWith("Data", Qt::CaseInsensitive))
            blocks.push_back({std::stoi(key.substr(4)), {line}});
        else if (!blocks.empty())
            blocks.back().second.push_back(line);
    }
    bool dropped = false;
    for (auto it = blocks.begin(); it != blocks.end();) {
        if (it->first == level) {
            dropped = dropped || it->second.size() > 1;
            it = blocks.erase(it);
        } else {
            ++it;
        }
    }
    for (const Part& part : parts) blocks.push_back({level, {data_line(level, part)}});
    if (blocks.empty()) throw ToolError("Obiekt nie może zostać bez współrzędnych");
    std::stable_sort(blocks.begin(), blocks.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    const size_t pos = geometry_pos.value_or(other.size());
    std::vector<std::string> result(other.begin(), other.begin() + static_cast<long>(pos));
    for (const auto& block : blocks) result.insert(result.end(), block.second.begin(), block.second.end());
    result.insert(result.end(), other.begin() + static_cast<long>(pos), other.end());
    lines = std::move(result);
    return dropped;
}

MapObject object_from_lines(MapData& map, const std::vector<std::string>& lines) {
    std::vector<std::string> warnings;
    std::optional<MapObject> obj = map.object_from_record(lines, &warnings);
    if (!warnings.empty()) {
        QStringList w;
        for (const std::string& s : warnings) w << utf8(s);
        throw ToolError("Błędne linie rekordu MP: " + w.join("; "));
    }
    if (!obj) throw ToolError("Nie udało się zbudować obiektu (brak współrzędnych?)");
    return std::move(*obj);
}

int output_precision(const MapData& map) { return map.precision() > 0 ? map.precision() : 6; }

QString record_text(const MapObject& obj, int precision) {
    QStringList lines;
    for (const std::string& line : obj.to_mp_record(precision)) lines << utf8(line);
    lines << "[END]";
    return lines.join('\n');
}

// ---------------------------------------------------------------- dostep do mapy
MapData& require_map(MapScene* scene) {
    if (!scene->map()) throw ToolError("Brak otwartej mapy - otwórz plik MP w pwMapEdit");
    return *scene->map();
}

QUndoStack& require_stack(MapScene* scene) {
    if (!scene->undo_stack()) throw ToolError("Brak stosu undo");
    return *scene->undo_stack();
}

size_t object_id(const MapData& map, const QJsonValue& v) {
    const double d = v.toDouble(-1);
    if (!v.isDouble() || d < 0 || d != std::floor(d) || d >= static_cast<double>(map.objects().size()))
        throw ToolError(QString("Nie ma obiektu o id %1").arg(v.toVariant().toString()));
    const size_t id = static_cast<size_t>(d);
    const MapObject& obj = map.objects()[id];
    if (obj.deleted) throw ToolError(QString("Obiekt %1 jest usunięty").arg(id));
    if (obj.kind() == ObjectKind::Basic) throw ToolError(QString("Obiekt %1 nie jest POI, polilinią ani polygonem").arg(id));
    return id;
}

std::vector<size_t> object_ids(const MapData& map, const QJsonValue& v, int max) {
    const QJsonArray a = v.toArray();
    if (a.isEmpty()) throw ToolError("ids: niepusta tablica id obiektów");
    if (a.size() > max) throw ToolError(QString("ids: najwyżej %1 obiektów naraz").arg(max));
    std::vector<size_t> ids;
    std::set<size_t> seen;
    for (const QJsonValue& x : a) {
        const size_t id = object_id(map, x);
        if (seen.insert(id).second) ids.push_back(id);
    }
    return ids;
}

std::optional<GeoBBox> view_bbox(MapScene* scene, MapView* view) {
    if (!view || !scene->map()) return std::nullopt;
    const QRectF r = view->mapToScene(view->viewport()->rect()).boundingRect();
    const Projection& projection = scene->map()->projection();
    try {
        const GeoPoint a = projection.canvas_to_geo(r.left(), r.top());
        const GeoPoint b = projection.canvas_to_geo(r.right(), r.bottom());
        GeoBBox g;
        g.valid = true;
        g.S = std::min(a.latitude, b.latitude);
        g.N = std::max(a.latitude, b.latitude);
        g.W = std::min(a.longitude, b.longitude);
        g.E = std::max(a.longitude, b.longitude);
        return g;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

QJsonObject object_summary(size_t id, const MapObject& obj) {
    QJsonObject o{{"id", static_cast<qint64>(id)}, {"kind", kind_name(obj.kind())}};
    if (obj.type) {
        o["type"] = type_hex(*obj.type);
        const QString name = type_name(obj.kind(), *obj.type);
        if (!name.isEmpty()) o["type_name"] = name;
    }
    if (obj.label1 && !obj.label1->empty()) o["label"] = utf8(*obj.label1);
    if (obj.data) {
        QJsonArray levels;
        for (int level : obj.data->data_levels()) levels.append(level);
        o["levels"] = levels;
        if (!obj.data->data_levels().empty()) {
            const int lowest = obj.data->data_levels().front();
            qint64 nodes = 0;
            if (const auto* polys = obj.data->polys_for_data_level(lowest))
                for (const Poly& poly : *polys) nodes += static_cast<qint64>(poly.size());
            o["nodes"] = nodes;
            if (const auto* polys = obj.data->polys_for_data_level(lowest); polys && polys->size() > 1)
                o["parts"] = static_cast<qint64>(polys->size());
        }
    }
    o["bbox"] = bbox_json(obj.bbox);
    return o;
}

QString compact(const QJsonObject& o) { return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)); }

}  // namespace

// ================================================================ McpDispatcher
McpDispatcher::McpDispatcher(MapScene* scene, MapView* view, QObject* parent)
    : QObject(parent), scene_(scene), view_(view) {}

const QStringList& McpDispatcher::protocol_versions() {
    static const QStringList versions{"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"};
    return versions;
}

QJsonArray McpDispatcher::tool_definitions() {
    static const QJsonArray tools = QJsonDocument::fromJson(QByteArray(TOOL_DEFINITIONS)).array();
    return tools;
}

QJsonObject McpDispatcher::handle(const QJsonObject& message) {
    const QString method = message.value("method").toString();
    // powiadomienia (bez id) i odpowiedzi klienta - nic nie odsylamy
    if (method.isEmpty() || !message.contains("id")) return {};
    const QJsonValue id = message.value("id");
    auto result = [&](const QJsonObject& r) { return QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"result", r}}; };
    auto error = [&](int code, const QString& text) {
        return QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"error", QJsonObject{{"code", code}, {"message", text}}}};
    };
    if (message.value("jsonrpc").toString() != "2.0") return error(-32600, "Invalid Request: jsonrpc must be \"2.0\"");
    const QJsonObject params = message.value("params").toObject();

    if (method == "initialize") {
        const QString requested = params.value("protocolVersion").toString();
        const QString version = protocol_versions().contains(requested) ? requested : protocol_versions().front();
        const QString app_version = QCoreApplication::applicationVersion();
        return result({
            {"protocolVersion", version},
            {"capabilities", QJsonObject{{"tools", QJsonObject{{"listChanged", false}}}}},
            {"serverInfo", QJsonObject{{"name", "pwmapedit"},
                                       {"title", "pwMapEdit"},
                                       {"version", app_version.isEmpty() ? QString("dev") : app_version}}},
            {"instructions", QString::fromUtf8(INSTRUCTIONS)},
        });
    }
    if (method == "ping") return result({});
    if (method == "tools/list") return result({{"tools", tool_definitions()}});
    if (method == "tools/call") {
        const QString name = params.value("name").toString();
        const QJsonArray tools = tool_definitions();
        const bool known = std::any_of(tools.begin(), tools.end(),
                                       [&](const QJsonValue& t) { return t.toObject().value("name").toString() == name; });
        if (!known) return error(-32602, "Unknown tool: " + name);
        const ToolResult r = call_tool(name, params.value("arguments").toObject());
        QJsonObject res{{"content", r.content}};
        if (r.error) res["isError"] = true;
        return result(res);
    }
    return error(-32601, "Method not found: " + method);
}

QByteArray McpDispatcher::handle_body(const QByteArray& body, bool* parse_error) {
    if (parse_error) *parse_error = false;
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(body, &pe);
    if (pe.error != QJsonParseError::NoError || (!doc.isObject() && !doc.isArray())) {
        if (parse_error) *parse_error = true;
        const QJsonObject e{{"jsonrpc", "2.0"},
                            {"id", QJsonValue::Null},
                            {"error", QJsonObject{{"code", -32700}, {"message", "Parse error"}}}};
        return QJsonDocument(e).toJson(QJsonDocument::Compact);
    }
    if (doc.isObject()) {
        const QJsonObject r = handle(doc.object());
        return r.isEmpty() ? QByteArray() : QJsonDocument(r).toJson(QJsonDocument::Compact);
    }
    QJsonArray out;
    for (const QJsonValue& v : doc.array()) {
        if (!v.isObject()) {
            out.append(QJsonObject{{"jsonrpc", "2.0"},
                                   {"id", QJsonValue::Null},
                                   {"error", QJsonObject{{"code", -32600}, {"message", "Invalid Request"}}}});
            continue;
        }
        const QJsonObject r = handle(v.toObject());
        if (!r.isEmpty()) out.append(r);
    }
    return out.isEmpty() ? QByteArray() : QJsonDocument(out).toJson(QJsonDocument::Compact);
}

McpDispatcher::ToolResult McpDispatcher::call_tool(const QString& name, const QJsonObject& args) {
    ToolResult r;
    try {
        if (name == "screenshot") return tool_screenshot(args);
        QJsonObject data;
        if (name == "map_info")
            data = tool_map_info();
        else if (name == "list_types")
            data = tool_list_types(args);
        else if (name == "query_objects")
            data = tool_query_objects(args);
        else if (name == "get_objects")
            data = tool_get_objects(args);
        else if (name == "add_objects")
            data = tool_add_objects(args);
        else if (name == "update_objects")
            data = tool_update_objects(args);
        else if (name == "delete_objects")
            data = tool_delete_objects(args);
        else if (name == "undo" || name == "redo")
            data = tool_undo(args, name == "redo");
        else if (name == "show")
            data = tool_show(args);
        r.content.append(QJsonObject{{"type", "text"}, {"text", compact(data)}});
    } catch (const std::exception& e) {
        r.content = QJsonArray{QJsonObject{{"type", "text"}, {"text", QString::fromStdString(e.what())}}};
        r.error = true;
    }
    return r;
}

// ---------------------------------------------------------------- narzedzia
QJsonObject McpDispatcher::tool_map_info() {
    MapData& map = require_map(scene_);
    qint64 poi = 0, polyline = 0, polygon = 0;
    for (const MapObject& obj : map.objects()) {
        if (obj.deleted) continue;
        poi += obj.kind() == ObjectKind::Poi;
        polyline += obj.kind() == ObjectKind::Polyline;
        polygon += obj.kind() == ObjectKind::Polygon;
    }
    QJsonObject r{
        {"file", file_name_ ? file_name_() : QString()},
        {"projection", QString::fromStdString(map.projection().name())},
        {"precision", map.precision()},
        {"objects", QJsonObject{{"poi", poi}, {"polyline", polyline}, {"polygon", polygon}}},
        {"bbox", bbox_json(map.map_bounding_box())},
        {"map_level", scene_->map_level()},
    };
    if (const std::optional<GeoBBox> vb = view_bbox(scene_, view_)) r["view_bbox"] = bbox_json(*vb);
    // tylko sekcja [IMG ID] (poziomy, nazwa, kodowanie) - reszta naglowka (np. [ZipCodes], [CYFRY] z UMP)
    // potrafi miec setki linii, a agentowi nie jest potrzebna
    QJsonArray header;
    bool img_id = false;
    for (const std::string& line : map.header()) {
        if (line == "[IMG ID]") img_id = true;
        if (img_id) header.append(utf8(line));
        if (line == "[END-IMG ID]") break;
    }
    r["header"] = header;
    if (const QUndoStack* stack = scene_->undo_stack())
        r["undo"] = QJsonObject{{"index", stack->index()},
                                {"count", stack->count()},
                                {"undo_text", stack->undoText()},
                                {"redo_text", stack->redoText()}};
    return r;
}

QJsonObject McpDispatcher::tool_list_types(const QJsonObject& args) {
    const ObjectKind kind = required_kind(args.value("kind"));
    const QString query = args.value("query").toString().trimmed();
    const int limit = int_arg(args, "limit", DEFAULT_LIMIT, 1, MAX_LIMIT);
    auto matches = [&](std::initializer_list<QString> texts) {
        if (query.isEmpty()) return true;
        for (const QString& t : texts)
            if (t.contains(query, Qt::CaseInsensitive)) return true;
        return false;
    };
    QJsonArray types;
    int total = 0;
    auto add = [&](const QJsonObject& o) {
        if (++total <= limit) types.append(o);
    };
    if (kind == ObjectKind::Poi) {
        for (const PoiTypeName& t : poi_type_names()) {
            const QString name = QString::fromUtf8(t.name), category = QString::fromUtf8(t.category),
                          aliases = QString::fromUtf8(t.aliases);
            if (!matches({type_hex(t.type), name, category, aliases})) continue;
            QJsonObject o{{"type", type_hex(t.type)}, {"name", name}, {"category", category}};
            if (!aliases.isEmpty()) o["aliases"] = aliases;
            add(o);
        }
    } else {
        for (const PolyTypeName& t : kind == ObjectKind::Polyline ? line_type_names() : polygon_type_names()) {
            const QString en = QString::fromUtf8(t.name_en), pl = QString::fromUtf8(t.name_pl),
                          category = QString::fromUtf8(t.category);
            if (!matches({type_hex(t.type), en, pl, category})) continue;
            QJsonObject o{{"type", type_hex(t.type)}, {"name", pl.isEmpty() ? en : pl}, {"category", category}};
            if (!pl.isEmpty()) o["name_en"] = en;
            add(o);
        }
    }
    return {{"kind", kind_name(kind)}, {"total", total}, {"types", types}};
}

QJsonObject McpDispatcher::tool_query_objects(const QJsonObject& args) {
    MapData& map = require_map(scene_);
    GeoBBox bbox;
    if (args.contains("bbox"))
        bbox = parse_bbox(args.value("bbox"));
    else if (const std::optional<GeoBBox> vb = view_bbox(scene_, view_))
        bbox = *vb;
    const std::optional<ObjectKind> kind = parse_kind(args.value("kind"));
    std::optional<long long> type;
    if (args.contains("type") && !args.value("type").isNull()) type = parse_type(args.value("type"));
    const QString label = args.value("label").toString();
    const int limit = int_arg(args, "limit", DEFAULT_LIMIT, 1, MAX_LIMIT);
    const int offset = int_arg(args, "offset", 0, 0, std::numeric_limits<int>::max());

    QJsonArray objects;
    qint64 total = 0;
    const std::vector<MapObject>& all = map.objects();
    for (size_t i = 0; i < all.size(); ++i) {
        const MapObject& obj = all[i];
        if (obj.deleted || obj.kind() == ObjectKind::Basic) continue;
        if (kind && obj.kind() != *kind) continue;
        if (type && obj.type != type) continue;
        if (bbox.valid && !intersects(bbox, obj.bbox)) continue;
        if (!label.isEmpty() && !(obj.label1 && utf8(*obj.label1).contains(label, Qt::CaseInsensitive))) continue;
        if (total >= offset && total < static_cast<qint64>(offset) + limit) objects.append(object_summary(i, obj));
        ++total;
    }
    QJsonObject r{{"total", total}, {"offset", offset}, {"objects", objects}};
    if (bbox.valid) r["bbox"] = bbox_json(bbox);
    if (total > static_cast<qint64>(offset) + limit) r["next_offset"] = offset + limit;
    return r;
}

QJsonObject McpDispatcher::tool_get_objects(const QJsonObject& args) {
    MapData& map = require_map(scene_);
    const std::vector<size_t> ids = object_ids(map, args.value("ids"), MAX_GET);
    const int precision = output_precision(map);
    QJsonArray objects;
    for (size_t id : ids) {
        QJsonObject o = object_summary(id, map.objects()[id]);
        o["record"] = record_text(map.objects()[id], precision);
        objects.append(o);
    }
    return {{"objects", objects}};
}

QJsonObject McpDispatcher::tool_add_objects(const QJsonObject& args) {
    MapData& map = require_map(scene_);
    QUndoStack& stack = require_stack(scene_);
    const QJsonArray specs = args.value("objects").toArray();
    if (specs.isEmpty() || specs.size() > MAX_BATCH)
        throw ToolError(QString("objects: od 1 do %1 obiektów").arg(MAX_BATCH));
    std::vector<MapObject> created;
    for (qsizetype n = 0; n < specs.size(); ++n) {
        try {
            const QJsonObject spec = specs[n].toObject();
            const ObjectKind kind = required_kind(spec.value("kind"));
            if (!spec.contains("type")) throw ToolError("Brak type");
            const long long type = parse_type(spec.value("type"));
            const int level = int_arg(spec, "level", 0, 0, MAX_DATA_LEVEL);
            const std::vector<Part> parts = parse_parts(spec.value("coords"), kind);
            if (parts.empty()) throw ToolError("coords: brak współrzędnych");
            std::vector<std::string> lines{object_kind_section(kind), "Type=" + type_hex(type).toStdString()};
            for (const Part& part : parts) lines.push_back(data_line(level, part));
            if (spec.contains("label") && !spec.value("label").isNull())
                set_field(lines, "Label", field_value("label", spec.value("label")));
            const QJsonObject fields = spec.value("fields").toObject();
            for (auto it = fields.begin(); it != fields.end(); ++it) {
                const std::string key = checked_key(it.key());
                set_field(lines, key, it.value().isNull() ? std::nullopt : std::optional(field_value(it.key(), it.value())));
            }
            created.push_back(object_from_lines(map, lines));
        } catch (const std::exception& e) {
            throw ToolError(QString("objects[%1]: %2").arg(n).arg(QString::fromStdString(e.what())));
        }
    }
    const QString text = created.size() == 1 ? tr("AI: dodaj %1").arg(kind_name(created.front().kind()))
                                             : tr("AI: dodaj obiekty (%1)").arg(created.size());
    auto* macro = new QUndoCommand(text);
    std::vector<AddObjectCmd*> adds;
    for (MapObject& obj : created) {
        scene_->ensure_layer_visible(obj);
        adds.push_back(new AddObjectCmd(scene_, std::move(obj), text, macro));
    }
    stack.push(macro);
    QJsonArray ids;
    for (const AddObjectCmd* add : adds)
        if (add->index()) ids.append(static_cast<qint64>(*add->index()));
    emit activity(text);
    return {{"ids", ids}};
}

QJsonObject McpDispatcher::tool_update_objects(const QJsonObject& args) {
    MapData& map = require_map(scene_);
    QUndoStack& stack = require_stack(scene_);
    const QJsonArray changes = args.value("changes").toArray();
    if (changes.isEmpty() || changes.size() > MAX_BATCH)
        throw ToolError(QString("changes: od 1 do %1 zmian").arg(MAX_BATCH));
    const int precision = output_precision(map);
    std::vector<std::pair<size_t, MapObject>> after;
    std::set<size_t> seen;
    QJsonArray unchanged, numbering_dropped;
    for (qsizetype n = 0; n < changes.size(); ++n) {
        try {
            const QJsonObject change = changes[n].toObject();
            const size_t id = object_id(map, change.value("id"));
            if (!seen.insert(id).second) throw ToolError(QString("obiekt %1 powtórzony w jednym wywołaniu").arg(id));
            const MapObject& before = map.objects()[id];
            std::vector<std::string> lines = before.to_mp_record(RECORD_PRECISION);
            if (change.contains("type")) set_field(lines, "Type", type_hex(parse_type(change.value("type"))).toStdString());
            if (change.contains("label")) {
                const QJsonValue label = change.value("label");
                const bool remove = label.isNull() || (label.isString() && label.toString().isEmpty());
                set_field(lines, "Label", remove ? std::nullopt : std::optional(field_value("label", label)));
            }
            const QJsonObject fields = change.value("fields").toObject();
            for (auto it = fields.begin(); it != fields.end(); ++it) {
                const std::string key = checked_key(it.key());
                set_field(lines, key, it.value().isNull() ? std::nullopt : std::optional(field_value(it.key(), it.value())));
            }
            const bool geometry = change.contains("geometry");
            if (geometry) {
                const QJsonObject g = change.value("geometry").toObject();
                if (!g.contains("level") || !g.contains("coords")) throw ToolError("geometry: {level, coords}");
                const int level = int_arg(g, "level", 0, 0, MAX_DATA_LEVEL);
                if (replace_level(lines, level, parse_parts(g.value("coords"), before.kind())))
                    numbering_dropped.append(static_cast<qint64>(id));
            }
            MapObject obj = object_from_lines(map, lines);
            obj.id = before.id;
            obj.deleted = false;
            if (!geometry) {
                // bez zmiany geometrii zostaja dokladnie te same wezly (przebudowa z tekstu by je zaokraglila)
                obj.data = before.data;
                obj.bbox = before.bbox;
            }
            if (obj.to_mp_record(precision) == before.to_mp_record(precision)) {
                unchanged.append(static_cast<qint64>(id));
                continue;
            }
            after.emplace_back(id, std::move(obj));
        } catch (const std::exception& e) {
            throw ToolError(QString("changes[%1]: %2").arg(n).arg(QString::fromStdString(e.what())));
        }
    }
    QJsonArray changed;
    if (!after.empty()) {
        const QString text = after.size() == 1 ? tr("AI: zmień obiekt") : tr("AI: zmień obiekty (%1)").arg(after.size());
        auto* macro = new QUndoCommand(text);
        for (auto& [id, obj] : after) {
            scene_->ensure_layer_visible(obj);
            new ReplaceObjectCmd(scene_, id, map.objects()[id], std::move(obj), text, macro);
            changed.append(static_cast<qint64>(id));
        }
        stack.push(macro);
        emit activity(text);
    }
    QJsonObject r{{"changed", changed}};
    if (!unchanged.isEmpty()) r["unchanged"] = unchanged;
    if (!numbering_dropped.isEmpty()) r["numbering_dropped"] = numbering_dropped;
    return r;
}

QJsonObject McpDispatcher::tool_delete_objects(const QJsonObject& args) {
    MapData& map = require_map(scene_);
    QUndoStack& stack = require_stack(scene_);
    const std::vector<size_t> ids = object_ids(map, args.value("ids"), MAX_BATCH);
    const QString text = tr("AI: usuń obiekty (%1)").arg(ids.size());
    stack.push(new DeleteObjectsCmd(scene_, ids, text));
    emit activity(text);
    QJsonArray deleted;
    for (size_t id : ids) deleted.append(static_cast<qint64>(id));
    return {{"deleted", deleted}};
}

QJsonObject McpDispatcher::tool_undo(const QJsonObject& args, bool redo) {
    QUndoStack& stack = require_stack(scene_);
    const int steps = int_arg(args, "steps", 1, 1, 100);
    QJsonArray done;
    for (int i = 0; i < steps; ++i) {
        if (redo ? !stack.canRedo() : !stack.canUndo()) break;
        done.append(redo ? stack.redoText() : stack.undoText());
        if (redo)
            stack.redo();
        else
            stack.undo();
    }
    if (!done.isEmpty()) emit activity(redo ? tr("AI: ponów (%1)").arg(done.size()) : tr("AI: cofnij (%1)").arg(done.size()));
    return {{redo ? "redone" : "undone", done},
            {"undo_text", stack.undoText()},
            {"redo_text", stack.redoText()}};
}

QJsonObject McpDispatcher::tool_show(const QJsonObject& args) {
    MapData& map = require_map(scene_);
    QRectF rect;
    std::vector<size_t> ids;
    if (args.contains("ids")) {
        ids = object_ids(map, args.value("ids"), MAX_BATCH);
        for (size_t id : ids)
            for (MapObjectItem* item : scene_->items_for_object(id)) rect |= item->graphics_item()->sceneBoundingRect();
    } else if (args.contains("bbox")) {
        const GeoBBox b = parse_bbox(args.value("bbox"));
        const PointF a = map.projection().geo_to_canvas(b.N, b.W);
        const PointF c = map.projection().geo_to_canvas(b.S, b.E);
        rect = QRectF(QPointF(a.x, a.y), QPointF(c.x, c.y)).normalized();
    } else {
        throw ToolError("Podaj ids albo bbox");
    }
    if (!ids.empty() && args.value("select").toBool(true)) {
        scene_->clearSelection();
        for (size_t id : ids)
            if (MapObjectItem* item = scene_->item_for_object(id)) item->graphics_item()->setSelected(true);
    }
    if (view_ && !rect.isNull()) view_->show_scene_rect(rect);
    emit activity(tr("AI: pokaż na mapie"));
    QJsonObject r;
    if (const std::optional<GeoBBox> vb = view_bbox(scene_, view_)) r["view_bbox"] = bbox_json(*vb);
    if (!ids.empty()) r["selected"] = static_cast<qint64>(scene_->selected_object_items().size());
    return r;
}

McpDispatcher::ToolResult McpDispatcher::tool_screenshot(const QJsonObject& args) {
    require_map(scene_);
    if (!view_) throw ToolError("Brak widoku mapy");
    const int max_size = int_arg(args, "max_size", 1024, 200, 2048);
    QPixmap pixmap = view_->viewport()->grab();
    if (pixmap.width() > max_size || pixmap.height() > max_size)
        pixmap = pixmap.scaled(max_size, max_size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    pixmap.save(&buffer, "PNG");
    QJsonObject info{{"width", pixmap.width()}, {"height", pixmap.height()}, {"map_level", scene_->map_level()}};
    if (const std::optional<GeoBBox> vb = view_bbox(scene_, view_)) info["view_bbox"] = bbox_json(*vb);
    ToolResult r;
    r.content.append(QJsonObject{{"type", "image"}, {"data", QString::fromLatin1(png.toBase64())}, {"mimeType", "image/png"}});
    r.content.append(QJsonObject{{"type", "text"}, {"text", compact(info)}});
    return r;
}

}  // namespace pwm::gui
