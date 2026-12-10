#include "properties_dock.hpp"

#include <QCheckBox>
#include <QAbstractItemView>
#include <QComboBox>
#include <QCompleter>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QRegularExpression>
#include <QEvent>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIntValidator>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QApplication>
#include <QClipboard>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QTabWidget>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "map_items.hpp"
#include "map_styles.hpp"
#include "misc.hpp"

namespace pwm::gui {

namespace {

QString to_ui(const std::string& cp1250) { return QString::fromStdString(encoding::cp1250_to_utf8(cp1250)); }
QString to_ui(const std::optional<std::string>& cp1250) { return cp1250 ? to_ui(*cp1250) : QString(); }

// Tekst z pola -> wartosc w obiekcie (cp1250); puste pole to brak wartosci.
std::optional<std::string> from_ui(const QString& text) {
    const QString t = text.trimmed();
    if (t.isEmpty()) return std::nullopt;
    return encoding::utf8_to_cp1250(t.toStdString());
}

std::optional<long long> number_from_ui(const QString& text) {
    bool ok = false;
    const long long v = text.trimmed().toLongLong(&ok);
    return ok ? std::optional<long long>(v) : std::nullopt;
}

// styl numeracji <-> pozycja na liscie (jak w Pythonie: N i brak to "None")
int style_index(const std::optional<std::string>& style) {
    if (!style) return 0;
    if (*style == "E") return 1;
    if (*style == "O") return 2;
    if (*style == "B") return 3;
    return 0;
}

std::optional<std::string> style_from_index(int index) {
    switch (index) {
        case 1: return std::string("E");
        case 2: return std::string("O");
        case 3: return std::string("B");
        default: return std::nullopt;
    }
}

QString geo_text(const Projection* projection, const Node& node) {
    if (!projection) return {};
    try {
        GeoPoint g = projection->canvas_to_geo(node.x(), node.y());
        return QString::asprintf("%.6f, %.6f", g.latitude, g.longitude);
    } catch (const std::exception&) {
        return {};
    }
}

QPainterPath poly_path(const Poly& poly, bool polygon) {
    QPolygonF pp;
    for (const Node& n : poly) pp.append(QPointF(n.x(), n.y()));
    if (polygon && !pp.isEmpty() && pp.first() != pp.last()) pp.append(pp.first());
    QPainterPath path;
    path.addPolygon(pp);
    return path;
}

// Czesci poziomu polygonu: dla kazdej numer czesci zewnetrznej, w ktorej lezy (Inner), albo -1 (Outer).
// Jak fill_map_object_properteies_elements: czesc zawarta w poprzedniej zewnetrznej jest wewnetrzna (dziura),
// inaczej zaczyna nowa czesc zewnetrzna. Puste czesci sa pomijane (-1). Dla polilinii i POI same -1.
std::vector<long> part_parents(const std::vector<Poly>& polys, bool polygon) {
    std::vector<long> parents(polys.size(), -1);
    if (!polygon) return parents;
    long outer = -1;
    QPainterPath outer_path;
    for (size_t i = 0; i < polys.size(); ++i) {
        if (polys[i].empty()) continue;
        const QPainterPath path = poly_path(polys[i], true);
        if (outer >= 0 && outer_path.contains(path)) {
            parents[i] = outer;
            outer_path.addPath(path);
        } else {
            outer = static_cast<long>(i);
            outer_path = path;
        }
    }
    return parents;
}

// Wspolrzedne geograficzne wezlow; nullopt, gdy projekcja nie ma przeksztalcenia odwrotnego (UTM).
std::optional<std::vector<GeoPoint>> geo_points(const Projection* projection, const Poly& poly) {
    if (!projection) return std::nullopt;
    std::vector<GeoPoint> points;
    points.reserve(poly.size());
    try {
        for (const Node& n : poly) points.push_back(projection->canvas_to_geo(n.x(), n.y()));
    } catch (const std::exception&) {
        return std::nullopt;
    }
    return points;
}

// do 1 km2 w m2, powyzej w km2
QString area_text(double m2) {
    if (m2 < 1e6) return QString::asprintf("%.0f m²", m2);
    return QString::asprintf("%.3f km²", m2 / 1e6);
}

// do 1 km w m, powyzej w km
QString length_text(double m) {
    if (m < 1000) return QString::asprintf("%.1f m", m);
    return QString::asprintf("%.3f km", m / 1000);
}

// Czy linia (closed: pierscien polygonu) przecina sama siebie - sprawdzane tylko wlasciwe przeciecia
// niesasiednich odcinkow (bez stykow w wierzcholkach). Dla bardzo duzych czesci (koszt n^2) pomijane.
bool self_intersects(const Poly& poly, bool closed) {
    const size_t n = poly.size();
    if (n < 4 || n > 3000) return false;
    const size_t segments = closed ? n : n - 1;
    auto pt = [&](size_t i) { return poly[i % n].pos(); };
    auto orient = [](PointF a, PointF b, PointF c) {
        const double v = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        return (v > 0) - (v < 0);
    };
    for (size_t i = 0; i < segments; ++i) {
        const PointF a = pt(i), b = pt(i + 1);
        for (size_t j = i + 2; j < segments; ++j) {
            if (closed && i == 0 && j == segments - 1) continue;  // sasiednie przez domkniecie
            const PointF c = pt(j), d = pt(j + 1);
            if (orient(a, b, c) * orient(a, b, d) < 0 && orient(c, d, a) * orient(c, d, b) < 0) return true;
        }
    }
    return false;
}

// Tekst okna edycji wezlow -> punkty. Linia: "szerokosc dlugosc" (separator: spacje, przecinek lub sredniki,
// nawiasy jak w pliku mp sa dopuszczalne); puste linie pomijane. Zwraca opis bledu albo pusty tekst.
QString parse_geo_lines(const QString& text, std::vector<GeoPoint>& out) {
    static const QRegularExpression separators("[\\s,;()]+");
    const QStringList lines = text.split('\n');
    for (int i = 0; i < lines.size(); ++i) {
        const QStringList parts = lines[i].split(separators, Qt::SkipEmptyParts);
        if (parts.isEmpty()) continue;
        bool ok_lat = false, ok_lon = false;
        const double lat = parts.size() == 2 ? parts[0].toDouble(&ok_lat) : 0;
        const double lon = parts.size() == 2 ? parts[1].toDouble(&ok_lon) : 0;
        if (!ok_lat || !ok_lon)
            return QObject::tr("Linia %1: oczekiwano dwóch liczb „szerokość długość”, np. 50.951950 18.251240.")
                .arg(i + 1);
        if (lat < -85 || lat > 85 || lon < -180 || lon > 180)
            return QObject::tr("Linia %1: współrzędne poza zakresem (szerokość ±85, długość ±180).").arg(i + 1);
        out.push_back({lat, lon});
    }
    return {};
}

// Klucz porownania wezlow starego i nowego tekstu: wspolrzedne zaokraglone do 6 miejsc (jak w tekscie okna).
std::pair<long long, long long> geo_key(GeoPoint g) {
    return {std::llround(g.latitude * 1e6), std::llround(g.longitude * 1e6)};
}

// Pary (stary indeks, nowy indeks) wezlow niezmienionych: wspolny poczatek i koniec, srodek przez LCS
// (dla bardzo dlugich zmienionych fragmentow bez LCS - wezly dopasowane tylko po pozycji).
std::vector<std::pair<size_t, size_t>> match_nodes(const std::vector<std::pair<long long, long long>>& a,
                                                   const std::vector<std::pair<long long, long long>>& b) {
    size_t prefix = 0;
    while (prefix < a.size() && prefix < b.size() && a[prefix] == b[prefix]) ++prefix;
    size_t suffix = 0;
    while (suffix < a.size() - prefix && suffix < b.size() - prefix &&
           a[a.size() - 1 - suffix] == b[b.size() - 1 - suffix])
        ++suffix;
    std::vector<std::pair<size_t, size_t>> pairs;
    for (size_t i = 0; i < prefix; ++i) pairs.emplace_back(i, i);
    const size_t n = a.size() - prefix - suffix, m = b.size() - prefix - suffix;
    if (n > 0 && m > 0 && n * m <= 4'000'000) {
        std::vector<std::vector<unsigned>> lcs(n + 1, std::vector<unsigned>(m + 1, 0));
        for (size_t i = n; i-- > 0;)
            for (size_t j = m; j-- > 0;)
                lcs[i][j] = a[prefix + i] == b[prefix + j] ? lcs[i + 1][j + 1] + 1
                                                           : std::max(lcs[i + 1][j], lcs[i][j + 1]);
        size_t i = 0, j = 0;
        while (i < n && j < m) {
            if (a[prefix + i] == b[prefix + j]) {
                pairs.emplace_back(prefix + i, prefix + j);
                ++i, ++j;
            } else if (lcs[i + 1][j] >= lcs[i][j + 1]) {
                ++i;
            } else {
                ++j;
            }
        }
    }
    for (size_t k = 0; k < suffix; ++k) pairs.emplace_back(a.size() - suffix + k, b.size() - suffix + k);
    return pairs;
}

constexpr int ROUTE_PARAMS = 12;
// karta Elements: pozycja "DataN" ma numer poziomu w LEVEL_ROLE; czesci - poziom i numer w Qt::UserRole (kolumny 0, 1)
constexpr int LEVEL_ROLE = Qt::UserRole + 10;
constexpr int MAX_DATA_LEVEL = 4;  // Data0..Data4 (MAP_LEVELS)
const char* const ROUTE_CHECK_NAMES[ROUTE_PARAMS] = {
    nullptr, nullptr, "One way", "Route is toll", "No emergency", "No delivery", "No car/motorcycle",
    "No bus", "No taxi", "No pedestrian", "No bicycle", "No truck"};

}  // namespace

PropertiesDock::PropertiesDock(MapScene* scene, QWidget* parent) : QDockWidget(parent), scene_(scene) {
    setWindowTitle(tr("Właściwości"));
    setObjectName("properties_dock");
    tabs_ = new QTabWidget(this);
    tabs_->addTab(build_main_tab(), tr("Główny"));
    tabs_->addTab(build_address_tab(), tr("Adres"));
    tabs_->addTab(build_elements_tab(), tr("Elements"));
    tabs_->addTab(build_routing_tab(), tr("Routing"));
    tabs_->addTab(build_nodes_tab(), tr("Węzły"));
    setWidget(tabs_);
    refresh();
}

// ---------------------------------------------------------------- budowa kart
QWidget* PropertiesDock::build_main_tab() {
    auto* page = new QWidget;
    auto* box = new QVBoxLayout(page);
    auto* form = new QFormLayout;

    // wyszukiwanie typu jak TypeComboBox w Pythonie (type_selector.hpp)
    type_ = new TypeComboBox(page);
    connect(type_, &QComboBox::activated, this, &PropertiesDock::type_chosen);
    form->addRow(tr("Type"), type_);

    const char* label_names[3] = {"Label", "Label2", "Label3"};
    for (int i = 0; i < 3; ++i) {
        labels_[i] = new QLineEdit(page);
        connect(labels_[i], &QLineEdit::editingFinished, this, [this, i] {
            const QString text = labels_[i]->text();
            commit(tr("Zmień label%1").arg(i + 1), [&](MapObject& o) {
                std::optional<std::string>* fields[3] = {&o.label1, &o.label2, &o.label3};
                *fields[i] = from_ui(text);
            });
        });
        form->addRow(label_names[i], labels_[i]);
    }

    end_level_ = new QComboBox(page);
    for (int i = 0; i < 6; ++i) end_level_->addItem(QString::number(i));
    connect(end_level_, &QComboBox::activated, this, [this](int index) {
        commit(tr("Zmiana endlevel"), [index](MapObject& o) { o.endlevel = index; });
    });
    end_level_->installEventFilter(this);  // cyfry wybieraja EndLevel zamiast globalnego poziomu mapy
    form->addRow(tr("EndLevel"), end_level_);
    box->addLayout(form);

    auto* dir_box = new QHBoxLayout;
    dir_box->addWidget(new QLabel(tr("Polyline has direction"), page));
    dir_indicator_ = new QCheckBox(page);
    connect(dir_indicator_, &QCheckBox::clicked, this, [this](bool on) {
        commit(on ? tr("Dodaj jednokierunkowość") : tr("Usuń jednokierunkowość"),
               [on](MapObject& o) { o.dirindicator = on; });
    });
    dir_box->addWidget(dir_indicator_);
    reverse_ = new QPushButton(tr("Revert direction"), page);
    connect(reverse_, &QPushButton::clicked, scene_, &MapScene::reverse_selected_polylines);
    dir_box->addWidget(reverse_);
    dir_box->addStretch();
    box->addLayout(dir_box);

    box->addWidget(new QLabel(tr("Comment (mapper's private note stored in MP file only)"), page));
    comment_ = new QPlainTextEdit(page);
    comment_->installEventFilter(this);  // zapis po opuszczeniu pola, jak CommentTextEdit
    box->addWidget(comment_);

    box->addWidget(new QLabel(tr("Extras"), page));
    extras_ = new QTableWidget(0, 2, page);
    extras_->setHorizontalHeaderLabels({tr("Klucz"), tr("Wartość")});
    extras_->horizontalHeader()->setStretchLastSection(true);
    // klucz zajmuje tyle, ile potrzebuje; za dluga wartosc traci poczatek, koniec zostaje widoczny
    extras_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    extras_->setTextElideMode(Qt::ElideLeft);
    // bez tego Qt zawija tekst (domyslnie wordWrap) i skraca ostatnia widoczna linie zawsze od prawej,
    // ignorujac textElideMode
    extras_->setWordWrap(false);
    extras_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(extras_, &QTableWidget::cellChanged, this, [this] { extras_edited(); });
    connect(extras_, &QTableWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QMenu menu;
        const int row = std::max(extras_->currentRow(), 0);
        menu.addAction(tr("Kopiuj"), [this] {
            if (QMimeData* mime = copy_extras()) QApplication::clipboard()->setMimeData(mime);
        });
        menu.addAction(tr("Wklej"), [this] { paste_extras(QApplication::clipboard()->mimeData()); });
        menu.addSeparator();
        menu.addAction(tr("Dodaj wiersz powyżej"), [this, row] { extras_->insertRow(row); });
        menu.addAction(tr("Dodaj wiersz poniżej"), [this, row] { extras_->insertRow(row + 1); });
        menu.addAction(tr("Usuń wiersz"), [this] {
            if (extras_->currentRow() < 0) return;
            extras_->removeRow(extras_->currentRow());
            extras_edited();
        });
        menu.exec(extras_->viewport()->mapToGlobal(pos));
    });
    box->addWidget(extras_);
    return page;
}

