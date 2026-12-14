#include "search.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <map>
#include <utility>

#include "map_data.hpp"
#include "map_object.hpp"
#include "misc.hpp"
#include "pyutil.hpp"

namespace pwm::search {

// ---- dzialki (ULDK) ----

std::vector<std::vector<GeoPoint>> parse_wkt_rings(std::string_view wkt) {
    // Pierscien to nawias, w ktorym od razu sa liczby: "(x y,x y,...)". Nawiasy zewnetrzne POLYGON/MULTIPOLYGON
    // zawieraja tylko kolejne nawiasy, wiec wystarczy wybrac te najglebsze.
    std::vector<std::vector<GeoPoint>> rings;
    const size_t semicolon = wkt.find(';');
    if (semicolon != std::string_view::npos && wkt.substr(0, 5) == "SRID=") wkt.remove_prefix(semicolon + 1);
    size_t pos = 0;
    while ((pos = wkt.find('(', pos)) != std::string_view::npos) {
        ++pos;
        const size_t close = wkt.find(')', pos);
        if (close == std::string_view::npos) break;
        const std::string_view body = wkt.substr(pos, close - pos);
        if (body.find('(') != std::string_view::npos) continue;  // nawias zewnetrzny
        std::vector<GeoPoint> ring;
        for (std::string_view pair : py::split(body, ",")) {
            pair = py::strip(pair);
            const size_t space = pair.find(' ');
            if (space == std::string_view::npos) continue;
            // py::to_float zamiast strtod - strtod zalezy od locale (QApplication ustawia locale systemu)
            const std::optional<double> lon = py::to_float(pair.substr(0, space));
            const std::optional<double> lat = py::to_float(pair.substr(space + 1));
            if (!lon || !lat) continue;
            ring.push_back(GeoPoint{*lat, *lon});
        }
        if (!ring.empty()) rings.push_back(std::move(ring));
        pos = close + 1;
    }
    return rings;
}

UldkResponse parse_uldk_response(std::string_view text) {
    UldkResponse response;
    std::vector<std::string_view> lines;
    for (std::string_view line : py::split(text, "\n")) {
        line = py::strip(line);
        if (!line.empty()) lines.push_back(line);
    }
    if (lines.empty()) {
        response.error = "pusta odpowiedź usługi";
        return response;
    }
    const std::string_view status = lines[0];
    if (status.substr(0, 2) == "-1") {
        response.error = std::string(py::strip(status.substr(2)));
        if (response.error.empty()) response.error = "błąd usługi";
        return response;
    }
    response.ok = true;
    for (size_t i = 1; i < lines.size(); ++i) {
        const std::vector<std::string_view> fields = py::split(lines[i], "|");
        if (fields.size() < 6) continue;
        Parcel parcel;
        parcel.id = std::string(fields[0]);
        parcel.voivodeship = std::string(fields[1]);
        parcel.county = std::string(fields[2]);
        parcel.commune = std::string(fields[3]);
        parcel.region = std::string(fields[4]);
        parcel.rings = parse_wkt_rings(fields[5]);
        if (!parcel.rings.empty()) response.parcels.push_back(std::move(parcel));
    }
    return response;
}

namespace {
GeoBBox rings_bbox(const std::vector<std::vector<GeoPoint>>& rings) {
    GeoBBox box;
    for (const auto& ring : rings) {
        for (const GeoPoint& g : ring) {
            if (!box.valid) {
                box.valid = true;
                box.S = box.N = g.latitude;
                box.W = box.E = g.longitude;
            } else {
                box.S = std::min(box.S, g.latitude);
                box.N = std::max(box.N, g.latitude);
                box.W = std::min(box.W, g.longitude);
                box.E = std::max(box.E, g.longitude);
            }
        }
    }
    return box;
}
}  // namespace

Placement placement(const std::vector<std::vector<GeoPoint>>& geometry, const GeoBBox& map_bbox) {
    const GeoBBox p = rings_bbox(geometry);
    if (!p.valid || !map_bbox.valid) return Placement::Outside;
    if (p.S >= map_bbox.S && p.N <= map_bbox.N && p.W >= map_bbox.W && p.E <= map_bbox.E) return Placement::Inside;
    if (p.N < map_bbox.S || p.S > map_bbox.N || p.E < map_bbox.W || p.W > map_bbox.E) return Placement::Outside;
    return Placement::Partial;
}

GeoPoint center(const std::vector<std::vector<GeoPoint>>& geometry) {
    const GeoBBox p = rings_bbox(geometry);
    return GeoPoint{(p.S + p.N) / 2, (p.W + p.E) / 2};
}

std::string address_units(std::string_view jednostka) {
    // "{Polska,łódzkie,zgierski,Zgierz}" -> "Zgierz, zgierski, łódzkie"; liczby (TERYT) i "Polska" pomijane
    if (!jednostka.empty() && jednostka.front() == '{') jednostka.remove_prefix(1);
    if (!jednostka.empty() && jednostka.back() == '}') jednostka.remove_suffix(1);
    std::vector<std::string_view> parts;
    for (std::string_view part : py::split(jednostka, ",")) {
        part = py::strip(part);
        if (part.empty() || part == "Polska" || part == "NULL") continue;
        if (std::all_of(part.begin(), part.end(), [](char c) { return c >= '0' && c <= '9'; })) continue;
        parts.push_back(part);
    }
    std::string out;
    for (auto it = parts.rbegin(); it != parts.rend(); ++it) {
        if (!out.empty()) out += ", ";
        out += *it;
    }
    return out;
}

std::string address_description(const Address& a) {
    std::string out = a.city;
    if (!a.citypart.empty() && a.citypart != a.city) out += " (" + a.citypart + ")";
    if (!a.street.empty()) out += ", " + a.street;
    if (!a.number.empty()) out += " " + a.number;
    if (!a.code.empty()) out += ", " + a.code;
    // jednostki bez nazwy miejscowosci (gmina, powiat miejski) - i tak jest na poczatku opisu
    const std::string all_units = address_units(a.units);  // split zwraca widoki - napis musi zyc
    std::string units;
    for (std::string_view part : py::split(all_units, ", ")) {
        if (part.empty() || part == a.city) continue;
        if (!units.empty()) units += ", ";
        units += part;
    }
    if (!units.empty()) out += " - " + units;
    return out;
}

Offset offset_from_bbox(GeoPoint point, const GeoBBox& bbox) {
    Offset offset;
    if (!bbox.valid) return offset;
    const GeoPoint nearest{std::clamp(point.latitude, bbox.S, bbox.N), std::clamp(point.longitude, bbox.W, bbox.E)};
    if (nearest.latitude == point.latitude && nearest.longitude == point.longitude) return offset;
    offset.distance_m = misc::vincenty_distance(nearest, point);
    // kierunek na plaszczyznie lokalnej: 0 - polnoc, zgodnie z ruchem wskazowek zegara
    constexpr double PI = 3.14159265358979323846;
    const double dy = point.latitude - nearest.latitude;
    const double dx = (point.longitude - nearest.longitude) * std::cos(nearest.latitude * PI / 180);
    double bearing = std::atan2(dx, dy) * 180 / PI;
    if (bearing < 0) bearing += 360;
    static const char* const NAMES[] = {"północ",  "północny wschód", "wschód", "południowy wschód",
                                        "południe", "południowy zachód", "zachód", "północny zachód"};
    offset.direction = NAMES[static_cast<int>(std::floor((bearing + 22.5) / 45)) % 8];
    return offset;
}

std::string parcel_description(const Parcel& parcel) {
    std::string out = parcel.id;
    std::string place;
    for (const std::string* part : {&parcel.region, &parcel.commune, &parcel.county, &parcel.voivodeship}) {
        if (part->empty()) continue;
        if (!place.empty()) place += ", ";
        place += *part;
    }
    if (!place.empty()) out += " - " + place;
    return out;
}

std::vector<std::vector<GeoPoint>> merge_line_parts(const std::vector<std::vector<GeoPoint>>& parts,
                                                    double tolerance) {
    auto same = [tolerance](const GeoPoint& a, const GeoPoint& b) {
        return std::abs(a.latitude - b.latitude) <= tolerance && std::abs(a.longitude - b.longitude) <= tolerance;
    };
    std::vector<const std::vector<GeoPoint>*> lines;
    for (const auto& part : parts)
        if (part.size() >= 2) lines.push_back(&part);
    // ile odcinkow konczy sie w danym punkcie - laczymy tylko w punktach wspolnych dokladnie dla dwoch odcinkow
    auto degree = [&](const GeoPoint& p) {
        int n = 0;
        for (const auto* line : lines) n += same(line->front(), p) + same(line->back(), p);
        return n;
    };
    std::vector<bool> used(lines.size(), false);
    std::vector<std::vector<GeoPoint>> result;
    // najpierw od konca bez kontynuacji (stopien != 2), zeby linia nie zaczynala sie w srodku; potem petle
    for (int pass = 0; pass < 2; ++pass) {
        for (size_t start = 0; start < lines.size(); ++start) {
            if (used[start]) continue;
            std::vector<GeoPoint> chain = *lines[start];
            if (pass == 0) {
                const bool front_free = degree(chain.front()) != 2;
                const bool back_free = degree(chain.back()) != 2;
                if (!front_free && !back_free) continue;
                if (!front_free) std::reverse(chain.begin(), chain.end());
            }
            used[start] = true;
            // przedluzanie od konca chain.back()
            for (bool extended = true; extended;) {
                extended = false;
                if (degree(chain.back()) != 2) break;
                for (size_t i = 0; i < lines.size(); ++i) {
                    if (used[i]) continue;
                    const auto& line = *lines[i];
                    if (same(line.front(), chain.back())) {
                        chain.insert(chain.end(), line.begin() + 1, line.end());
                    } else if (same(line.back(), chain.back())) {
                        chain.insert(chain.end(), line.rbegin() + 1, line.rend());
                    } else {
                        continue;
                    }
                    used[i] = true;
                    extended = true;
                    break;
                }
            }
            result.push_back(std::move(chain));
        }
    }
    return result;
}

// ---- ulice w mapie ----

namespace {

// Mala litera bez znaku diakrytycznego dla bajtu cp1250 (litery polskie i kilka czestych obcych).
char fold_byte(unsigned char c) {
    if (c < 0x80) return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    switch (c) {
        case 0xA5: case 0xB9: return 'a';  // Ą ą
        case 0xC6: case 0xE6: return 'c';  // Ć ć
        case 0xCA: case 0xEA: return 'e';  // Ę ę
        case 0xA3: case 0xB3: return 'l';  // Ł ł
        case 0xD1: case 0xF1: return 'n';  // Ń ń
        case 0xD3: case 0xF3: return 'o';  // Ó ó
        case 0x8C: case 0x9C: return 's';  // Ś ś
        case 0x8F: case 0x9F: case 0xAF: case 0xBF: return 'z';  // Ź ź Ż ż
        case 0xC4: case 0xE4: return 'a';  // Ä ä
        case 0xD6: case 0xF6: return 'o';  // Ö ö
        case 0xDC: case 0xFC: return 'u';  // Ü ü
        case 0xC9: case 0xE9: return 'e';  // É é
        case 0xC8: case 0xE8: return 'c';  // Č č
        case 0x8A: case 0x9A: return 's';  // Š š
        case 0x8E: case 0x9E: return 'z';  // Ž ž
        case 0xA0: return ' ';             // twarda spacja
        default: return static_cast<char>(c);
    }
}

bool is_space(char c) { return c == ' ' || c == '\t'; }

// Kod Garmina od pozycji i: zapis "~[...]" (dlugosc z nawiasami, wartosc z "0xNN", -1 gdy nie liczba) albo
// znak sterujacy 0x01-0x1f poza tabulatorem (dlugosc 1). 0 - nie kod.
size_t label_code_at(std::string_view s, size_t i, long long* value) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c == '~' && i + 1 < s.size() && s[i + 1] == '[') {
        const size_t close = s.find(']', i);
        if (close == std::string_view::npos) return 0;
        *value = py::to_int(s.substr(i + 2, close - i - 2), 16).value_or(-1);
        return close - i + 1;
    }
    if (c < 0x20 && c != '\t' && c != 0) {
        *value = c;
        return 1;
    }
    return 0;
}

