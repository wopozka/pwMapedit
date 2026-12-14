#include "search_dialogs.hpp"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainterPath>
#include <QUndoStack>
#include <QVBoxLayout>
#include <algorithm>

#include "map_items.hpp"
#include "map_scene.hpp"
#include "map_styles.hpp"
#include "map_view.hpp"
#include "misc.hpp"
#include "projection.hpp"
#include "type_selector.hpp"

namespace pwm::gui {

namespace {

// Uslugi GUGiK bywaja wolne - dluzej niz kafelki.
constexpr int NETWORK_TIMEOUT_MS = 30000;
// Najwieksza skala przy pokazywaniu (mianownik): dzialka nie blizej niz 1:500, ulica nie blizej niz 1:2000.
constexpr double PARCEL_MIN_SCALE = 500;
constexpr double STREET_MIN_SCALE = 2000;
// Adres: nie blizej niz 1:1000; miejscowosc (punkt jej srodka): 1:20000.
constexpr double ADDRESS_MIN_SCALE = 1000;
constexpr double CITY_MIN_SCALE = 20000;

QString street_title(const search::StreetMatch& m) {
    QString text = mp_to_qstring(m.label);
    text += m.city.empty() ? QObject::tr(" - (bez miejscowości)") : " - " + mp_to_qstring(m.city);
    if (m.objects.size() > 1) text += QObject::tr(" (odcinków: %1)").arg(m.objects.size());
    return text;
}

}  // namespace

int choose_search_result(QWidget* parent, const QString& title, const QString& label, const QStringList& items) {
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(label, &dialog));
    auto* list = new QListWidget(&dialog);
    list->addItems(items);
    list->setCurrentRow(0);
    list->setMinimumWidth(520);
    layout->addWidget(list);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(list, &QListWidget::itemDoubleClicked, &dialog, &QDialog::accept);
    if (dialog.exec() != QDialog::Accepted) return -1;
    return list->currentRow();
}

Search::Search(QWidget* parent_widget, MapScene* scene, MapView* view, std::function<const Projection*()> projection)
    : QObject(parent_widget),
      parent_widget_(parent_widget),
      scene_(scene),
      view_(view),
      projection_(std::move(projection)),
      url_provider_(&Search::uldk_url),
      address_url_provider_(&Search::uug_url),
      network_(new QNetworkAccessManager(this)) {}

Search::~Search() {
    if (reply_) reply_->abort();
}

QUrl Search::uldk_url(const QString& query) {
    const QByteArray url = "https://uldk.gugik.gov.pl/?request=GetParcelByIdOrNr&id=" +
                           QUrl::toPercentEncoding(query) + "&result=" + search::ULDK_RESULT_FIELDS + "&srid=4326";
    return QUrl::fromEncoded(url, QUrl::StrictMode);
}

QUrl Search::uug_url(const QString& query) {
    const QByteArray url = "https://services.gugik.gov.pl/uug/?request=GetAddress&address=" +
                           QUrl::toPercentEncoding(query) + "&srid=4326";
    return QUrl::fromEncoded(url, QUrl::StrictMode);
}

void Search::start_request(const QUrl& url, const QString& progress,
                           std::function<void(QNetworkReply*)> on_finished) {
    if (reply_) reply_->abort();  // poprzednie zapytanie (dzialka albo adres) nie jest juz potrzebne
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("pwMapedit"));
    request.setTransferTimeout(NETWORK_TIMEOUT_MS);
    QNetworkReply* reply = network_->get(request);
    reply_ = reply;
    emit message(progress);
    connect(reply, &QNetworkReply::finished, this, [this, reply, on_finished = std::move(on_finished)] {
        reply->deleteLater();
        if (reply != reply_) return;  // zastapione nowszym zapytaniem
        reply_ = nullptr;
        on_finished(reply);
    });
}

bool Search::show_if_inside_map(const std::vector<std::vector<GeoPoint>>& geometry, const QString& title,
                                const QString& what, search::Placement* placement) {
    const MapData* map = scene_->map();
    if (!map) return false;
    *placement = search::placement(geometry, map->map_bounding_box());
    if (*placement != search::Placement::Outside) return true;
    // widoku nie da sie przewinac poza obszar mapy - zostaje tam, gdzie byl; poprzedni wynik znika
    scene_->set_search_highlight(QPainterPath(), false);
    shown_street_.reset();
    const search::Offset offset = search::offset_from_bbox(search::center(geometry), map->map_bounding_box());
    const QString distance = offset.distance_m < 1000
                                 ? tr("%1 m").arg(qRound(offset.distance_m))
                                 : tr("%1 km").arg(QLocale().toString(offset.distance_m / 1000, 'f', 1));
    const QString text = tr("%1 leży poza obszarem otwartej mapy (ok. %2 na %3 od jej krawędzi).\n"
                            "Zamontuj obszar, w którym leży szukane miejsce.")
                             .arg(what, distance, QString::fromStdString(offset.direction));
    emit message(tr("%1 - poza obszarem mapy").arg(what));
    if (interactive_) QMessageBox::information(parent_widget_, title, text);
    return false;
}