QWidget* PropertiesDock::build_address_tab() {
    auto* page = new QWidget;
    auto* form = new QFormLayout(page);
    auto add = [&](QLineEdit*& edit, const QString& name, const QString& undo_text,
                   std::optional<std::string> MapObject::*field) {
        edit = new QLineEdit(page);
        QLineEdit* e = edit;
        connect(e, &QLineEdit::editingFinished, this, [this, e, undo_text, field] {
            const QString text = e->text();
            commit(undo_text, [&](MapObject& o) { o.*field = from_ui(text); });
        });
        form->addRow(name, e);
    };
    add(street_desc_, tr("Street name"), tr("zmiana StreetDesc"), &MapObject::streetdesc);
    add(house_number_, tr("House number"), tr("zmiana HouseNumber"), &MapObject::housenumber);
    add(phone_, tr("Phone number"), tr("zmiana PhoneNumber"), &MapObject::phone);
    return page;
}

QWidget* PropertiesDock::build_elements_tab() {
    auto* page = new QWidget;
    auto* box = new QVBoxLayout(page);
    elements_ = new QTreeWidget(page);
    elements_->setColumnCount(4);
    elements_->setHeaderLabels(
        {tr("Nr Data/Nr poly"), tr("Inner/Outer"), tr("Lat/Lon 1 punkt"), tr("Pole/Długość")});
    connect(elements_, &QTreeWidget::itemSelectionChanged, this, &PropertiesDock::element_selected);
    elements_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(elements_, &QTreeWidget::customContextMenuRequested, this, &PropertiesDock::elements_context_menu);
    box->addWidget(elements_);
    return page;
}