// Kody oznaczenia drogi (tarcze numerow) i separatory, po ktorych w UMP stoi numer drogi.
bool is_road_mark(long long code) {
    return (code >= 0x01 && code <= 0x06) || code == 0x1c || code == 0x1e || code == 0x1f;
}

bool is_word_separator(char c) {
    return c == ' ' || c == '-' || c == '.' || c == ',' || c == '/' || c == '(' || c == ')' || c == '"' || c == '\'';
}

std::vector<std::string> sorted_words(std::string_view folded) {
    std::vector<std::string> words = street_words(folded);
    std::sort(words.begin(), words.end());
    return words;
}

// Miejscowosci obiektu (cp1250): Miasto= (UMP), CityName, miasta z numeracji Data0.
std::vector<std::string> object_cities(const MapObject& obj) {
    std::vector<std::string> cities;
    auto add = [&](const std::string& city) {
        const std::string_view c = py::strip(city);
        if (c.empty() || c == "-1") return;
        if (std::find(cities.begin(), cities.end(), c) == cities.end()) cities.emplace_back(c);
    };
    for (const auto& [key, value] : obj.others)
        if (key == "Miasto") add(value);
    if (obj.cityname) add(*obj.cityname);
    if (obj.data && !obj.data->data_levels().empty()) {
        if (const auto* polys = obj.data->polys_for_data_level(obj.data->data_levels().front())) {
            for (const Poly& poly : *polys) {
                for (const Node& node : poly) {
                    const NumbersDefinition* numbers = node.numbers();
                    if (!numbers) continue;
                    if (numbers->left_side_city) add(*numbers->left_side_city);
                    if (numbers->right_side_city) add(*numbers->right_side_city);
                }
            }
        }
    }
    return cities;
}

}  // namespace