QPainterPath Search::canvas_path(const std::vector<std::vector<GeoPoint>>& geometry, bool closed) const {
    QPainterPath path;
    const Projection* projection = projection_();
    if (!projection) return path;
    for (const std::vector<GeoPoint>& part : geometry) {
        QPolygonF polygon;
        for (const GeoPoint& g : part) {
            const PointF p = projection->geo_to_canvas(g.latitude, g.longitude);
            polygon << QPointF(p.x, p.y);
        }
        if (closed && polygon.size() > 1 && polygon.first() != polygon.last()) polygon << polygon.first();
        if (closed) {
            path.addPolygon(polygon);
        } else if (!polygon.isEmpty()) {
            path.moveTo(polygon.first());
            for (int i = 1; i < polygon.size(); ++i) path.lineTo(polygon[i]);
        }
    }
    return path;
}

// ---- dzialki ----

void Search::search_parcel() {
    if (!scene_->map()) {
        QMessageBox::information(parent_widget_, tr("Szukaj działki"), tr("Najpierw otwórz mapę."));
        return;
    }
    bool ok = false;
    const QString query = QInputDialog::getText(
        parent_widget_, tr("Szukaj działki"),
        tr("Numer działki ewidencyjnej (usługa ULDK GUGiK, wymaga internetu):\n"
           "  • pełny identyfikator, np. 141201_1.0001.6509\n"
           "  • nazwa obrębu i numer, np. Krzeszowice 100"),
        QLineEdit::Normal, last_parcel_query_, &ok);
    if (!ok || query.trimmed().isEmpty()) return;
    last_parcel_query_ = query.trimmed();
    find_parcel(last_parcel_query_);
}

void Search::find_parcel(const QString& query) {
    start_request(url_provider_(query), tr("Szukam działki %1…").arg(query),
                  [this](QNetworkReply* reply) { parcel_reply_finished(reply); });
}

void Search::parcel_reply_finished(QNetworkReply* reply) {
    const QString title = tr("Szukaj działki");
    auto fail = [&](const QString& text) {
        emit message(text);
        if (interactive_) QMessageBox::warning(parent_widget_, title, text);
        emit parcel_search_finished(false);
    };
    if (reply->error() == QNetworkReply::OperationCanceledError) {
        emit parcel_search_finished(false);
        return;
    }
    if (reply->error() != QNetworkReply::NoError) {
        fail(tr("Błąd połączenia z usługą ULDK: %1").arg(reply->errorString()));
        return;
    }
    const QByteArray data = reply->readAll();
    const search::UldkResponse response = search::parse_uldk_response(std::string_view(data.constData(), data.size()));
    if (!response.ok) {
        fail(tr("Nie znaleziono działki: %1").arg(QString::fromStdString(response.error)));
        return;
    }
    if (response.parcels.empty()) {
        fail(tr("Nie znaleziono działki."));
        return;
    }
    int index = 0;
    if (response.parcels.size() > 1 && interactive_) {
        QStringList items;
        for (const search::Parcel& p : response.parcels) items << QString::fromStdString(search::parcel_description(p));
        index = choose_search_result(parent_widget_, title,
                                     tr("Znaleziono działek: %1. Wybierz:").arg(response.parcels.size()), items);
        if (index < 0) {
            emit parcel_search_finished(false);
            return;
        }
    }
    emit parcel_search_finished(show_parcel(response.parcels[static_cast<size_t>(index)]));
}

bool Search::show_parcel(const search::Parcel& parcel) {
    if (!projection_() || !scene_->map()) return false;
    const QString description = QString::fromStdString(search::parcel_description(parcel));
    search::Placement placement;
    if (!show_if_inside_map(parcel.rings, tr("Szukaj działki"), tr("Działka %1").arg(description), &placement))
        return false;
    const QPainterPath path = canvas_path(parcel.rings, true);
    scene_->set_search_highlight(path, true);
    shown_street_.reset();
    view_->show_scene_rect(path.boundingRect(), PARCEL_MIN_SCALE);
    QString text = tr("Działka %1").arg(description);
    if (placement == search::Placement::Partial) text += tr(" - częściowo poza obszarem mapy");
    emit message(text);
    return true;
}