QWidget* PropertiesDock::build_routing_tab() {
    auto* page = new QWidget;
    auto* form = new QFormLayout(page);
    route_combos_[0] = new QComboBox(page);
    route_combos_[0]->addItems({"(0) 3mph/5kmh", "(1) 15mph/20kmh", "(2) 25mph/40kmh", "(3) 35mph/60kmh",
                                "(4) 50mph/80kmh", "(5) 60mph/90kmh", "(6) 70mph/110kmh", "(7) no limit"});
    form->addRow(tr("Speed limit"), route_combos_[0]);
    route_combos_[1] = new QComboBox(page);
    route_combos_[1]->addItems({"(0) residential/alley/unpaved/trail", "(1) roundabout/collector",
                                "(2) arterial/other HW", "(3) principal HW", "(4) major HW/ramp"});
    form->addRow(tr("Route class"), route_combos_[1]);
    for (QComboBox* combo : route_combos_)
        connect(combo, &QComboBox::activated, this, [this] { route_params_edited(); });
    for (int i = 2; i < ROUTE_PARAMS; ++i) {
        route_checks_[i] = new QCheckBox(page);
        connect(route_checks_[i], &QCheckBox::clicked, this, [this] { route_params_edited(); });
        form->addRow(tr(ROUTE_CHECK_NAMES[i]), route_checks_[i]);
    }
    return page;
}

PropertiesDock::NumberingSide PropertiesDock::build_numbering_side(const QString& title) {
    NumberingSide side;
    side.box = new QGroupBox(title);
    auto* form = new QFormLayout(side.box);
    side.style = new QComboBox(side.box);
    side.style->addItems({tr("None"), tr("Parzysty (2, 4, 6, 8)"), tr("Nieparzysty (1, 3, 5, 7)"),
                          tr("Ciągły (1, 2, 3, 4)")});
    connect(side.style, &QComboBox::activated, this, [this] { numbering_edited(); });
    form->addRow(tr("Styl numeracji"), side.style);
    auto line = [&](QLineEdit*& edit, const QString& name, bool number) {
        edit = new QLineEdit(side.box);
        if (number) edit->setValidator(new QIntValidator(0, 999999999, edit));
        connect(edit, &QLineEdit::editingFinished, this, [this] { numbering_edited(); });
        form->addRow(name, edit);
    };
    line(side.after, tr("Zacznij od"), true);
    line(side.before, tr("Skończ na"), true);
    line(side.zip, tr("Kod poczt."), false);
    line(side.city, tr("Miasto"), false);
    line(side.region, tr("Region"), false);
    line(side.country, tr("Państwo"), false);
    // bez stylu numeracji nie ma numeru poczatkowego
    connect(side.style, &QComboBox::activated, side.after,
            [style = side.style, after = side.after] { after->setEnabled(style->currentIndex() != 0); });
    return side;
}