std::string fold_cp1250(std::string_view cp1250) {
    std::string out;
    out.reserve(cp1250.size());
    for (char raw : cp1250) {
        const char c = fold_byte(static_cast<unsigned char>(raw));
        if (is_space(c)) {
            if (!out.empty() && out.back() != ' ') out += ' ';
        } else {
            out += c;
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

std::string strip_label_codes(std::string_view cp1250) {
    std::string out;
    out.reserve(cp1250.size());
    for (size_t i = 0; i < cp1250.size(); ++i) {
        const char c = cp1250[i];
        if (c == '~' && i + 1 < cp1250.size() && cp1250[i + 1] == '[') {
            const size_t close = cp1250.find(']', i);
            if (close != std::string_view::npos) {
                i = close;
                continue;
            }
        }
        if (static_cast<unsigned char>(c) < 0x20 && c != '\t') continue;
        out += c;
    }
    return std::string(py::strip(out));
}

std::string street_name(std::string_view cp1250) {
    std::string out;
    out.reserve(cp1250.size());
    size_t i = 0;
    while (i < cp1250.size()) {
        long long code = -1;
        const size_t length = label_code_at(cp1250, i, &code);
        if (!length) {
            out += cp1250[i++];
            continue;
        }
        i += length;
        if (!is_road_mark(code)) continue;
        // slowo zaraz po kodzie (do bialego znaku albo nastepnego kodu) - numer drogi, jesli ma cyfre
        size_t begin = i;
        while (begin < cp1250.size() && is_space(cp1250[begin])) ++begin;
        size_t end = begin;
        long long next = -1;
        while (end < cp1250.size() && !is_space(cp1250[end]) && !label_code_at(cp1250, end, &next)) ++end;
        const std::string_view word = cp1250.substr(begin, end - begin);
        if (std::none_of(word.begin(), word.end(), [](char c) { return c >= '0' && c <= '9'; })) continue;
        i = end;
        // spacje po numerze tylko wtedy, gdy nazwa jeszcze sie nie zaczela albo konczy sie spacja (bez podwojnych)
        if (out.empty() || is_space(out.back()))
            while (i < cp1250.size() && is_space(cp1250[i])) ++i;
    }
    const std::string_view name = py::strip(out);
    if (name.empty()) return strip_label_codes(cp1250);
    return std::string(name);
}

std::vector<std::string> street_words(std::string_view folded) {
    std::vector<std::string> words;
    std::string word;
    for (char c : folded) {
        if (!is_word_separator(c)) {
            word += c;
        } else if (!word.empty()) {
            words.push_back(std::move(word));
            word.clear();
        }
    }
    if (!word.empty()) words.push_back(std::move(word));
    return words;
}

std::vector<StreetMatch> find_streets(const MapData& map, std::string_view street, std::string_view city,
                                      const std::function<bool(const MapObject&)>& accept, size_t limit) {
    const std::string street_key = fold_cp1250(street);
    const std::string city_key = fold_cp1250(city);
    const std::vector<std::string> query_words = street_words(street_key);
    if (query_words.empty()) return {};
    const std::vector<std::string> query_sorted = sorted_words(street_key);

    // dopasowanie nazwy: te same slowa, zapytanie jako ciagly fragment, slowa rozrzucone
    enum Rank { SameWords = 0, Phrase = 1, Words = 2 };
    struct Group {
        StreetMatch match;
        int rank = Words;
        bool exact_city = false;  // miejscowosc rowna zapytaniu (albo zapytanie bez miejscowosci)
        std::string label_key, city_key;
    };
    std::map<std::pair<std::string, std::string>, size_t> group_index;
    std::vector<Group> groups;

    struct Label {
        std::string name, key;  // street_name i jej fold_cp1250
        int rank;
    };
    const std::vector<MapObject>& objects = map.objects();
    for (size_t i = 0; i < objects.size(); ++i) {
        const MapObject& obj = objects[i];
        if (obj.deleted || (accept && !accept(obj))) continue;
        std::vector<Label> labels;
        for (const auto* label : {&obj.label1, &obj.label2, &obj.label3}) {
            if (!*label) continue;
            // slowa szukane w calym Label bez kodow (z numerem drogi - "12 piotr" tez pasuje)
            const std::string full_key = fold_cp1250(strip_label_codes(**label));
            const bool all_words = std::all_of(query_words.begin(), query_words.end(), [&](const std::string& w) {
                return full_key.find(w) != std::string::npos;
            });
            if (!all_words) continue;
            Label l;
            l.name = street_name(**label);
            l.key = fold_cp1250(l.name);
            if (sorted_words(l.key) == query_sorted || sorted_words(full_key) == query_sorted)
                l.rank = SameWords;
            else if (full_key.find(street_key) != std::string::npos)
                l.rank = Phrase;
            else
                l.rank = Words;
            labels.push_back(std::move(l));
        }
        if (labels.empty()) continue;
        std::vector<std::string> cities = object_cities(obj);
        if (cities.empty()) cities.emplace_back();
        for (const std::string& obj_city : cities) {
            const std::string obj_city_key = fold_cp1250(obj_city);
            if (!city_key.empty() && obj_city_key.find(city_key) == std::string::npos) continue;
            for (const Label& l : labels) {
                const auto map_key = std::make_pair(l.key, obj_city_key);
                auto it = group_index.find(map_key);
                if (it == group_index.end()) {
                    it = group_index.emplace(map_key, groups.size()).first;
                    Group g;
                    g.match.label = l.name;
                    g.match.city = obj_city;
                    g.exact_city = city_key.empty() || obj_city_key == city_key;
                    g.label_key = l.key;
                    g.city_key = obj_city_key;
                    groups.push_back(std::move(g));
                }
                Group& g = groups[it->second];
                // odcinki tej samej ulicy z numerem drogi i bez - najlepsze dopasowanie w grupie
                g.rank = std::min(g.rank, l.rank);
                g.match.exact = g.rank == SameWords;
                // ten sam obiekt raz w grupie, nawet gdy pasuje kilka jego nazw
                std::vector<size_t>& objs = g.match.objects;
                if (objs.empty() || objs.back() != i) objs.push_back(i);
            }
        }
    }
    // wszystkie grupy sortowane przed obcieciem do limit - najlepsze dopasowania nie wypadaja z listy
    std::stable_sort(groups.begin(), groups.end(), [](const Group& a, const Group& b) {
        if (a.rank != b.rank) return a.rank < b.rank;
        if (a.exact_city != b.exact_city) return a.exact_city;
        if (a.city_key != b.city_key) return a.city_key < b.city_key;
        return a.label_key < b.label_key;
    });
    if (groups.size() > limit) groups.resize(limit);
    std::vector<StreetMatch> result;
    result.reserve(groups.size());
    for (Group& g : groups) result.push_back(std::move(g.match));
    return result;
}

}  // namespace pwm::search