// ---- adresy ----

std::vector<search::Address> Search::parse_uug_response(const QByteArray& data, QString* error) {
    std::vector<search::Address> addresses;
    QJsonParseError parse_error;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parse_error);
    if (!doc.isObject()) {
        if (error) *error = tr("niepoprawna odpowiedź usługi");
        return addresses;
    }
    const QJsonObject root = doc.object();
    const QString type = root.value("type").toString();
    const search::Address::Kind kind = type == "street" ? search::Address::Kind::Street
                                       : type == "city" ? search::Address::Kind::City
                                                        : search::Address::Kind::Address;
    if (root.contains("notice") && error) *error = root.value("notice").toString();
    // "results": {"1": {...}, "2": {...}} (kolejnosc wedlug numeru), czasem null
    const QJsonObject results = root.value("results").toObject();
    QStringList keys = results.keys();
    std::sort(keys.begin(), keys.end(), [](const QString& a, const QString& b) { return a.toInt() < b.toInt(); });
    auto text = [](const QJsonObject& o, const char* key) {
        const QJsonValue v = o.value(QLatin1String(key));
        return v.isString() ? v.toString().trimmed().toStdString() : std::string();
    };
    for (const QString& key : keys) {
        const QJsonObject o = results.value(key).toObject();
        search::Address a;
        a.kind = kind;
        a.city = text(o, "city");
        a.citypart = text(o, "citypart");
        a.street = text(o, "street");
        a.number = text(o, "number");
        a.code = text(o, "code");
        a.units = text(o, "jednostka");
        const QJsonValue accuracy = o.value("accuracy");
        a.accuracy = accuracy.isString() ? accuracy.toString().toDouble() : accuracy.toDouble(1);
        a.geometry = search::parse_wkt_rings(text(o, "geometry_wkt"));
        if (a.geometry.empty()) {
            // bez geometrii - punkt z x, y (przy srid=4326 dlugosc i szerokosc)
            bool ok_x = false, ok_y = false;
            const double x = o.value("x").toVariant().toString().toDouble(&ok_x);
            const double y = o.value("y").toVariant().toString().toDouble(&ok_y);
            if (ok_x && ok_y) a.geometry = {{GeoPoint{y, x}}};
        }
        if (!a.geometry.empty()) addresses.push_back(std::move(a));
    }
    return addresses;
}

void Search::search_address() {
    const QString title = tr("Szukaj adresu");
    if (!scene_->map()) {
        QMessageBox::information(parent_widget_, title, tr("Najpierw otwórz mapę."));
        return;
    }
    bool ok = false;
    const QString query = QInputDialog::getText(
        parent_widget_, title,
        tr("Adres (usługa UUG GUGiK, wymaga internetu):\n"
           "  • miejscowość, ulica numer, np. Zgierz, Kościuszki 1\n"
           "  • miejscowość numer (bez ulic), np. Królewskie Brzeziny 13\n"
           "  • miejscowość, ulica - cała ulica\n"
           "  • miejscowość"),
        QLineEdit::Normal, last_address_query_, &ok);
    if (!ok || query.trimmed().isEmpty()) return;
    last_address_query_ = query.trimmed();
    find_address(last_address_query_);
}

void Search::find_address(const QString& query) {
    start_request(address_url_provider_(query), tr("Szukam adresu %1…").arg(query),
                  [this](QNetworkReply* reply) { address_reply_finished(reply); });
}