QWidget* PropertiesDock::build_nodes_tab() {
    auto* page = new QWidget;
    auto* box = new QVBoxLayout(page);
    auto* steps = new QHBoxLayout;
    prev_node_ = new QPushButton(tr("Poprzedni"), page);
    next_node_ = new QPushButton(tr("Następny"), page);
    prev_node_->setToolTip(tr("Przejdź do poprzedniego węzła (P)"));
    next_node_->setToolTip(tr("Przejdź do następnego węzła (N)"));
    // Skrot z przyciskiem jako rodzicem dziala w calym oknie (tez z fokusem na mapie), ale tylko gdy przycisk
    // jest widoczny i wlaczony - czyli przy pokazanej karcie wezlow i istniejacym sasiednim wezle. W polach
    // tekstowych litera sie wpisuje (QLineEdit przejmuje ShortcutOverride). Nie QAbstractButton::setShortcut:
    // ten klika przez animateClick() z opoznieniem ok. 100 ms.
    auto* prev_key = new QShortcut(QKeySequence(Qt::Key_P), prev_node_);
    auto* next_key = new QShortcut(QKeySequence(Qt::Key_N), next_node_);
    connect(prev_key, &QShortcut::activated, this, [this] { step_node(-1); });
    connect(next_key, &QShortcut::activated, this, [this] { step_node(1); });
    connect(prev_node_, &QPushButton::clicked, this, [this] { step_node(-1); });
    connect(next_node_, &QPushButton::clicked, this, [this] { step_node(1); });
    steps->addWidget(prev_node_);
    steps->addWidget(next_node_);
    box->addLayout(steps);
    auto* form = new QFormLayout;
    node_has_numbers_ = new QCheckBox(page);
    connect(node_has_numbers_, &QCheckBox::clicked, this, &PropertiesDock::node_numbers_toggled);
    form->addRow(tr("Węzeł ma numerację"), node_has_numbers_);
    box->addLayout(form);
    left_ = build_numbering_side(tr("Lewa strona numeracji po węźle"));
    right_ = build_numbering_side(tr("Prawa strona numeracji po węźle"));
    box->addWidget(left_.box);
    box->addWidget(right_.box);

    auto* hlevel_box = new QGroupBox(tr("Hlevel na węźle"), page);
    auto* hlevel_form = new QFormLayout(hlevel_box);
    hlevel_ = new QComboBox(hlevel_box);
    hlevel_->addItem(tr("Brak"));
    for (int v = -2; v < 16; ++v) hlevel_->addItem(QString::number(v), v);
    connect(hlevel_, &QComboBox::activated, this, [this](int index) {
        const OptInt value = index > 0 ? OptInt(hlevel_->itemData(index).toLongLong()) : std::nullopt;
        commit_node(tr("Zmiana HLevel"), [value](DataX& data, const GripRef& g) {
            data.set_hlevel_to_node(g.level, g.poly, static_cast<long>(g.node), value);
        });
    });
    hlevel_form->addRow(tr("Hlevel dla węzła"), hlevel_);
    box->addWidget(hlevel_box);
    box->addStretch();
    return page;
}

// ---------------------------------------------------------------- wypelnianie
const MapObject* PropertiesDock::object() const {
    MapData* map = scene_->map();
    if (!map || !obj_ || *obj_ >= map->objects().size()) return nullptr;
    return &map->objects()[*obj_];
}

void PropertiesDock::refresh() {
    obj_.reset();
    grip_.reset();
    const std::vector<MapObjectItem*> selected = scene_->selected_object_items();
    if (selected.size() == 1) obj_ = selected.front()->object_index();
    const MapObject* o = object();
    if (!o || o->deleted || !o->data) {
        obj_.reset();
        for (int i = 0; i < tabs_->count(); ++i) tabs_->setTabEnabled(i, false);
        tabs_->setCurrentIndex(MainTab);  // po wylaczeniu kart Qt przestawia biezaca na ostatnia
        scene_->highlight_path(QPainterPath(), false);
        last_obj_.reset();
        return;
    }
    const auto& g = scene_->active_grip();
    if (scene_->tool() == Tool::EditNodes && g && g->obj == *obj_) grip_ = *g;

    filling_ = true;
    if (grip_) {
        // jak set_dock_mode_edit_nodes: tylko karta wezlow
        for (int i = 0; i < tabs_->count(); ++i) tabs_->setTabEnabled(i, i == NodesTab);
        tabs_->setCurrentIndex(NodesTab);
        fill_node();
    } else {
        const ObjectKind kind = o->kind();
        tabs_->setTabEnabled(MainTab, true);
        tabs_->setTabEnabled(AddressTab, kind == ObjectKind::Poi);
        tabs_->setTabEnabled(ElementsTab, true);
        tabs_->setTabEnabled(RoutingTab, kind == ObjectKind::Polyline);
        tabs_->setTabEnabled(NodesTab, false);
        // nowy obiekt: karta Główny; ten sam (panel wypelnia sie od nowa po kazdej zmianie) - karta zostaje
        if (last_obj_ != obj_ || !tabs_->isTabEnabled(tabs_->currentIndex())) tabs_->setCurrentIndex(MainTab);
        fill_object();
    }
    filling_ = false;
    last_obj_ = obj_;
}

void PropertiesDock::fill_object() {
    const MapObject& o = *object();
    fill_type();
    const std::optional<std::string>* label_values[3] = {&o.label1, &o.label2, &o.label3};
    for (int i = 0; i < 3; ++i) labels_[i]->setText(to_ui(*label_values[i]));
    {
        QSignalBlocker block(end_level_);
        while (end_level_->count() <= o.endlevel) end_level_->addItem(QString::number(end_level_->count()));
        end_level_->setCurrentIndex(static_cast<int>(std::max(0LL, o.endlevel)));
    }
    const bool polyline = o.kind() == ObjectKind::Polyline;
    dir_indicator_->setEnabled(polyline);
    reverse_->setEnabled(polyline);
    dir_indicator_->setChecked(polyline && o.dirindicator);

    QStringList comment_lines;
    if (o.comment)
        for (const auto& line : *o.comment) comment_lines << to_ui(line);
    comment_->setPlainText(comment_lines.join('\n'));
    comment_at_focus_ = comment_->toPlainText();

    {
        QSignalBlocker block(extras_);
        extras_->clearContents();
        extras_->setRowCount(static_cast<int>(o.others.size()) + 1);  // pusty wiersz na nowy wpis
        for (size_t row = 0; row < o.others.size(); ++row) {
            extras_->setItem(static_cast<int>(row), 0, new QTableWidgetItem(to_ui(o.others[row].first)));
            extras_->setItem(static_cast<int>(row), 1, new QTableWidgetItem(to_ui(o.others[row].second)));
        }
    }

    street_desc_->setText(to_ui(o.streetdesc));
    house_number_->setText(to_ui(o.housenumber));
    phone_->setText(to_ui(o.phone));
    fill_elements();
    fill_routing();
}

void PropertiesDock::fill_type() {
    const MapObject& o = *object();
    type_->set_kind(o.kind(), scene_->styles());
    type_->set_type(o.type);
}