void Search::address_reply_finished(QNetworkReply* reply) {
    const QString title = tr("Szukaj adresu");
    auto fail = [&](const QString& text) {
        emit message(text);
        if (interactive_) QMessageBox::warning(parent_widget_, title, text);
        emit address_search_finished(false);
    };
    if (reply->error() == QNetworkReply::OperationCanceledError) {
        emit address_search_finished(false);
        return;
    }
    if (reply->error() != QNetworkReply::NoError) {
        fail(tr("Błąd połączenia z usługą UUG: %1").arg(reply->errorString()));
        return;
    }
    QString error;
    const std::vector<search::Address> addresses = parse_uug_response(reply->readAll(), &error);
    if (addresses.empty()) {
        fail(error.isEmpty() ? tr("Nie znaleziono adresu.") : tr("Nie znaleziono adresu: %1").arg(error));
        return;
    }
    int index = 0;
    // lista tez dla jednego wyniku, gdy usluga dopasowala go tylko w przyblizeniu (np. inna ulica) - zeby nie
    // przeskoczyc po cichu w inne miejsce; przy pelnych nazwach (Andersa -> Generała Władysława Andersa)
    // dokladnosc tez bywa nizsza, wiec decyzja nalezy do uzytkownika
    const bool approximate = addresses.size() == 1 && addresses[0].accuracy < 1;
    if ((addresses.size() > 1 || approximate) && interactive_) {
        QStringList items;
        for (const search::Address& a : addresses) items << QString::fromStdString(search::address_description(a));
        const QString label = approximate ? tr("Znaleziono podobny adres - sprawdź, czy o niego chodziło:")
                                          : tr("Znaleziono adresów: %1. Wybierz:").arg(addresses.size());
        index = choose_search_result(parent_widget_, title, label, items);
        if (index < 0) {
            emit address_search_finished(false);
            return;
        }
    }
    emit address_search_finished(show_address(addresses[static_cast<size_t>(index)]));
}

bool Search::show_address(const search::Address& address) {
    const Projection* projection = projection_();
    if (!projection || !scene_->map() || address.geometry.empty()) return false;
    const QString description = QString::fromStdString(search::address_description(address));
    search::Placement placement;
    if (!show_if_inside_map(address.geometry, tr("Szukaj adresu"), tr("Adres %1").arg(description), &placement))
        return false;
    const bool point = address.geometry.size() == 1 && address.geometry[0].size() == 1;
    if (point) {
        const GeoPoint g = address.geometry[0][0];
        const PointF p = projection->geo_to_canvas(g.latitude, g.longitude);
        scene_->set_search_marker(QPointF(p.x, p.y));
        shown_street_.reset();
        // miejscowosc - szerszy widok niz pojedynczy budynek
        const double min_scale = address.kind == search::Address::Kind::City ? CITY_MIN_SCALE : ADDRESS_MIN_SCALE;
        view_->show_scene_rect(QRectF(QPointF(p.x, p.y), QSizeF(0, 0)), min_scale);
    } else {
        const QPainterPath path = canvas_path(address.geometry, false);
        scene_->set_search_highlight(path, false);
        view_->show_scene_rect(path.boundingRect(), STREET_MIN_SCALE);
        if (address.kind == search::Address::Kind::Street) shown_street_ = address;
        else shown_street_.reset();
    }
    QString text = tr("Adres %1").arg(description);
    if (shown_street_) text += tr(" (Edit → Szukaj → Utwórz polilinię z ulicy)");
    if (placement == search::Placement::Partial) text += tr(" - częściowo poza obszarem mapy");
    emit message(text);
    return true;
}

bool Search::can_convert_street() const {
    // Esc albo nowa mapa zdejmuja podswietlenie - wtedy ulicy juz nie ma czego zamieniac
    return shown_street_ && scene_->map() && scene_->has_search_highlight();
}

int Search::create_street_polylines(long long type, int level) {
    if (!can_convert_street()) return 0;
    const Projection* projection = projection_();
    if (!projection) return 0;
    const search::Address street = *shown_street_;
    std::vector<std::string> fields;
    if (!street.street.empty()) fields.push_back("Label=" + encoding::utf8_to_cp1250(street.street));
    if (!street.city.empty()) fields.push_back("Miasto=" + encoding::utf8_to_cp1250(street.city));
    QUndoStack* stack = scene_->undo_stack();
    const long long previous_type = scene_->last_used_type(ObjectKind::Polyline);
    scene_->set_last_used_type(ObjectKind::Polyline, type);  // create_object nadaje ostatnio uzyty typ
    std::vector<size_t> created;
    if (stack) stack->beginMacro(tr("Utwórz polilinię z ulicy"));
    for (const std::vector<GeoPoint>& line : search::merge_line_parts(street.geometry)) {
        std::vector<QPointF> nodes;
        for (const GeoPoint& g : line) {
            const PointF p = projection->geo_to_canvas(g.latitude, g.longitude);
            nodes.emplace_back(p.x, p.y);
        }
        if (nodes.size() < 2) continue;
        if (auto index = scene_->create_object(ObjectKind::Polyline, nodes, fields, {}, level)) created.push_back(*index);
    }
    if (stack) stack->endMacro();
    if (created.empty()) {
        scene_->set_last_used_type(ObjectKind::Polyline, previous_type);
        return 0;
    }
    // create_object zaznacza tylko ostatni obiekt - zaznaczamy wszystkie nowe
    scene_->clearSelection();
    for (size_t index : created)
        if (MapObjectItem* item = scene_->item_for_object(index)) item->graphics_item()->setSelected(true);
    // podswietlenie zdjete - ulica jest juz w mapie (i nie da sie jej zamienic drugi raz przez pomylke)
    scene_->set_search_highlight(QPainterPath(), false);
    shown_street_.reset();
    return static_cast<int>(created.size());
}