void PropertiesDock::fill_elements() {
    const MapObject& o = *object();
    QSignalBlocker block(elements_);
    elements_->clear();
    scene_->highlight_path(QPainterPath(), false);
    const Projection* projection = o.projection();
    const bool polygon = o.kind() == ObjectKind::Polygon;
    for (int level : o.data->data_levels()) {
        const auto* polys = o.data->polys_for_data_level(level);
        if (!polys) continue;
        auto* level_item = new QTreeWidgetItem(elements_, {QString("Data%1").arg(level)});
        level_item->setData(0, LEVEL_ROLE, level);
        if (o.kind() == ObjectKind::Poi) {
            if (polys->empty() || polys->front().empty()) continue;
            auto* item =
                new QTreeWidgetItem(level_item, {"POI", "N/A", geo_text(projection, polys->front().front()), "N/A"});
            item->setData(0, Qt::UserRole, level);
            item->setData(1, Qt::UserRole, 0);
            continue;
        }
        // polygon: Inner pod swoja czescia Outer; pole netto czesci Outer (bez dziur), przy Inner pole dziury
        const std::vector<long> parents = part_parents(*polys, polygon);
        std::vector<QTreeWidgetItem*> items(polys->size(), nullptr);
        std::vector<double> measure(polys->size(), std::nan(""));
        for (size_t poly_num = 0; poly_num < polys->size(); ++poly_num) {
            const Poly& poly = (*polys)[poly_num];
            if (poly.empty()) continue;
            const long parent = parents[poly_num];
            auto* item = new QTreeWidgetItem(parent >= 0 ? items[parent] : level_item);
            items[poly_num] = item;
            item->setText(0, QString("Poly: %1").arg(poly_num));
            item->setText(1, polygon ? (parent >= 0 ? "Inner" : "Outer") : "N/A");
            item->setText(2, geo_text(projection, poly.front()));
            item->setToolTip(3, tr("Węzłów: %1").arg(poly.size()));
            item->setData(0, Qt::UserRole, level);
            item->setData(1, Qt::UserRole, static_cast<qulonglong>(poly_num));
            if (const auto points = geo_points(projection, poly))
                measure[poly_num] = polygon ? misc::spherical_area_m2(*points) : misc::geodesic_length_m(*points);
        }
        std::vector<double> net = measure;
        for (size_t i = 0; i < polys->size(); ++i)
            if (parents[i] >= 0) net[parents[i]] -= measure[i];
        for (size_t i = 0; i < polys->size(); ++i) {
            if (!items[i]) continue;
            if (std::isnan(net[i]))
                items[i]->setText(3, "N/A");
            else
                items[i]->setText(3, polygon ? area_text(std::max(net[i], 0.0)) : length_text(net[i]));
        }
    }
    elements_->expandAll();
}

void PropertiesDock::fill_routing() {
    const MapObject& o = *object();
    const std::array<long long, 12> values = o.routeparam.value_or(std::array<long long, 12>{});
    for (int i = 0; i < 2; ++i) {
        QSignalBlocker block(route_combos_[i]);
        route_combos_[i]->setCurrentIndex(static_cast<int>(values[i]) < route_combos_[i]->count()
                                              ? static_cast<int>(values[i])
                                              : -1);
    }
    for (int i = 2; i < ROUTE_PARAMS; ++i) route_checks_[i]->setChecked(values[i] != 0);
}

void PropertiesDock::set_numbering_fields_enabled(bool enabled) {
    for (NumberingSide* side : {&left_, &right_}) side->box->setEnabled(enabled);
}

void PropertiesDock::fill_node() {
    const MapObject& o = *object();
    const Node* node = o.data->poly_node(grip_->level, grip_->poly, static_cast<long>(grip_->node));
    if (!node) return;
    prev_node_->setEnabled(scene_->neighbour_grip(-1).has_value());
    next_node_->setEnabled(scene_->neighbour_grip(1).has_value());
    const NumbersDefinition* def = node->numbers();
    // definicja bez numerow nie jest numeracja (nie trafia do pliku MP) - checkbox musi dac sie odznaczyc
    node_has_numbers_->setChecked(node->has_numeration());
    set_numbering_fields_enabled(node->has_numeration());
    fill_numbering(def ? *def : NumbersDefinition{});
    QSignalBlocker block(hlevel_);
    const OptInt& h = node->hlevel();
    hlevel_->setCurrentIndex(h ? hlevel_->findData(QVariant::fromValue<long long>(*h)) : 0);
}

void PropertiesDock::fill_numbering(const NumbersDefinition& d) {
    auto fill_side = [](NumberingSide& side, const OptStr& style, const OptInt& after, const OptInt& before,
                        const OptStr& zip, const OptStr& city, const OptStr& region, const OptStr& country) {
        QSignalBlocker block(side.style);
        side.style->setCurrentIndex(style_index(style));
        side.after->setText(after ? QString::number(*after) : QString());
        side.after->setEnabled(side.style->currentIndex() != 0);
        side.before->setText(before ? QString::number(*before) : QString());
        side.zip->setText(to_ui(zip));
        side.city->setText(to_ui(city));
        side.region->setText(to_ui(region));
        side.country->setText(to_ui(country));
    };
    fill_side(left_, d.left_side_numbering_style, d.left_side_number_after, d.left_side_number_before,
              d.left_side_zip_code, d.left_side_city, d.left_side_region, d.left_side_country);
    fill_side(right_, d.right_side_numbering_style, d.right_side_number_after, d.right_side_number_before,
              d.right_side_zip_code, d.right_side_city, d.right_side_region, d.right_side_country);
}

// ---------------------------------------------------------------- zmiany
void PropertiesDock::commit(const QString& text, const std::function<void(MapObject&)>& change) {
    const MapObject* o = object();
    if (filling_ || !o || grip_) return;
    MapObject after = *o;
    change(after);
    const int precision = scene_->map()->precision();
    if (after.to_mp_record(precision) == o->to_mp_record(precision)) return;  // nic sie nie zmienilo
    scene_->replace_object(*obj_, std::move(after), text);
}

bool PropertiesDock::commit_node(const QString& text, const std::function<void(DataX&, const GripRef&)>& change) {
    const MapObject* o = object();
    if (filling_ || !o || !grip_ || !o->data) return false;
    MapObject after = *o;
    try {
        change(*after.data, *grip_);
    } catch (const MpError&) {
        return false;
    }
    const int precision = scene_->map()->precision();
    if (after.to_mp_record(precision) == o->to_mp_record(precision)) return false;
    scene_->replace_object(*obj_, std::move(after), text);
    return true;
}

void PropertiesDock::type_chosen(int index) {
    if (index < 0) return;
    const long long new_type = type_->itemData(index).toLongLong();
    // nowe obiekty tego rodzaju dostaja ten typ (last_used_type w Pythonie)
    if (const MapObject* o = object()) scene_->set_last_used_type(o->kind(), new_type);
    commit(tr("Edycja type na: 0x%1").arg(new_type, 0, 16), [new_type](MapObject& o) { o.type = new_type; });
}

bool PropertiesDock::eventFilter(QObject* watched, QEvent* event) {
    if (watched == end_level_ && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {
        // Lista EndLevel z fokusem: cyfra wybiera poziom na liscie, a nie przelacza poziomu mapy (skroty 0-4
        // z menu View). ShortcutOverride zaakceptowany = skrot globalny nie odpala, klawisz trafia tutaj.
        auto* key = static_cast<QKeyEvent*>(event);
        const Qt::KeyboardModifiers mods = key->modifiers() & ~Qt::KeypadModifier;
        const int index = key->key() - Qt::Key_0;
        if (mods == Qt::NoModifier && index >= 0 && index <= 9 && index < end_level_->count()) {
            event->accept();
            if (event->type() == QEvent::KeyPress && index != end_level_->currentIndex()) {
                end_level_->setCurrentIndex(index);
                emit end_level_->activated(index);
            }
            return true;
        }
    }
    if (watched == comment_) {
        if (event->type() == QEvent::FocusIn)
            comment_at_focus_ = comment_->toPlainText();
        else if (event->type() == QEvent::FocusOut && comment_->toPlainText() != comment_at_focus_)
            comment_edited();
    }
    return QDockWidget::eventFilter(watched, event);
}

void PropertiesDock::comment_edited() {
    QStringList lines = comment_->toPlainText().split('\n');
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty()) lines.removeLast();
    commit(tr("Zmiana komentarza"), [&](MapObject& o) {
        if (lines.isEmpty()) {
            o.comment.reset();
            return;
        }
        std::vector<std::string> comment;
        for (const QString& line : lines) comment.push_back(encoding::utf8_to_cp1250(line.toStdString()));
        o.comment = std::move(comment);
    });
}