void Search::convert_street_to_polylines() {
    const QString title = tr("Utwórz polilinię z ulicy");
    if (!can_convert_street()) {
        QMessageBox::information(parent_widget_, title,
                                 tr("Najpierw znajdź ulicę: Edit → Szukaj → Adresu…, np. „Łódź, Piotrkowska” "
                                    "(miejscowość i ulica bez numeru)."));
        return;
    }
    const long long last = scene_->last_used_type(ObjectKind::Polyline);
    ChangeTypeDialog dialog(ObjectKind::Polyline, MapStyles::is_road(last) ? last : 0x6, 1, scene_->styles(),
                            parent_widget_);
    dialog.set_texts(title, tr("Type nowej polilinii (ulica %1):")
                                .arg(QString::fromStdString(search::address_description(*shown_street_))));
    if (dialog.exec() != QDialog::Accepted || !dialog.chosen_type()) return;
    // jak przy rysowaniu i zamianie sladow GPS: biezacy poziom mapy, na poziomie > 0 ostrzezenie
    const int level = scene_->map_level();
    if (!confirm_creation_level(parent_widget_, level)) return;
    const QString name = QString::fromStdString(shown_street_->street);
    const int created = create_street_polylines(*dialog.chosen_type(), level);
    emit message(created ? tr("Utworzono polilinie z ulicy %1: %2").arg(name).arg(created)
                         : tr("Nie udało się utworzyć polilinii z ulicy %1.").arg(name));
}

// ---- ulice w mapie ----

std::vector<search::StreetMatch> Search::find_streets(const QString& street, const QString& city) const {
    const MapData* map = scene_->map();
    if (!map) return {};
    auto roads = [](const MapObject& o) {
        return o.kind() == ObjectKind::Polyline && o.type && MapStyles::is_road(*o.type);
    };
    return search::find_streets(*map, encoding::utf8_to_cp1250(street.trimmed().toStdString()),
                                encoding::utf8_to_cp1250(city.trimmed().toStdString()), roads);
}

void Search::search_street() {
    const QString title = tr("Szukaj ulicy");
    if (!scene_->map()) {
        QMessageBox::information(parent_widget_, title, tr("Najpierw otwórz mapę."));
        return;
    }
    QDialog dialog(parent_widget_);
    dialog.setWindowTitle(title);
    auto* form = new QFormLayout(&dialog);
    auto* street_edit = new QLineEdit(last_street_, &dialog);
    auto* city_edit = new QLineEdit(last_city_, &dialog);
    street_edit->setPlaceholderText(tr("np. Piotrkowska"));
    city_edit->setPlaceholderText(tr("dowolna"));
    form->addRow(tr("&Ulica:"), street_edit);
    form->addRow(tr("&Miejscowość:"), city_edit);
    form->addRow(new QLabel(tr("Wystarczą fragmenty słów w dowolnej kolejności; wielkość liter i polskie znaki "
                               "nie mają znaczenia."),
                            &dialog));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    street_edit->selectAll();
    if (dialog.exec() != QDialog::Accepted || street_edit->text().trimmed().isEmpty()) return;
    last_street_ = street_edit->text().trimmed();
    last_city_ = city_edit->text().trimmed();

    const std::vector<search::StreetMatch> matches = find_streets(last_street_, last_city_);
    if (matches.empty()) {
        const QString text = last_city_.isEmpty()
                                 ? tr("Nie znaleziono ulicy „%1”.").arg(last_street_)
                                 : tr("Nie znaleziono ulicy „%1” w miejscowości „%2”.").arg(last_street_, last_city_);
        emit message(text);
        QMessageBox::information(parent_widget_, title, text);
        return;
    }
    int index = 0;
    if (matches.size() > 1) {
        QStringList items;
        for (const search::StreetMatch& m : matches) items << street_title(m);
        // find_streets zwraca najwyzej 500 grup - wtedy lista nie jest pelna
        const QString label = matches.size() >= 500
                                  ? tr("Znaleziono ponad %1 ulic - pokazano pierwsze. Doprecyzuj nazwę albo miejscowość:")
                                        .arg(matches.size())
                                  : tr("Znaleziono ulic: %1. Wybierz:").arg(matches.size());
        index = choose_search_result(parent_widget_, title, label, items);
        if (index < 0) return;
    }
    show_street(matches[static_cast<size_t>(index)]);
}