void PropertiesDock::extras_edited() {
    // jak ExtrasTable.get_current_content: klucz bez '=' i niepusta wartosc
    std::vector<std::pair<std::string, std::string>> others;
    for (int row = 0; row < extras_->rowCount(); ++row) {
        const QTableWidgetItem* key_item = extras_->item(row, 0);
        const QTableWidgetItem* value_item = extras_->item(row, 1);
        const QString key = key_item ? key_item->text().trimmed() : QString();
        const QString value = value_item ? value_item->text().trimmed() : QString();
        if (key.isEmpty() || key.contains('=') || value.isEmpty()) continue;
        others.emplace_back(encoding::utf8_to_cp1250(key.toStdString()), encoding::utf8_to_cp1250(value.toStdString()));
    }
    commit(tr("Zmiana extras"), [&](MapObject& o) { o.others = others; });
}

QMimeData* PropertiesDock::copy_extras(bool all) const {
    // wiersze, w ktorych zaznaczono klucz albo wartosc (jak ExtrasTable.copy); all - wszystkie komorki
    if (all && (!obj_ || grip_)) return nullptr;
    QJsonArray pairs;
    QString text;
    for (int row = 0; row < extras_->rowCount(); ++row) {
        QString key, value;
        if (const QTableWidgetItem* k = extras_->item(row, 0); k && (all || k->isSelected())) key = k->text();
        if (const QTableWidgetItem* v = extras_->item(row, 1); v && (all || v->isSelected())) value = v->text();
        if (key.isEmpty() && value.isEmpty()) continue;
        pairs.append(QJsonArray{key, value});
        text += key + '\t' + value + '\n';
    }
    if (pairs.isEmpty()) return nullptr;
    auto* mime = new QMimeData;
    mime->setData(QStringLiteral("application/json"), QJsonDocument(pairs).toJson(QJsonDocument::Compact));
    mime->setText(text);
    return mime;
}

void PropertiesDock::paste_extras(const QMimeData* mime) {
    if (!mime || !object() || grip_) return;
    std::vector<std::pair<QString, QString>> pairs;
    bool from_json = false;
    if (mime->hasFormat(QStringLiteral("application/json"))) {
        // lista par [klucz, wartosc]
        const QJsonArray array = QJsonDocument::fromJson(mime->data(QStringLiteral("application/json"))).array();
        from_json = !array.isEmpty();
        for (const QJsonValue& v : array) {
            const QJsonArray pair = v.toArray();
            // inne dane JSON to obiekty mapy (rekordy mp) - nie wklejamy ich ani ich tekstu do tabeli
            if (pair.size() != 2) return;
            pairs.emplace_back(pair[0].toString(), pair[1].toString());
        }
    }
    if (!from_json && mime->hasText()) {
        // tekst: wiersze "klucz<TAB>wartosc" albo "klucz=wartosc" (np. z pliku mp albo arkusza)
        for (const QString& line : mime->text().split('\n')) {
            if (line.trimmed().isEmpty()) continue;
            int sep = line.indexOf('\t');
            if (sep < 0) sep = line.indexOf('=');
            if (sep < 0)
                pairs.emplace_back(line.trimmed(), QString());
            else
                pairs.emplace_back(line.left(sep).trimmed(), line.mid(sep + 1).trimmed());
        }
    }
    if (pairs.empty()) return;
    {
        QSignalBlocker block(extras_);
        int row = std::max(extras_->currentRow(), 0);
        for (const auto& [key, value] : pairs) {
            if (row >= extras_->rowCount()) extras_->insertRow(extras_->rowCount());
            if (!key.isEmpty()) extras_->setItem(row, 0, new QTableWidgetItem(key));
            if (!value.isEmpty()) extras_->setItem(row, 1, new QTableWidgetItem(value));
            ++row;
        }
    }
    extras_edited();
}

void PropertiesDock::clear_selected_extras() {
    const QList<QTableWidgetItem*> selected = extras_->selectedItems();
    if (selected.isEmpty()) return;
    {
        QSignalBlocker block(extras_);
        for (QTableWidgetItem* item : selected) item->setText(QString());
    }
    extras_edited();
}

void PropertiesDock::route_params_edited() {
    std::array<long long, 12> values{};
    for (int i = 0; i < 2; ++i) values[i] = std::max(route_combos_[i]->currentIndex(), 0);
    for (int i = 2; i < ROUTE_PARAMS; ++i) values[i] = route_checks_[i]->isChecked() ? 1 : 0;
    commit(tr("modyfikacja RouteParams"), [&](MapObject& o) { o.set_route_values(values); });
}

void PropertiesDock::numbering_edited() {
    if (filling_ || !grip_) return;
    NumbersDefinition def;
    auto read_side = [](NumberingSide& side, OptStr& style, OptInt& after, OptInt& before, OptStr& zip,
                                     OptStr& city, OptStr& region, OptStr& country) {
        style = style_from_index(side.style->currentIndex());
        // jak command_numeration_style_edited: wybrany styl wymaga numeru poczatkowego, a "None" go czysci
        // (inaczej numer "po" zostaje i wezel dalej zaczyna numeracje)
        if (style && side.after->text().trimmed().isEmpty()) side.after->setText("0");
        if (!style) side.after->clear();
        after = number_from_ui(side.after->text());
        before = number_from_ui(side.before->text());
        zip = from_ui(side.zip->text());
        city = from_ui(side.city->text());
        region = from_ui(side.region->text());
        country = from_ui(side.country->text());
    };
    read_side(left_, def.left_side_numbering_style, def.left_side_number_after, def.left_side_number_before,
              def.left_side_zip_code, def.left_side_city, def.left_side_region, def.left_side_country);
    read_side(right_, def.right_side_numbering_style, def.right_side_number_after, def.right_side_number_before,
              def.right_side_zip_code, def.right_side_city, def.right_side_region, def.right_side_country);
    commit_node(tr("Zmiana numeracji"), [&](DataX& data, const GripRef& g) {
        Node* node = data.poly_node(g.level, g.poly, static_cast<long>(g.node));
        if (!node) return;
        node->set_numbers(def);
        data.clean_numbers_definitions(g.level, g.poly);
    });
}

void PropertiesDock::step_node(int delta) {
    if (!grip_) return;
    if (const auto g = scene_->neighbour_grip(delta)) scene_->activate_grip(*g);  // panel odswiezy sygnal sceny
}

void PropertiesDock::node_numbers_toggled(bool on) {
    if (filling_ || !grip_) return;
    std::optional<NumbersDefinition> calculated;
    const bool committed =
        commit_node(on ? tr("Dodaj numerację") : tr("Usuń numerację"), [on, &calculated](DataX& data, const GripRef& g) {
            Node* node = data.poly_node(g.level, g.poly, static_cast<long>(g.node));
            if (!node) return;
            if (on) {
                // jak switch_on_of_numerations: numeracja wyliczona z sasiednich wezlow
                calculated = data.calculated_housenumber_defs_for_node(g.level, g.poly, g.node);
                node->set_numbers(calculated ? *calculated : NumbersDefinition{});
            } else {
                node->set_numbers(std::optional<NumbersDefinition>());
            }
            data.clean_numbers_definitions(g.level, g.poly);
        });
    if (committed) return;  // panel odswiezyl sie po zmianie na stosie undo
    if (on) {
        // Nic nie zapisano (np. droga bez numeracji: pusta definicja nie zmienia rekordu MP). Jak w Pythonie:
        // checkbox zostaje zaznaczony, pola sa wlaczone i czekaja na wybor stylu numeracji - dopiero on
        // (z numerem poczatkowym 0) zapisuje numeracje wezla.
        filling_ = true;
        set_numbering_fields_enabled(true);
        fill_numbering(calculated ? *calculated : NumbersDefinition{});
        filling_ = false;
        return;
    }
    refresh();
}

// ---------------------------------------------------------------- karta Elements: menu kontekstowe
void PropertiesDock::elements_context_menu(const QPoint& pos) {
    const MapObject* o = object();
    QTreeWidgetItem* item = elements_->itemAt(pos);
    if (!o || !item || grip_) return;
    QMenu menu;
    if (item->data(0, LEVEL_ROLE).isValid()) {
        // poziom: przenies / skopiuj na inny, wolny poziom (zajete poziomy wyszarzone)
        const int level = item->data(0, LEVEL_ROLE).toInt();
        for (const bool copy : {false, true}) {
            QMenu* sub = menu.addMenu(copy ? tr("Skopiuj na poziom") : tr("Przenieś na poziom"));
            for (int target = 0; target <= MAX_DATA_LEVEL; ++target) {
                if (target == level) continue;
                QAction* act = sub->addAction(QString("Data%1").arg(target));
                act->setEnabled(!o->data->data_level_index(target));
                connect(act, &QAction::triggered, this, [this, level, target, copy] { move_level(level, target, copy); });
            }
        }
    } else if (item->data(0, Qt::UserRole).isValid()) {
        // czesc: wraz z dziurami polygonu (pozycje Inner pod Outer)
        const int level = item->data(0, Qt::UserRole).toInt();
        std::vector<size_t> polys{static_cast<size_t>(item->data(1, Qt::UserRole).toULongLong())};
        for (int i = 0; i < item->childCount(); ++i)
            polys.push_back(static_cast<size_t>(item->child(i)->data(1, Qt::UserRole).toULongLong()));
        menu.addAction(tr("Usuń element"), this, [this, level, polys] { delete_element(level, polys); });
        menu.addAction(tr("Ekstrahuj element"), this, [this, level, polys] { extract_element(level, polys); });
        const size_t poly_num = polys.front();
        QAction* edit = menu.addAction(tr("Edytuj węzły"), this, [this, level, poly_num] { edit_nodes_dialog(level, poly_num); });
        edit->setEnabled(nodes_text(level, poly_num).has_value());
    }
    if (!menu.isEmpty()) menu.exec(elements_->viewport()->mapToGlobal(pos));
}

void PropertiesDock::delete_element(int level, const std::vector<size_t>& polys) {
    const MapObject* o = object();
    if (!o || !o->data || grip_) return;
    MapObject after = *o;
    after.data->delete_polys(level, polys);
    if (after.data->data_levels().empty()) {
        // ostatnia czesc obiektu - jak Delete
        scene_->delete_object(*obj_, tr("Usuń obiekt"));
        return;
    }
    after.bbox = after.data->obj_bounding_box();
    scene_->replace_object(*obj_, std::move(after), tr("Usuń element"));
}

void PropertiesDock::extract_element(int level, const std::vector<size_t>& polys) {
    const MapObject* o = object();
    if (!o || !o->data || grip_) return;
    const auto* level_polys = o->data->polys_for_data_level(level);
    if (!level_polys) return;
    if (polys.size() >= level_polys->size()) {
        emit message(tr("Nie można wyekstrahować jedynego elementu poziomu Data%1.").arg(level));
        return;
    }
    MapObject added = *o;  // te same wlasciwosci (typ, etykiety, Extras...)
    added.data = o->data->extract_polys(level, polys);
    added.bbox = added.data->obj_bounding_box();
    MapObject after = *o;
    after.data->delete_polys(level, polys);
    after.bbox = after.data->obj_bounding_box();
    scene_->replace_and_add(*obj_, std::move(after), std::move(added), tr("Ekstrahuj element"));
    emit message(tr("Wyekstrahowano element z poziomu Data%1 jako nowy obiekt.").arg(level));
}

std::optional<QString> PropertiesDock::nodes_text(int level, size_t poly_num) const {
    const MapObject* o = object();
    if (!o || !o->data) return std::nullopt;
    const auto* polys = o->data->polys_for_data_level(level);
    if (!polys || poly_num >= polys->size()) return std::nullopt;
    const auto points = geo_points(o->projection(), (*polys)[poly_num]);
    if (!points) return std::nullopt;
    QString text;
    for (const GeoPoint& g : *points) text += QString::asprintf("%.6f %.6f\n", g.latitude, g.longitude);
    return text;
}