void Search::show_street(const search::StreetMatch& match) {
    const MapData* map = scene_->map();
    if (!map) return;
    QPainterPath path;
    for (size_t i : match.objects) {
        const MapObject& obj = map->objects()[i];
        if (!obj.data || obj.data->data_levels().empty()) continue;
        const std::vector<Poly>* polys = obj.data->polys_for_data_level(obj.data->data_levels().front());
        if (!polys) continue;
        for (const Poly& poly : *polys) {
            if (poly.empty()) continue;
            path.moveTo(poly.front().x(), poly.front().y());
            for (size_t n = 1; n < poly.size(); ++n) path.lineTo(poly[n].x(), poly[n].y());
        }
    }
    scene_->set_search_highlight(path, false);
    shown_street_.reset();  // ulica z mapy juz jest polilinia
    view_->show_scene_rect(path.boundingRect(), STREET_MIN_SCALE);
    emit message(tr("Ulica %1").arg(street_title(match)));
}

// ---- ulice z UUG dodawane do mapy ----

std::string fold_utf8(const QString& text) {
    return search::fold_cp1250(encoding::utf8_to_cp1250(text.trimmed().toStdString()));
}

StreetOutcome evaluate_street(const QString& city, const std::vector<search::Address>& addresses, const QString& notice,
                              const GeoBBox& map_bbox) {
    StreetOutcome out;
    if (addresses.empty()) {
        out.reason = notice.isEmpty() ? QString("usługa UUG nie znalazła ulicy") : "usługa UUG: " + notice;
        return out;
    }
    const std::string city_key = fold_utf8(city);
    const search::Address* best = nullptr;
    for (const search::Address& a : addresses) {
        if (a.kind != search::Address::Kind::Street || a.accuracy < 0.999) continue;
        if (fold_utf8(QString::fromStdString(a.city)) == city_key ||
            fold_utf8(QString::fromStdString(a.citypart)) == city_key) {
            best = &a;
            break;
        }
    }
    if (!best) {
        out.reason = "brak dokładnego trafienia ulicy w tej miejscowości w usłudze UUG";
        for (const search::Address& a : addresses) {
            if (out.similar.size() >= 5) break;
            out.similar << QString::fromStdString(search::address_description(a));
        }
        return out;
    }
    const search::Placement placement = search::placement(best->geometry, map_bbox);
    if (placement == search::Placement::Outside) {
        const search::Offset offset = search::offset_from_bbox(search::center(best->geometry), map_bbox);
        out.reason = QString("ulica leży poza obszarem mapy (ok. %1 km na %2 od jej krawędzi)")
                         .arg(offset.distance_m / 1000, 0, 'f', 1)
                         .arg(QString::fromStdString(offset.direction));
        return out;
    }
    if (search::merge_line_parts(best->geometry).empty()) {
        out.reason = "usługa UUG nie podała przebiegu ulicy";
        return out;
    }
    out.found = true;
    out.address = *best;
    if (placement == search::Placement::Partial) out.note = "częściowo poza obszarem mapy";
    return out;
}

std::vector<size_t> existing_street_objects(const MapData& map, const QString& street, const QString& city,
                                            long long type) {
    // droga albo polilinia typu, ktory nadajemy (np. typ spoza drog - ponowne dodanie nie dubluje ulic)
    auto roads = [type](const MapObject& o) {
        return o.kind() == ObjectKind::Polyline && o.type && (MapStyles::is_road(*o.type) || *o.type == type);
    };
    // te same slowa w dowolnej kolejnosci, numer drogi przed nazwa pomijany (StreetMatch::exact)
    std::vector<size_t> ids;
    for (const search::StreetMatch& m : search::find_streets(map, encoding::utf8_to_cp1250(street.trimmed().toStdString()),
                                                             encoding::utf8_to_cp1250(city.trimmed().toStdString()), roads))
        if (m.exact) ids.insert(ids.end(), m.objects.begin(), m.objects.end());
    return ids;
}

}  // namespace pwm::gui