QString PropertiesDock::edit_nodes(int level, size_t poly_num, const QString& text) {
    const MapObject* o = object();
    if (!o || !o->data || grip_) return tr("Brak obiektu do edycji.");
    const auto* polys = o->data->polys_for_data_level(level);
    if (!polys || poly_num >= polys->size()) return tr("Brak części Data%1 / Poly %2.").arg(level).arg(poly_num);
    const Poly& old_poly = (*polys)[poly_num];
    const Projection* projection = o->projection();
    const auto old_points = geo_points(projection, old_poly);
    if (!old_points) return tr("Projekcja mapy nie pozwala na edycję współrzędnych geograficznych.");

    std::vector<GeoPoint> points;
    if (QString error = parse_geo_lines(text, points); !error.isEmpty()) return error;
    const ObjectKind kind = o->kind();
    const bool polygon = kind == ObjectKind::Polygon;
    if (kind == ObjectKind::Poi && points.size() != 1) return tr("POI musi mieć dokładnie jeden węzeł.");
    if (kind == ObjectKind::Polyline && points.size() < 2) return tr("Polilinia musi mieć co najmniej 2 węzły.");
    if (polygon && points.size() < 3) return tr("Polygon musi mieć co najmniej 3 węzły.");

    // nowa czesc: niezmienione wezly zostaja (dokladna pozycja, numeracja, Hlevel), zmienione na tym samym
    // miejscu zachowuja atrybuty, nowe sa czyste
    std::vector<std::pair<long long, long long>> old_keys, new_keys;
    for (const GeoPoint& g : *old_points) old_keys.push_back(geo_key(g));
    for (const GeoPoint& g : points) new_keys.push_back(geo_key(g));
    auto pairs = match_nodes(old_keys, new_keys);
    pairs.emplace_back(old_poly.size(), points.size());  // wartownik
    Poly poly;
    poly.reserve(points.size());
    size_t lost = 0;  // usuniete wezly z numeracja albo Hlevel
    auto canvas_node = [&](size_t j, Node node) {
        const PointF p = projection->geo_to_canvas(points[j].latitude, points[j].longitude);
        node.set_pos(p);
        return node;
    };
    size_t oi = 0, ni = 0;
    for (const auto& [om, nm] : pairs) {
        // fragment zmieniony: old[oi, om) -> new[ni, nm)
        for (size_t k = 0; ni + k < nm; ++k)
            poly.push_back(canvas_node(ni + k, oi + k < om ? old_poly[oi + k] : Node()));
        for (size_t k = nm - ni; oi + k < om; ++k)
            if (old_poly[oi + k].has_numeration() || old_poly[oi + k].has_hlevel()) ++lost;
        if (om < old_poly.size()) poly.push_back(old_poly[om]);
        oi = om + 1;
        ni = nm + 1;
    }
    for (const Node& n : poly)
        if (!std::isfinite(n.x()) || !std::isfinite(n.y())) return tr("Nie można przeliczyć współrzędnych.");

    MapObject after = *o;
    after.data->set_poly_from_node_list(level, poly_num, poly);
    if (kind == ObjectKind::Polyline &&
        std::any_of(poly.begin(), poly.end(), [](const Node& n) { return n.has_numeration(); })) {
        try {
            after.data->clean_numbers_definitions(level, poly_num);
        } catch (const MpError&) {
        }
    }
    if (polygon) {
        // charakter czesci (Outer / Inner w ktorej czesci Outer) nie moze sie zmienic - ani edytowanej,
        // ani pozostalych czesci poziomu
        const auto before = part_parents(*polys, true);
        const auto now = part_parents(*after.data->polys_for_data_level(level), true);
        for (size_t i = 0; i < before.size(); ++i) {
            if (before[i] == now[i]) continue;
            auto describe = [](long parent) {
                return parent < 0 ? QString("Outer") : QString("Inner (w Poly: %1)").arg(parent);
            };
            return tr("Zmiana niedozwolona: Poly: %1 była %2, po edycji byłaby %3.")
                .arg(i)
                .arg(describe(before[i]), describe(now[i]));
        }
    }
    after.bbox = after.data->obj_bounding_box();
    const int precision = scene_->map()->precision();
    if (after.to_mp_record(precision) == o->to_mp_record(precision)) return {};  // nic sie nie zmienilo
    scene_->replace_object(*obj_, std::move(after), tr("Edytuj węzły"));
    QString note;
    if (lost > 0) note += tr(" Usunięte węzły z numeracją lub Hlevel: %1.").arg(lost);
    if (kind != ObjectKind::Poi && self_intersects(poly, polygon)) note += tr(" Uwaga: część przecina samą siebie.");
    emit message(tr("Zmieniono węzły Data%1 / Poly %2 (%3 węzłów).").arg(level).arg(poly_num).arg(poly.size()) + note);
    return {};
}

void PropertiesDock::edit_nodes_dialog(int level, size_t poly_num) {
    const std::optional<QString> text = nodes_text(level, poly_num);
    if (!text) {
        emit message(tr("Nie można edytować węzłów tej części (projekcja bez współrzędnych geograficznych)."));
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Edytuj węzły – Data%1, Poly %2").arg(level).arg(poly_num));
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(tr("Jeden węzeł w linii: szerokość długość, np. 50.951950 18.251240"), &dialog));
    auto* edit = new QPlainTextEdit(&dialog);
    edit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    edit->setLineWrapMode(QPlainTextEdit::NoWrap);
    edit->setPlainText(*text);
    layout->addWidget(edit);
    auto* error = new QLabel(&dialog);
    error->setWordWrap(true);
    error->setStyleSheet("color: #d03030;");
    error->hide();
    layout->addWidget(error);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        const QString message = edit_nodes(level, poly_num, edit->toPlainText());
        if (message.isEmpty()) {
            dialog.accept();
        } else {
            error->setText(message);
            error->show();
        }
    });
    dialog.resize(420, 520);
    dialog.exec();
}

void PropertiesDock::move_level(int from_level, int to_level, bool copy) {
    const MapObject* o = object();
    if (!o || !o->data || grip_) return;
    MapObject after = *o;
    if (!(copy ? after.data->copy_data_level(from_level, to_level) : after.data->move_data_level(from_level, to_level)))
        return;  // poziom docelowy zajety
    QString text = copy ? tr("Skopiuj Data%1 na poziom %2").arg(from_level).arg(to_level)
                        : tr("Przenieś Data%1 na poziom %2").arg(from_level).arg(to_level);
    // obiekt musi byc widoczny na poziomie z danymi
    const int max_level = after.data->max_data_level();
    QString note;
    if (after.endlevel < max_level) {
        note = tr(" (EndLevel podniesiony z %1 do %2)").arg(after.endlevel).arg(max_level);
        after.endlevel = max_level;
    }
    const int min_level = after.data->data_levels().empty() ? 0 : after.data->data_levels().front();
    const int shown_level = scene_->map_level();
    scene_->replace_object(*obj_, std::move(after), text + note);
    // na ogladanym poziomie obiekt moze zniknac (brak danych na tym i nizszych poziomach)
    if (min_level > shown_level) note += tr("; obiekt widoczny od poziomu %1").arg(min_level);
    emit message(text + note);
}

void PropertiesDock::element_selected() {
    const MapObject* o = object();
    const QList<QTreeWidgetItem*> items = elements_->selectedItems();
    if (!o || items.isEmpty() || !items.front()->data(0, Qt::UserRole).isValid()) {
        scene_->highlight_path(QPainterPath(), false);
        return;
    }
    const int level = items.front()->data(0, Qt::UserRole).toInt();
    const size_t poly_num = items.front()->data(1, Qt::UserRole).toULongLong();
    const auto* polys = o->data->polys_for_data_level(level);
    if (!polys || poly_num >= polys->size() || (*polys)[poly_num].empty()) return;
    const Poly& poly = (*polys)[poly_num];
    if (o->kind() == ObjectKind::Poi) {
        QPainterPath path;
        path.addEllipse(QPointF(poly.front().x(), poly.front().y()), 10, 10);
        scene_->highlight_path(path, true);
    } else {
        const bool polygon = o->kind() == ObjectKind::Polygon;
        scene_->highlight_path(poly_path(poly, polygon), polygon);
    }
}

}  // namespace pwm::gui
