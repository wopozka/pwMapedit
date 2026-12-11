#include "main_window.hpp"
#include "theme.hpp"

#include <QAbstractButton>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QKeySequence>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainterPath>
#include <QMimeData>
#include <QProgressBar>
#include <QSaveFile>
#include <QSettings>
#include <QTableWidget>
#include <QShortcut>
#include <QTimer>
#include <algorithm>
#include <set>
#include <tuple>
#include <QCursor>
#include <QGuiApplication>
#include <QScreen>
#include <QStatusBar>
#include <QToolBar>
#include <QUndoStack>
#include <QSignalBlocker>

#include "bookmarks.hpp"
#include "street_list.hpp"
#include "mcp_server.hpp"
#include "mcp_tools.hpp"
#include <QtConcurrent/QtConcurrentRun>

#include "label_dialog.hpp"
#include "map_items.hpp"
#include "map_scene.hpp"
#include "misc.hpp"
#include "map_styles.hpp"
#include "map_view.hpp"
#include "properties_dock.hpp"
#include "type_selector.hpp"
#include "search_dialogs.hpp"
#include "web_layers.hpp"
#include "gps_dock.hpp"
#include "gps_layers.hpp"

namespace pwm::gui {

namespace {

std::shared_ptr<LoadResult> load_map_file(const QString& file_name) {
    auto result = std::make_shared<LoadResult>();
    result->file_name = file_name;
    QElapsedTimer timer;
    timer.start();
    QFile file(file_name);
    if (!file.open(QIODevice::ReadOnly)) {
        result->error = QObject::tr("Nie można otworzyć pliku: %1").arg(file.errorString());
        return result;
    }
    QByteArray bytes = file.readAll();
    try {
        auto map = std::make_unique<MapData>(std::make_unique<MercatorProjection>());
        map->load_from_string(std::string(bytes.constData(), static_cast<size_t>(bytes.size())));
        result->map = std::move(map);
    } catch (const std::exception& e) {
        result->error = QObject::tr("Błąd wczytywania pliku: %1").arg(QString::fromLocal8Bit(e.what()));
    }
    result->seconds = timer.elapsed() / 1000.0;
    return result;
}

}  // namespace

MainWindow::MainWindow(const QString& icons_dir, QWidget* parent)
    : QMainWindow(parent), icons_dir_(icons_dir) {
    styles_ = std::make_unique<MapStyles>(icons_dir_);
    // ten sam plik ustawien co wersja Python (lista ostatnich plikow jest wspolna); PWMAPEDIT_SETTINGS - inny plik
    // (testy nie zmieniaja wtedy ustawien uzytkownika)
    settings_ = new QSettings(qEnvironmentVariable("PWMAPEDIT_SETTINGS", QDir::home().filePath(".pwmapedit.ini")),
                              QSettings::IniFormat, this);
    Theme::instance()->set_mode(theme_mode_from_name(settings_->value("theme").toString()));
    default_projection_ = std::make_unique<MercatorProjection>();
    bookmarks_ = new Bookmarks(this);
    undo_stack_ = new QUndoStack(this);

    auto* status = new QStatusBar(this);
    progress_bar_ = new QProgressBar(status);
    progress_bar_->setMaximumWidth(200);
    info_text_ = new QLabel(status);
    message_label_ = new QLabel(status);
    status->addWidget(progress_bar_);
    status->addWidget(info_text_);
    status->addPermanentWidget(message_label_);
    mcp_label_ = new QLabel(status);
    mcp_label_->hide();
    status->addPermanentWidget(mcp_label_);
    setStatusBar(status);

    scene_ = new MapScene(this);
    scene_->set_undo_stack(undo_stack_);
    scene_->setSceneRect(0, 0, 400, 200);
    view_ = new MapView(scene_, this);
    // mapa zawsze na bialym tle, niezaleznie od motywu okna (paleta ciemna dalaby czarne tlo)
    view_->setBackgroundBrush(Qt::white);
    view_->set_projection(default_projection_.get());
    setCentralWidget(view_);
    ruler_ = new MapRuler(view_, default_projection_.get());
    scene_->add_persistent_item(ruler_);
    view_->set_ruler(ruler_);

    web_layers_ = new WebLayers(view_, this);
    connect(view_, &MapView::view_changed, web_layers_, &WebLayers::update);
    // dzialki nad podkladem (np. ortofotomapa), ale pod obiektami mapy
    parcel_layer_ = new WebLayers(view_, this);
    parcel_layer_->set_z_value(-999);
    connect(view_, &MapView::view_changed, parcel_layer_, &WebLayers::update);
    search_ = new Search(this, scene_, view_, [this]() -> const Projection* {
        return map_ ? &map_->projection() : default_projection_.get();
    });

    properties_ = new PropertiesDock(scene_, this);
    addDockWidget(Qt::RightDockWidgetArea, properties_);
    // slady GPS: podklad do rysowania (nie zapisuje sie w mapie); panel jako druga karta obok wlasciwosci
    gps_layers_ = new GpsLayers(scene_, this);
    gps_dock_ = new GpsDock(gps_layers_, scene_, view_, this);
    addDockWidget(Qt::RightDockWidgetArea, gps_dock_);
    tabifyDockWidget(properties_, gps_dock_);
    properties_->raise();
    connect(gps_dock_, &GpsDock::load_requested, this, &MainWindow::load_gps_dialog);
    setAcceptDrops(true);
    // panel pokazuje zaznaczony obiekt albo wezel aktywnego uchwytu i wypelnia sie od nowa po kazdej zmianie
    connect(scene_, &QGraphicsScene::selectionChanged, properties_, &PropertiesDock::refresh);
    connect(scene_, &MapScene::active_grip_changed, properties_, &PropertiesDock::refresh);
    connect(scene_, &MapScene::tool_changed, properties_, &PropertiesDock::refresh);
    connect(undo_stack_, &QUndoStack::indexChanged, properties_, &PropertiesDock::refresh);
    connect(properties_, &PropertiesDock::message, this, &MainWindow::show_message);
    connect(scene_, &MapScene::message, this, &MainWindow::show_message);

    connect(scene_, &MapScene::progress, this, &MainWindow::set_progress);
    connect(view_, &MapView::status_message, info_text_, &QLabel::setText);
    connect(undo_stack_, &QUndoStack::cleanChanged, this, &MainWindow::update_window_title);
    connect(scene_, &MapScene::grip_hover_changed, this,
            [this](bool hovered) { set_single_key_shortcuts_enabled(!hovered); });

    create_actions_and_menus();
    create_toolbar();
    create_shortcuts();
    update_window_title();
    resize(1200, 800);
}

MainWindow::~MainWindow() {
    // agent nie moze juz niczego zmienic w trakcie niszczenia okna
    if (mcp_server_) mcp_server_->stop();
    // elementy sceny wskazuja na map_, wiec trzeba je usunac wczesniej
    if (load_watcher_) load_watcher_->waitForFinished();
    // widok nie moze odwolywac sie do linijki i sceny w trakcie ich niszczenia
    view_->set_ruler(nullptr);
    view_->setScene(nullptr);
    web_layers_->clear();
    parcel_layer_->clear();
    gps_layers_->clear_items();
    scene_->clear_map();
}

void MainWindow::create_actions_and_menus() {
    QMenu* file_menu = menuBar()->addMenu(tr("&File"));
    QAction* open = file_menu->addAction(tr("&Open"), this, &MainWindow::open_file_dialog);
    open->setShortcut(QKeySequence::Open);
    recent_files_menu_ = file_menu->addMenu(tr("Open &recent"));
    connect(recent_files_menu_, &QMenu::aboutToShow, this, &MainWindow::fill_recent_files_menu);
    file_menu->addAction(tr("Wczytaj ślady &GPS…"), this, &MainWindow::load_gps_dialog);
    file_menu->addSeparator();
    QAction* save = file_menu->addAction(tr("&Save map"), this, &MainWindow::save_map);
    save->setShortcut(QKeySequence::Save);
    QAction* save_as = file_menu->addAction(tr("Save map &as"), this, &MainWindow::save_map_as);
    save_as->setShortcut(QKeySequence::SaveAs);
    file_menu->addSeparator();
    file_menu->addAction(tr("&Zamknij"), this, &QWidget::close);

    QMenu* edit_menu = menuBar()->addMenu(tr("&Edit"));
    QAction* undo = undo_stack_->createUndoAction(this, tr("&Undo"));
    undo->setShortcut(QKeySequence::Undo);
    QAction* redo = undo_stack_->createRedoAction(this, tr("&Redo"));
    redo->setShortcut(QKeySequence::Redo);
    edit_menu->addAction(undo);
    edit_menu->addAction(redo);
    edit_menu->addSeparator();
    QAction* cut = edit_menu->addAction(tr("Cu&t"), this, &MainWindow::cut_action);
    cut->setShortcut(QKeySequence::Cut);
    QAction* copy = edit_menu->addAction(tr("&Copy"), this, &MainWindow::copy_action);
    copy->setShortcut(QKeySequence::Copy);
    QAction* paste = edit_menu->addAction(tr("&Paste"), this, &MainWindow::paste_action);
    paste->setShortcut(QKeySequence::Paste);
    QAction* del = edit_menu->addAction(tr("&Usuń"), this, &MainWindow::delete_action);
    del->setShortcut(QKeySequence::Delete);
    // cala tabela Extras zaznaczonego obiektu - tak jak kopiowanie zaznaczonych komorek
    QAction* copy_extras = edit_menu->addAction(tr("Kopiuj &Extras obiektu"), this, [this] {
        if (QMimeData* mime = properties_->copy_extras(true)) {
            QApplication::clipboard()->setMimeData(mime);
            show_message(tr("Skopiowano Extras"));
        }
    });
    copy_extras->setShortcut(QKeySequence(tr("Ctrl+Alt+C")));
    edit_menu->addSeparator();
    // Wlasciwosci zaznaczonych obiektow bez przeklikiwania panelu: skroty dwuklawiszowe z prefiksem d
    // (lewa reka w rzedzie asdf, jak d w / d s).
    QMenu* properties_menu = edit_menu->addMenu(tr("&Modyfikuj właściwości zaznaczenia"));
    QAction* change_type =
        properties_menu->addAction(tr("Zamień &type…"), this, &MainWindow::change_selected_type);
    change_type->setShortcut(QKeySequence(QStringLiteral("D, T")));
    // druga litera jak klawisz rysowania rodzaju, ktory ma powstac: f - polygon, b - polilinia
    QAction* to_polygon = properties_menu->addAction(tr("Zamień polilinię na pol&ygon"), this,
                                                     [this] { convert_selected(ObjectKind::Polyline); });
    to_polygon->setShortcut(QKeySequence(QStringLiteral("D, F")));
    QAction* to_polyline = properties_menu->addAction(tr("Zamień polygon na &polilinię"), this,
                                                      [this] { convert_selected(ObjectKind::Polygon); });
    to_polyline->setShortcut(QKeySequence(QStringLiteral("D, B")));
    properties_menu->addSeparator();
    QAction* label = properties_menu->addAction(tr("&Label…"), this, &MainWindow::edit_selected_label);
    label->setShortcut(QKeySequence(QStringLiteral("D, E")));
    QMenu* endlevel_menu = properties_menu->addMenu(tr("&EndLevel"));
    for (int level = 0; level <= 5; ++level) {
        QAction* act = endlevel_menu->addAction(tr("EndLevel = %1").arg(level), this,
                                                [this, level] { set_selected_endlevel(level); });
        act->setShortcut(QKeySequence(QStringLiteral("D, %1").arg(level)));
    }
    QAction* direction =
        properties_menu->addAction(tr("&Kierunek (DirIndicator) wł./wył."), this, &MainWindow::toggle_selected_direction);
    direction->setShortcut(QKeySequence(QStringLiteral("D, D")));
    QAction* reverse =
        properties_menu->addAction(tr("&Odwróć polilinię"), this, &MainWindow::reverse_selected_polylines);
    reverse->setShortcut(QKeySequence(QStringLiteral("D, R")));
    split_action_ = edit_menu->addAction(tr("&Podziel polilinię w węźle"), scene_, &MapScene::split_at_active_grip);
    merge_action_ = edit_menu->addAction(tr("Połą&cz polilinie"), this, &MainWindow::merge_polylines);
    // Insert w trybie edycji wezlow: nowy wezel pod kursorem (jak w Pythonie)
    QAction* insert_node = edit_menu->addAction(tr("&Wstaw węzeł pod kursorem"), this, [this] {
        // przy rysowaniu polilinii/polygonu Insert dodaje wezel rysowanego obiektu (jak w Pythonie)
        if (scene_->tool() == Tool::CreatePolyline || scene_->tool() == Tool::CreatePolygon)
            view_->creation_add_node();
        else
            scene_->insert_node_at(view_->current_scene_mouse_coords());
    });
    insert_node->setShortcut(QKeySequence(Qt::Key_Insert));
    edit_menu->addSeparator();
    QAction* go_to = edit_menu->addAction(tr("&Idź do współrzędnych"), this, &MainWindow::go_to_position);
    go_to->setShortcut(QKeySequence(tr("Ctrl+G")));
    // Szukaj: dzialki (usluga ULDK GUGiK) i ulice w mapie; wynik podswietlony, Esc zdejmuje podswietlenie
    QMenu* search_menu = edit_menu->addMenu(tr("&Szukaj"));
    QAction* find_street = search_menu->addAction(tr("&Ulicy…"), search_, &Search::search_street);
    find_street->setShortcut(QKeySequence(tr("Ctrl+F")));
    QAction* find_parcel = search_menu->addAction(tr("&Działki…"), search_, &Search::search_parcel);
    find_parcel->setShortcut(QKeySequence(tr("Ctrl+Shift+F")));
    QAction* find_address = search_menu->addAction(tr("&Adresu…"), search_, &Search::search_address);
    find_address->setShortcut(QKeySequence(tr("Ctrl+Shift+A")));
    search_menu->addSeparator();
    // tylko dla ulicy znalezionej przez Szukaj adresu (UUG) - dopoki jest podswietlona
    QAction* street_to_polyline =
        search_menu->addAction(tr("Utwórz &polilinię z ulicy"), search_, &Search::convert_street_to_polylines);
    connect(search_menu, &QMenu::aboutToShow, this,
            [this, street_to_polyline] { street_to_polyline->setEnabled(search_->can_convert_street()); });
    // po zamknieciu menu znow aktywna - inaczej stan z ostatniego otwarcia menu blokowalby wywolanie
    connect(search_menu, &QMenu::aboutToHide, this, [street_to_polyline] { street_to_polyline->setEnabled(true); });
    connect(search_, &Search::message, this, &MainWindow::show_message);

    QMenu* view_menu = menuBar()->addMenu(tr("&View"));
    view_menu->addAction(tr("&Zoom in"), view_, &MapView::zoom_in);
    view_menu->addAction(tr("&Zoom out"), view_, &MapView::zoom_out);
    QMenu* level_menu = view_menu->addMenu(tr("&Levels"));
    map_level_group_ = new QActionGroup(this);
    for (int level = 0; level < MAP_LEVELS; ++level) {
        QAction* act = level_menu->addAction(tr("&Level %1").arg(level));
        act->setCheckable(true);
        act->setChecked(level == 0);
        act->setData(level);
        // skrot klawiszowy 0-4 jak w wersji Python
        act->setShortcut(QKeySequence(QString::number(level)));
        connect(act, &QAction::triggered, this, [this, level] { select_map_level(level); });
        map_level_group_->addAction(act);
        map_level_actions_.append(act);
    }
    // Automatycznie: poziom wedlug skali. W tej samej grupie co poziomy (kropka), wiec wybor konkretnego
    // poziomu go wylacza. Zmiana skali uruchamia przebudowe z opoznieniem (kilka krokow kolka - jedna przebudowa).
    level_menu->addSeparator();
    auto_level_action_ = level_menu->addAction(tr("&Automatycznie"));
    auto_level_action_->setCheckable(true);
    // kropka - obok cyfr 0-4 wybierajacych konkretny poziom (w polach tekstowych kropka nadal sie wpisuje)
    auto_level_action_->setShortcut(QKeySequence(QStringLiteral(".")));
    map_level_group_->addAction(auto_level_action_);
    auto_level_timer_ = new QTimer(this);
    auto_level_timer_->setSingleShot(true);
    auto_level_timer_->setInterval(AUTO_LEVEL_DELAY_MS);
    connect(auto_level_timer_, &QTimer::timeout, this, &MainWindow::update_auto_map_level);
    connect(view_, &MapView::view_changed, this, [this] {
        if (auto_map_level()) auto_level_timer_->start();
    });
    connect(auto_level_action_, &QAction::toggled, this, [this](bool on) {
        if (on) {
            update_auto_map_level();
        } else {
            auto_level_timer_->stop();
            auto_level_action_->setText(tr("&Automatycznie"));
        }
    });
    // tryb automatyczny jest domyslny przy kazdym uruchomieniu (wybor nie jest zapamietywany)
    auto_level_action_->setChecked(true);
    // warstwy POI, polilinii, polygonow i szlakow (szlaki niezalezne od polilinii): ukrycie dla czytelnosci mapy
    // (razem z etykietami i ikonami); wybor zapamietany w ustawieniach. Scena moze sama wlaczyc warstwe (nowy
    // obiekt) - wtedy sygnal uaktualnia menu.
    QMenu* layers_menu = view_menu->addMenu(tr("&Warstwy"));
    for (auto [layer, text, key] :
         {std::tuple{MapLayer::Poi, tr("&POI"), "layer_poi"}, std::tuple{MapLayer::Polyline, tr("Po&lilinie"), "layer_polylines"},
          std::tuple{MapLayer::Polygon, tr("Poly&gony"), "layer_polygons"},
          std::tuple{MapLayer::Trail, tr("&Szlaki"), "layer_trails"}}) {
        QAction* act = layers_menu->addAction(text);
        act->setCheckable(true);
        act->setChecked(settings_->value(key, true).toBool());
        scene_->set_layer_visible(layer, act->isChecked());
        connect(act, &QAction::toggled, this, [this, layer, key](bool on) {
            scene_->set_layer_visible(layer, on);
            settings_->setValue(key, on);
        });
        connect(scene_, &MapScene::layer_visibility_changed, act, [act, layer](MapLayer changed, bool on) {
            if (changed == layer && act->isChecked() != on) act->setChecked(on);
        });
    }
    // wypelnienie polygonow: stale, przezroczyste (jak zaznaczone) albo tylko kontury; wybor zapamietany
    // w ustawieniach (polygon_fill; starsze wersje zapisywaly tylko transparent_polygons)
    QMenu* fill_menu = view_menu->addMenu(tr("&Wypełnienie polygonów"));
    auto* fill_group = new QActionGroup(this);
    const QString fill_name = settings_->value(
        "polygon_fill", settings_->value("transparent_polygons", false).toBool() ? "transparent" : "solid").toString();
    for (auto [fill, name, text] : {std::tuple{PolygonFill::Solid, "solid", tr("&Stałe")},
                                    std::tuple{PolygonFill::Transparent, "transparent", tr("&Transparentne")},
                                    std::tuple{PolygonFill::Outline, "outline", tr("Tylko &kontury")}}) {
        QAction* act = fill_menu->addAction(text);
        act->setCheckable(true);
        fill_group->addAction(act);
        if (fill_name == QLatin1String(name)) {
            act->setChecked(true);
            scene_->set_polygon_fill(fill);
        }
        connect(act, &QAction::triggered, this, [this, fill, name] {
            scene_->set_polygon_fill(fill);
            settings_->setValue("polygon_fill", QString::fromLatin1(name));
        });
    }
    if (!fill_group->checkedAction()) fill_group->actions().front()->setChecked(true);  // nieznana wartosc - stale
    // obwodki drog: ciemniejsza, szersza linia pod droga; wybor zapamietany w ustawieniach
    QAction* casing = view_menu->addAction(tr("&Obwódki dróg"));
    casing->setCheckable(true);
    casing->setChecked(settings_->value("road_casing", false).toBool());
    scene_->set_road_casing(casing->isChecked());
    connect(casing, &QAction::toggled, this, [this](bool on) {
        scene_->set_road_casing(on);
        settings_->setValue("road_casing", on);
    });
    // ikony pieszego i roweru wzdluz szlakow; wybor zapamietany w ustawieniach
    QAction* trails = view_menu->addAction(tr("&Ikony szlaków"));
    trails->setCheckable(true);
    trails->setChecked(settings_->value("trail_icons", true).toBool());
    scene_->set_trail_icons(trails->isChecked());
    connect(trails, &QAction::toggled, this, [this](bool on) {
        scene_->set_trail_icons(on);
        settings_->setValue("trail_icons", on);
    });
    // ikony routingu: zakaz ruchu i oplata na drogach; wybor zapamietany w ustawieniach
    QAction* routing = view_menu->addAction(tr("Ikony &routingu"));
    routing->setCheckable(true);
    routing->setChecked(settings_->value("routing_icons", true).toBool());
    scene_->set_routing_icons(routing->isChecked());
    connect(routing, &QAction::toggled, this, [this](bool on) {
        scene_->set_routing_icons(on);
        settings_->setValue("routing_icons", on);
    });
    // ikony na wspolnych odcinkach nalozonych drog (duze skale); wybor zapamietany w ustawieniach
    QAction* overlaps = view_menu->addAction(tr("Ikony &nałożonych dróg"));
    overlaps->setCheckable(true);
    overlaps->setChecked(settings_->value("overlap_icons", true).toBool());
    scene_->set_overlap_icons(overlaps->isChecked());
    connect(overlaps, &QAction::toggled, this, [this](bool on) {
        scene_->set_overlap_icons(on);
        settings_->setValue("overlap_icons", on);
    });
    // motyw okna (mapa zostaje jasna); wybor zapamietany w ustawieniach, domyslnie wedlug systemu
    QMenu* theme_menu = view_menu->addMenu(tr("&Motyw"));
    auto* theme_group = new QActionGroup(this);
    for (auto [mode, text] : {std::pair{ThemeMode::System, tr("&Systemowy")}, std::pair{ThemeMode::Light, tr("&Jasny")},
                              std::pair{ThemeMode::Dark, tr("&Ciemny")}}) {
        QAction* act = theme_menu->addAction(text);
        act->setCheckable(true);
        act->setData(static_cast<int>(mode));
        theme_group->addAction(act);
        theme_actions_.append(act);
        connect(act, &QAction::triggered, this, [this, mode] { set_theme_mode(mode); });
    }

    // Bookmarki: zapamietane miejsca; lista odswiezana przy kazdym otwarciu menu
    bookmarks_menu_ = menuBar()->addMenu(tr("&Bookmarki"));
    connect(bookmarks_menu_, &QMenu::aboutToShow, this, &MainWindow::fill_bookmarks_menu);
    fill_bookmarks_menu();

    // Weblayers: jedna warstwa naraz albo zadna; E wlacza/wylacza ostatnio uzywana (background_on_off)
    QMenu* web_menu = menuBar()->addMenu(tr("&Weblayers"));
    web_layer_group_ = new QActionGroup(this);
    web_layer_group_->setExclusionPolicy(QActionGroup::ExclusionPolicy::ExclusiveOptional);
    for (web::Layer layer : {web::Layer::Osm, web::Layer::GeoportalOrto, web::Layer::GoogleOrto}) {
        QAction* act = web_menu->addAction(QString::fromLatin1(web::layer_name(layer)));
        act->setCheckable(true);
        act->setData(static_cast<int>(layer));
        web_layer_group_->addAction(act);
    }
    connect(web_layer_group_, &QActionGroup::triggered, this, [this] {
        QAction* checked = web_layer_group_->checkedAction();
        if (checked) last_web_layer_action_ = checked;
        web_layers_->set_layer(checked ? std::optional<web::Layer>(static_cast<web::Layer>(checked->data().toInt()))
                                       : std::nullopt);
    });
    web_menu->addSeparator();
    QAction* toggle = web_menu->addAction(tr("Włącz/wyłącz tło"), this, [this] {
        QAction* act = last_web_layer_action_ ? last_web_layer_action_ : web_layer_group_->actions().value(0);
        if (act) act->trigger();
    });
    toggle->setShortcut(QKeySequence(tr("e")));
    web_menu->addSeparator();
    // nakladka niezalezna od podkladu - mozna ja wlaczyc np. na ortofotomapie
    parcel_layer_action_ = web_menu->addAction(tr("&Działki (Geoportal)"));
    parcel_layer_action_->setCheckable(true);
    parcel_layer_action_->setToolTip(tr("Granice i numery działek ewidencyjnych (KIEG), widoczne od skali ok. 1:15000"));
    connect(parcel_layer_action_, &QAction::toggled, this, [this](bool on) {
        parcel_layer_->set_layer(on ? std::optional<web::Layer>(web::Layer::GeoportalParcels) : std::nullopt);
    });

    QMenu* tools_menu = menuBar()->addMenu(tr("&Tools"));
    tools_group_ = new QActionGroup(this);
    QAction* select = tools_menu->addAction(tr("&Select objects"));
    select->setCheckable(true);
    select->setChecked(true);
    select->setShortcut(QKeySequence(tr("s")));
    select->setData(static_cast<int>(Tool::SelectObjects));
    connect(select, &QAction::triggered, this, [this] {
        scene_->clearSelection();
        scene_->set_tool(Tool::SelectObjects);
    });
    tools_group_->addAction(select);
    // pozostale narzedzia: (nazwa, skrot jak w Pythonie, narzedzie)
    struct ToolDef {
        QString name;
        QString shortcut;
        Tool tool;
    };
    const ToolDef tools[] = {
        {tr("&Edit nodes"), "m", Tool::EditNodes},
        {tr("&Point"), "a", Tool::CreatePoint},
        {tr("P&olyline"), "b", Tool::CreatePolyline},
        {tr("Polyline: &circle"), QString(), Tool::CreatePolylineCircle},
        {tr("Poly&gon"), "f", Tool::CreatePolygon},
    };
    for (const ToolDef& def : tools) {
        if (def.tool == Tool::CreatePoint) tools_menu->addSeparator();
        QAction* act = tools_menu->addAction(def.name);
        act->setCheckable(true);
        if (!def.shortcut.isEmpty()) act->setShortcut(QKeySequence(def.shortcut));
        act->setData(static_cast<int>(def.tool));
        const Tool tool = def.tool;
        connect(act, &QAction::triggered, this, [this, tool] { scene_->set_tool(tool); });
        tools_group_->addAction(act);
    }
    // operacje na zaznaczonych polygonach i poliliniach
    QAction* objects_separator = tools_menu->addSeparator();
    QAction* subtract = tools_menu->addAction(tr("Odejmij polygony"), this, [this] { subtract_polygons(false); });
    QAction* subtract_delete =
        tools_menu->addAction(tr("Odejmij polygony i usuń drugi"), this, [this] { subtract_polygons(true); });
    QAction* viaducts = tools_menu->addAction(tr("Dodaj bojki wiadukt"), this, &MainWindow::add_viaduct_pois);
    QAction* dead_ends = tools_menu->addAction(tr("Dodaj bojki ślepy"), this, &MainWindow::add_dead_end_pois);
    // skroty dwuklawiszowe jak w emacsie, pod lewa reka w rzedzie asdf: d w, d s
    viaducts->setShortcut(QKeySequence(QStringLiteral("D, W")));
    dead_ends->setShortcut(QKeySequence(QStringLiteral("D, S")));
    // menu pokazuje tylko operacje pasujace do zaznaczenia
    connect(tools_menu, &QMenu::aboutToShow, this, [=] {
        const bool polygons = scene_->has_selected(ObjectKind::Polygon);
        const bool polylines = scene_->has_selected(ObjectKind::Polyline);
        subtract->setVisible(polygons);
        subtract_delete->setVisible(polygons);
        viaducts->setVisible(polylines);
        dead_ends->setVisible(polylines);
        objects_separator->setVisible(polygons || polylines);
    });
    // ukryta akcja nie reaguje na skrot - po zamknieciu menu wszystkie znow widoczne
    connect(tools_menu, &QMenu::aboutToHide, this, [=] {
        for (QAction* act : {subtract, subtract_delete, viaducts, dead_ends, objects_separator})
            act->setVisible(true);
    });
    tools_menu->addSeparator();
    tools_menu->addAction(tr("Dodaj/znajdź &ulice z pliku…"), this, &MainWindow::open_street_list);
    mcp_action_ = tools_menu->addAction(tr("Serwer &MCP dla agenta AI"));
    mcp_action_->setCheckable(true);
    mcp_action_->setToolTip(tr("Agent AI (np. Claude Code) może czytać i zmieniać otwartą mapę; "
                               "każda jego zmiana to jedna komenda undo"));
    connect(mcp_action_, &QAction::toggled, this, [this](bool on) {
        if (on)
            start_mcp_server();
        else
            stop_mcp_server();
    });
    // narzedzie zmienione przez scene (np. zaznaczanie po utworzeniu obiektu) - zaznaczenie akcji
    connect(scene_, &MapScene::tool_changed, this, [this] {
        for (QAction* act : tools_group_->actions())
            if (act->data().toInt() == static_cast<int>(scene_->tool()) && !act->isChecked()) act->setChecked(true);
    });
}

void MainWindow::create_toolbar() {
    toolbar_ = addToolBar(tr("Pasek narzędzi"));
    toolbar_->setObjectName(QStringLiteral("main_toolbar"));
    toolbar_->setIconSize(QSize(24, 24));
    // akcja na pasku z nazwa ikony (icons/toolbar_icons/line/<nazwa>.svg); ikony nadaje apply_theme()
    auto add = [this](QAction* act, const char* icon_name) {
        if (!toolbar_->actions().contains(act)) toolbar_->addAction(act);
        toolbar_icons_.append({act, QString::fromLatin1(icon_name)});
    };
    add(toolbar_->addAction(tr("Zapisz"), this, &MainWindow::save_map), "save");
    add(toolbar_->addAction(tr("Otwórz"), this, &MainWindow::open_file_dialog), "open");
    toolbar_->addSeparator();
    add(undo_stack_->createUndoAction(toolbar_, tr("Undo")), "undo");
    add(undo_stack_->createRedoAction(toolbar_, tr("Redo")), "redo");
    toolbar_->addSeparator();
    add(toolbar_->addAction(tr("Wytnij"), this, &MainWindow::cut_action), "cut");
    add(toolbar_->addAction(tr("Kopiuj"), this, &MainWindow::copy_action), "copy");
    add(toolbar_->addAction(tr("Wklej"), this, &MainWindow::paste_action), "paste");
    toolbar_->addSeparator();
    if (QAction* select = tools_group_->actions().value(0)) add(select, "select");
    const std::pair<Tool, const char*> tool_icons[] = {{Tool::EditNodes, "nodes"},
                                                       {Tool::CreatePoint, "create_poi"},
                                                       {Tool::CreatePolyline, "create_polyline"},
                                                       {Tool::CreatePolygon, "create_polygon"}};
    for (const auto& [tool, name] : tool_icons) {
        for (QAction* act : tools_group_->actions())
            if (act->data().toInt() == static_cast<int>(tool)) add(act, name);
    }
    toolbar_->addSeparator();
    add(split_action_, "split_polyline");
    add(merge_action_, "merge_polyline");
    connect(Theme::instance(), &Theme::changed, this, &MainWindow::apply_theme);
    apply_theme();
}

void MainWindow::apply_theme() {
    Theme* theme = Theme::instance();
    if (toolbar_) toolbar_->setStyleSheet(theme->toolbar_style_sheet());
    const QDir dir(QDir(icons_dir_).filePath(QStringLiteral("toolbar_icons/line")));
    for (const auto& [act, name] : std::as_const(toolbar_icons_))
        if (act) act->setIcon(theme->themed_icon(dir.filePath(name + QStringLiteral(".svg"))));
    for (QAction* act : std::as_const(theme_actions_))
        act->setChecked(static_cast<ThemeMode>(act->data().toInt()) == theme->mode());
}

void MainWindow::set_theme_mode(ThemeMode mode, bool remember) {
    if (remember) settings_->setValue("theme", theme_mode_name(mode));
    Theme::instance()->set_mode(mode);
}

void MainWindow::create_shortcuts() {
    auto* zoom_out = new QShortcut(QKeySequence(QStringLiteral("-")), this);
    connect(zoom_out, &QShortcut::activated, view_, &MapView::zoom_out);
    // przyblizanie: '=' (bez Shift na klawiaturze US) i '+' (takze '+' z klawiatury numerycznej)
    for (const char* key : {"=", "+"}) {
        auto* zoom_in = new QShortcut(QKeySequence(QString::fromLatin1(key)), this);
        connect(zoom_in, &QShortcut::activated, view_, &MapView::zoom_in);
    }
    auto* escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    connect(escape, &QShortcut::activated, this, &MainWindow::escape_pressed);
}

void MainWindow::update_window_title() {
    QString name = map_file_name_.isEmpty() ? QString() : QFileInfo(map_file_name_).fileName() + " - ";
    setWindowTitle(name + "pwMapEdit" + (undo_stack_->isClean() ? "" : " *"));
}

void MainWindow::show_message(const QString& text) {
    message_label_->setText(text);
}

bool MainWindow::start_mcp_server(std::optional<quint16> port) {
    if (!mcp_server_) {
        mcp_dispatcher_ = new McpDispatcher(scene_, view_, this);
        mcp_dispatcher_->set_file_name_provider([this] { return map_file_name_; });
        mcp_dispatcher_->set_bookmarks(bookmarks_);
        connect(mcp_dispatcher_, &McpDispatcher::activity, this, &MainWindow::show_message);
        mcp_server_ = new McpServer(mcp_dispatcher_, this);
    }
    const quint16 listen_port =
        port.value_or(static_cast<quint16>(settings_->value("mcp_port", McpServer::DEFAULT_PORT).toUInt()));
    const bool ok = mcp_server_->start(listen_port);
    update_mcp_status();
    if (!ok) {
        const QString text =
            tr("Nie udało się uruchomić serwera MCP na porcie %1: %2").arg(listen_port).arg(mcp_server_->error_string());
        if (quiet_)
            show_message(text);
        else
            QMessageBox::warning(this, tr("Serwer MCP"), text);
    }
    return ok;
}

void MainWindow::stop_mcp_server() {
    if (mcp_server_) mcp_server_->stop();
    update_mcp_status();
}

void MainWindow::update_mcp_status() {
    const bool on = mcp_server_ && mcp_server_->running();
    {
        const QSignalBlocker blocker(mcp_action_);
        mcp_action_->setChecked(on);
    }
    mcp_label_->setVisible(on);
    if (!on) return;
    mcp_label_->setText(tr("MCP: %1").arg(mcp_server_->url()));
    mcp_label_->setToolTip(tr("Serwer MCP dla agenta AI. Podłączenie w Claude Code:\n"
                              "claude mcp add --transport http pwmapedit %1")
                               .arg(mcp_server_->url()));
}

void MainWindow::set_progress(int value, int maximum) {
    progress_bar_->setMaximum(maximum);
    progress_bar_->setValue(value);
}

void MainWindow::open_file_dialog() {
    // okno zaczyna w katalogu ostatnio otwieranego pliku
    const QStringList recent = recent_files();
    const QString start_dir = recent.isEmpty() ? QString() : QFileInfo(recent.front()).absolutePath();
    QString file_name = QFileDialog::getOpenFileName(this, tr("File to open"), start_dir,
                                                     tr("Pliki mp (*.mp *.MP);;Wszystkie pliki (*)"));
    if (!file_name.isEmpty()) open_file(file_name);
}

void MainWindow::open_file(const QString& file_name) {
    if (load_watcher_) return;  // wczytywanie juz trwa
    if (!confirm_discard_changes(tr("Otwieranie pliku"))) return;
    add_recent_file(file_name);
    info_text_->setText(tr("Wczytuję %1…").arg(QDir::toNativeSeparators(file_name)));
    progress_bar_->setRange(0, 0);
    QApplication::setOverrideCursor(Qt::WaitCursor);
    load_watcher_ = new QFutureWatcher<std::shared_ptr<LoadResult>>(this);
    connect(load_watcher_, &QFutureWatcherBase::finished, this, &MainWindow::file_loaded);
    load_watcher_->setFuture(QtConcurrent::run(load_map_file, file_name));
}

void MainWindow::file_loaded() {
    std::shared_ptr<LoadResult> result = load_watcher_->result();
    load_watcher_->deleteLater();
    load_watcher_ = nullptr;
    QApplication::restoreOverrideCursor();
    progress_bar_->setRange(0, 1);
    progress_bar_->reset();
    if (!result || !result->map) {
        QMessageBox::warning(this, tr("Otwieranie pliku"), result ? result->error : tr("Nieznany błąd"));
        info_text_->clear();
        emit map_loaded(false);
        return;
    }

    QElapsedTimer timer;
    timer.start();
    view_->creation_cancel();  // podglad rysowanego obiektu jest elementem sceny
    web_layers_->clear();      // kafelki tez (i ich polozenie zalezy od projekcji nowej mapy)
    parcel_layer_->clear();
    gps_layers_->clear_items();  // slady zostaja wczytane, ich elementy powstana w ukladzie nowej mapy
    scene_->clear_map();
    undo_stack_->clear();
    map_ = std::move(result->map);
    bookmarks_->clear();  // bookmarki dotycza tylko biezacej mapy
    map_file_name_ = result->file_name;
    Projection& projection = map_->projection();
    projection.set_map_bounding_box(map_->map_bounding_box());
    projection.calculate_data_offset();
    view_->set_projection(&projection);

    view_->setScene(nullptr);  // bez podlaczonego widoku dodawanie elementow jest szybsze
    // prostokat sceny musi byc ustawiony przed dodaniem elementow - wedlug niego budowany jest indeks BSP
    scene_->set_canvas_rectangle(map_->map_bounding_box(), projection);
    scene_->set_map(map_.get(), styles_.get());
    view_->setScene(scene_);
    view_->centerOn(scene_->sceneRect().center());
    ruler_->scale_to();
    update_auto_map_level();
    update_window_title();

    QString msg = tr("Wczytano %1 obiektów w %2 s, rysowanie %3 s")
                      .arg(map_->records_number())
                      .arg(result->seconds, 0, 'f', 2)
                      .arg(timer.elapsed() / 1000.0, 0, 'f', 2);
    if (!map_->warnings().empty()) msg += tr(", ostrzeżeń: %1").arg(map_->warnings().size());
    show_message(msg);
    view_->update_status(false);
    properties_->refresh();
    web_layers_->update_now();
    parcel_layer_->update_now();
    gps_layers_->rebuild_items();
    emit map_loaded(true);
}

bool MainWindow::write_map(const QString& file_name) {
    if (!map_ || !map_->contains_data()) return false;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    info_text_->setText(tr("Zapisuję %1…").arg(QDir::toNativeSeparators(file_name)));
    // Postep na pasku jak MapFileSaver.progress w Pythonie. Zapis idzie w watku okna (mapa nie moze sie zmienic
    // w trakcie), a co ok. 100 ms przetwarzane sa zdarzenia bez wejscia uzytkownika, zeby pasek sie odswiezal.
    QElapsedTimer progress_timer;
    progress_timer.start();
    std::string content = map_->to_mp_string([&](size_t done, size_t total) {
        if (done != 0 && done != total && progress_timer.elapsed() < 100) return;
        set_progress(static_cast<int>(done), static_cast<int>(total));
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        progress_timer.restart();
    });
    QSaveFile file(file_name);
    bool ok = file.open(QIODevice::WriteOnly) &&
              file.write(content.data(), static_cast<qint64>(content.size())) == static_cast<qint64>(content.size()) &&
              file.commit();
    QApplication::restoreOverrideCursor();
    info_text_->clear();
    if (!ok) {
        QMessageBox::warning(this, tr("Zapis mapy"), tr("Nie udało się zapisać pliku: %1").arg(file.errorString()));
        return false;
    }
    undo_stack_->setClean();
    show_message(tr("Zapisano %1").arg(QDir::toNativeSeparators(file_name)));
    return true;
}

void MainWindow::save_map() {
    // jak w Pythonie: zapis tylko, gdy mapa byla zmieniona
    if (undo_stack_->isClean() || map_file_name_.isEmpty()) return;
    write_map(map_file_name_);
}

void MainWindow::save_map_as() {
    if (!map_ || !map_->contains_data()) return;
    QString file_name = QFileDialog::getSaveFileName(this, tr("Zapisz mapę jako"), map_file_name_,
                                                     tr("Pliki mp (*.mp *.MP)"));
    if (file_name.isEmpty()) return;
    if (write_map(file_name)) {
        map_file_name_ = file_name;
        add_recent_file(file_name);
        update_window_title();
    }
}

// ---------------------------------------------------------------- ostatnio otwierane pliki
QStringList MainWindow::recent_files() const {
    QStringList files;
    for (const QString& f : settings_->value("recent_files").toStringList())
        if (!f.isEmpty()) files << f;
    return files;
}

void MainWindow::set_recent_files(const QStringList& files) {
    settings_->setValue("recent_files", files.mid(0, MAX_RECENT_FILES));
    settings_->sync();
}

void MainWindow::add_recent_file(const QString& file_name) {
    // pelna sciezka z separatorami systemu, jak os.path.abspath w Pythonie
    const QString path = QDir::toNativeSeparators(QFileInfo(file_name).absoluteFilePath());
    QStringList files = recent_files();
    files.removeAll(path);
    files.prepend(path);
    set_recent_files(files);
}

void MainWindow::fill_recent_files_menu() {
    recent_files_menu_->clear();
    const QStringList files = recent_files();
    if (files.isEmpty()) {
        recent_files_menu_->addAction(tr("(brak)"))->setEnabled(false);
        return;
    }
    for (int i = 0; i < files.size(); ++i) {
        const QString file = files[i];
        recent_files_menu_->addAction(QString("&%1 %2").arg((i + 1) % 10).arg(file), this,
                                      [this, file] { open_recent_file(file); });
    }
    recent_files_menu_->addSeparator();
    recent_files_menu_->addAction(tr("Wyczyść listę"), this, [this] { set_recent_files({}); });
}

void MainWindow::open_recent_file(const QString& file_name) {
    if (!QFileInfo(file_name).isFile()) {
        QMessageBox::warning(this, tr("Brak pliku"), tr("Plik nie istnieje:\n%1").arg(file_name));
        QStringList files = recent_files();
        files.removeAll(file_name);
        set_recent_files(files);
        return;
    }
    open_file(file_name);
}

// ---------------------------------------------------------------- niezapisane zmiany
bool MainWindow::confirm_discard_changes(const QString& title) {
    if (undo_stack_->isClean()) return true;
    QMessageBox box(this);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(title);
    box.setText(tr("Mapa zawiera niezapisane zmiany."));
    box.setInformativeText(tr("Czy zapisać zmiany?"));
    box.setStandardButtons(QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    box.button(QMessageBox::Save)->setText(tr("Zapisz"));
    box.button(QMessageBox::Discard)->setText(tr("Nie zapisuj"));
    box.button(QMessageBox::Cancel)->setText(tr("Anuluj"));
    box.setDefaultButton(QMessageBox::Save);
    box.setEscapeButton(QMessageBox::Cancel);
    const int answer = box.exec();
    if (answer == QMessageBox::Cancel) return false;
    if (answer == QMessageBox::Save) {
        // zapis sie nie udal (albo anulowano "zapisz jako") - zostajemy, zeby nie stracic zmian
        if (map_file_name_.isEmpty()) {
            save_map_as();
            return undo_stack_->isClean();
        }
        return write_map(map_file_name_);
    }
    return true;  // Nie zapisuj
}

bool MainWindow::focus_in_extras() const {
    QWidget* focus = QApplication::focusWidget();
    return focus && (focus == properties_->extras() || properties_->extras()->isAncestorOf(focus));
}

void MainWindow::delete_action() {
    // Delete w tabeli Extras czysci zaznaczone komorki; w innych polach panelu nic nie robi (nie usuwa obiektu)
    if (focus_in_extras()) {
        properties_->clear_selected_extras();
        return;
    }
    if (focus_in_properties()) return;
    scene_->delete_selected();
}

bool MainWindow::focus_in_properties() const {
    // skroty Ctrl+C/X/V w polach panelu wlasciwosci dotycza tych pol, nie obiektow mapy
    QWidget* focus = QApplication::focusWidget();
    return focus && properties_->isAncestorOf(focus);
}

void MainWindow::copy_action() {
    if (focus_in_extras()) {
        if (QMimeData* mime = properties_->copy_extras()) QApplication::clipboard()->setMimeData(mime);
        return;
    }
    if (focus_in_properties()) return;
    // zaznaczone obiekty; bez zaznaczenia - wspolrzedne kursora (jak copy w mapCanvas.py)
    const QPointF reference = view_->last_click_scene_pos().value_or(view_->current_scene_mouse_coords());
    QMimeData* mime = scene_->copy_selected(reference);
    QApplication::clipboard()->setMimeData(mime ? mime : view_->copy());
}

void MainWindow::cut_action() {
    if (focus_in_extras()) {
        if (QMimeData* mime = properties_->copy_extras()) {
            QApplication::clipboard()->setMimeData(mime);
            properties_->clear_selected_extras();
        }
        return;
    }
    if (focus_in_properties() || scene_->tool() != Tool::SelectObjects) return;
    const QPointF reference = view_->last_click_scene_pos().value_or(view_->current_scene_mouse_coords());
    QMimeData* mime = scene_->copy_selected(reference);
    if (!mime) return;
    QApplication::clipboard()->setMimeData(mime);
    scene_->delete_selected();
}

void MainWindow::paste_action() {
    if (focus_in_extras()) {
        properties_->paste_extras(QApplication::clipboard()->mimeData());
        return;
    }
    if (focus_in_properties()) return;
    const int pasted = scene_->paste(QApplication::clipboard()->mimeData(), view_->mouse_scene_pos());
    if (pasted) show_message(tr("Wklejono obiektów: %1").arg(pasted));
}

void MainWindow::go_to_position() {
    bool ok = false;
    QString text = QInputDialog::getText(this, tr("Idź do współrzędnych"),
                                         tr("Format współrzędnych: 55.123456, 38.123456 (<lat, lon>)"),
                                         QLineEdit::Normal, QString(), &ok);
    if (!ok) return;
    QStringList parts = text.split(',');
    if (parts.size() != 2) return;
    bool ok_lat = false, ok_lon = false;
    double lat = parts[0].trimmed().toDouble(&ok_lat);
    double lon = parts[1].trimmed().toDouble(&ok_lon);
    if (!ok_lat || !ok_lon || lat < -90 || lat > 90 || lon < -180 || lon > 180) return;
    const Projection& projection = map_ ? map_->projection() : *default_projection_;
    PointF p = projection.geo_to_canvas(lat, lon);
    view_->centerOn(p.x, p.y);
}

std::optional<GeoPoint> MainWindow::view_center() const {
    const QPointF c = view_->mapToScene(view_->viewport()->rect().center());
    const Projection& projection = map_ ? map_->projection() : *default_projection_;
    try {
        return projection.canvas_to_geo(c.x(), c.y());
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

void MainWindow::go_to_bookmark(const Bookmark& bookmark) {
    const Projection& projection = map_ ? map_->projection() : *default_projection_;
    const PointF p = projection.geo_to_canvas(bookmark.latitude, bookmark.longitude);
    view_->centerOn(p.x, p.y);  // skala bez zmian
    show_message(tr("Bookmark: %1").arg(bookmark.name));
}

void MainWindow::add_bookmark() {
    const std::optional<GeoPoint> center = view_center();
    if (!center) {
        show_message(tr("Nie można dodać bookmarka: projekcja mapy nie przelicza współrzędnych ekranu na geograficzne"));
        return;
    }
    const QString position = QString("%1, %2").arg(center->latitude, 0, 'f', 6).arg(center->longitude, 0, 'f', 6);
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Dodaj bookmark"), tr("Nazwa bookmarka (środek widoku: %1):").arg(position),
                                               QLineEdit::Normal, position, &ok)
                             .trimmed();
    if (!ok || name.isEmpty()) return;
    bookmarks_->add({name, center->latitude, center->longitude});
    show_message(tr("Dodano bookmark: %1").arg(name));
}

void MainWindow::remove_bookmarks() {
    if (bookmarks_->items().isEmpty()) return;
    RemoveBookmarksDialog dialog(bookmarks_->items(), this);
    if (dialog.exec() != QDialog::Accepted) return;
    const int removed = bookmarks_->remove(dialog.selected_indices());
    if (removed) show_message(tr("Usunięto bookmarków: %1").arg(removed));
}

void MainWindow::fill_bookmarks_menu() {
    bookmarks_menu_->clear();
    bookmarks_menu_->addAction(tr("&Dodaj bookmark..."), this, &MainWindow::add_bookmark);
    QAction* remove = bookmarks_menu_->addAction(tr("&Usuń bookmarki..."), this, &MainWindow::remove_bookmarks);
    remove->setEnabled(!bookmarks_->items().isEmpty());
    if (bookmarks_->items().isEmpty()) return;
    bookmarks_menu_->addSeparator();
    for (const Bookmark& b : bookmarks_->items()) {
        QString text = b.name;
        text.replace('&', "&&");
        QAction* act = bookmarks_menu_->addAction(text, this, [this, b] { go_to_bookmark(b); });
        act->setToolTip(QString("%1, %2").arg(b.latitude, 0, 'f', 6).arg(b.longitude, 0, 'f', 6));
    }
}

StreetListDialog* MainWindow::open_street_list() {
    // jedno okno na cala sesje - lista zostaje po zamknieciu (Anuluj) do ponownego otwarcia
    if (!street_list_) {
        street_list_ = new StreetListDialog(scene_, bookmarks_, [this](const Bookmark& b) { go_to_bookmark(b); }, this);
        connect(street_list_, &StreetListDialog::message, this, &MainWindow::show_message);
    }
    street_list_->show();
    street_list_->raise();
    street_list_->activateWindow();
    return street_list_;
}

void MainWindow::select_map_level(int level) {
    if (level < 0 || level >= map_level_actions_.size()) return;
    map_level_actions_[level]->setChecked(true);
    QApplication::setOverrideCursor(Qt::WaitCursor);
    scene_->set_map_level(level);
    QApplication::restoreOverrideCursor();
    view_->update_status(false);  // "map level" na pasku stanu
}

bool MainWindow::auto_map_level() const { return auto_level_action_ && auto_level_action_->isChecked(); }

void MainWindow::update_auto_map_level() {
    if (!auto_map_level()) return;
    const int level = std::clamp(map_level_for_scale(ruler_->map_scale()), 0, MAP_LEVELS - 1);
    // w menu widac, ktory poziom wybral tryb automatyczny
    auto_level_action_->setText(tr("&Automatycznie (Level %1)").arg(level));
    if (!map_ || level == scene_->map_level()) return;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    scene_->set_map_level(level);
    QApplication::restoreOverrideCursor();
    view_->update_status(false);
}

void MainWindow::select_tool(Tool tool) {
    for (QAction* act : tools_group_->actions())
        if (act->data().toInt() == static_cast<int>(tool)) act->trigger();
}

void MainWindow::escape_pressed() {
    // przy rysowaniu Esc porzuca rysowany obiekt, w pozostalych narzedziach czysci zaznaczenie
    if (!view_->creation_nodes().empty()) {
        view_->creation_cancel();
    } else {
        scene_->clearSelection();
        scene_->set_search_highlight(QPainterPath(), false);  // wynik Edit -> Szukaj
    }
}

void MainWindow::set_single_key_shortcuts_enabled(bool enabled) {
    // Nad uchwytem wezla klawisz 's' dzieli linie, wiec skroty narzedzi (s, m) i poziomow (0-4) sa wylaczane
    // na czas najechania - jak enable/disable_*_shortcuts w Pythonie.
    for (QAction* act : tools_group_->actions()) act->setEnabled(enabled);
    for (QAction* act : std::as_const(map_level_actions_)) act->setEnabled(enabled);
}

void MainWindow::convert_selected(ObjectKind from) {
    bool changed = false;
    const QString result = scene_->convert_selected(from, &changed);
    if (changed || quiet_)
        show_message(result);
    else if (!result.isEmpty())
        QMessageBox::information(this, tr("Zamiana obiektów"), result);
}

void MainWindow::change_selected_type() {
    const QString title = tr("Zamień type dla zaznaczenia");
    const std::vector<MapObjectItem*> selected = scene_->selected_object_items();
    if (selected.empty()) {
        show_message(tr("Zaznacz obiekty, którym ma zostać zmieniony Type."));
        return;
    }
    const MapObject& first = selected.front()->object();
    const ObjectKind kind = first.kind();
    bool same_type = true;
    std::set<size_t> objects;
    for (MapObjectItem* item : selected) {
        const MapObject& obj = item->object();
        if (obj.kind() != kind) {
            const QString text = tr("Zaznaczone obiekty muszą być jednego rodzaju: same POI, same polilinie albo "
                                    "same polygony. Nic nie zostało zmienione.");
            if (quiet_)
                show_message(text);
            else
                QMessageBox::warning(this, title, text);
            return;
        }
        if (obj.type != first.type) same_type = false;
        objects.insert(item->object_index());
    }
    ChangeTypeDialog dialog(kind, same_type ? first.type : std::nullopt, static_cast<int>(objects.size()),
                            scene_->styles(), this);
    if (dialog.exec() != QDialog::Accepted || !dialog.chosen_type()) return;
    const long long type = *dialog.chosen_type();
    const int changed = scene_->change_selected_type(type);
    if (changed > 0)
        show_message(tr("Zmieniono Type na 0x%1: %2 obiekt(ów).").arg(type, 0, 16).arg(changed));
    else
        show_message(tr("Type bez zmian – zaznaczone obiekty już mają typ 0x%1.").arg(type, 0, 16));
}

void MainWindow::edit_selected_label() {
    const std::vector<ObjectKind> kinds = {ObjectKind::Poi, ObjectKind::Polyline, ObjectKind::Polygon};
    const int count = scene_->count_selected(kinds);
    if (count == 0) {
        show_message(tr("Zaznacz POI, polilinie albo polygony, którym ma zostać ustawiony Label."));
        return;
    }
    // wspolny Label zaznaczonych obiektow; rozne - puste pole z napisem "(różne)"
    std::optional<std::optional<std::string>> common;
    bool mixed = false;
    for (MapObjectItem* item : scene_->selected_object_items()) {
        const MapObject& obj = item->object();
        if (std::find(kinds.begin(), kinds.end(), obj.kind()) == kinds.end()) continue;
        if (!common)
            common = obj.label1;
        else if (*common != obj.label1)
            mixed = true;
    }
    const QString text = !mixed && common && *common
                             ? QString::fromStdString(encoding::cp1250_to_utf8(**common))
                             : QString();
    LabelDialog dialog(text, mixed, count, LabelDialog::load_history(*settings_), this);
    // okienko przy kursorze, zeby nie odrywac wzroku od mapy
    dialog.adjustSize();
    QPoint pos = QCursor::pos() + QPoint(12, 12);
    if (const QScreen* screen = QGuiApplication::screenAt(QCursor::pos())) {
        const QRect area = screen->availableGeometry();
        pos.setX(std::min(pos.x(), area.right() - dialog.width()));
        pos.setY(std::min(pos.y(), area.bottom() - dialog.height()));
    }
    dialog.move(pos);
    if (dialog.exec() != QDialog::Accepted) return;
    const QString value = dialog.label();
    LabelDialog::remember(*settings_, value);
    const std::optional<std::string> label =
        value.isEmpty() ? std::nullopt : std::optional<std::string>(encoding::utf8_to_cp1250(value.toStdString()));
    const int changed = scene_->set_selected_label(label);
    if (changed == 0)
        show_message(tr("Label bez zmian."));
    else if (value.isEmpty())
        show_message(tr("Usunięto Label: %1 obiekt(ów).").arg(changed));
    else
        show_message(tr("Label „%1”: %2 obiekt(ów).").arg(value).arg(changed));
}

void MainWindow::set_selected_endlevel(int level) {
    if (scene_->count_selected({ObjectKind::Poi, ObjectKind::Polyline, ObjectKind::Polygon}) == 0) {
        show_message(tr("Zaznacz obiekty, którym ma zostać ustawiony EndLevel."));
        return;
    }
    int raised = 0;
    const int changed = scene_->set_selected_endlevel(level, &raised);
    QString text = changed > 0 ? tr("EndLevel = %1: %2 obiekt(ów).").arg(level).arg(changed)
                               : tr("EndLevel bez zmian.");
    if (raised > 0)
        text += tr(" %1 obiekt(ów) ma dane na wyższym poziomie – dostały EndLevel równy temu poziomowi.").arg(raised);
    show_message(text);
}

void MainWindow::toggle_selected_direction() {
    if (scene_->count_selected({ObjectKind::Polyline}) == 0) {
        show_message(tr("Zaznacz polilinie, którym ma zostać zmieniony kierunek (DirIndicator)."));
        return;
    }
    bool on = false;
    const int changed = scene_->toggle_selected_dirindicator(&on);
    show_message(on ? tr("Włączono kierunek (DirIndicator): %1 polilinii.").arg(changed)
                    : tr("Wyłączono kierunek (DirIndicator): %1 polilinii.").arg(changed));
}

void MainWindow::reverse_selected_polylines() {
    const int count = scene_->count_selected({ObjectKind::Polyline});
    if (count == 0) {
        show_message(tr("Zaznacz polilinie do odwrócenia."));
        return;
    }
    scene_->reverse_selected_polylines();
    show_message(tr("Odwrócono %1 polilinii.").arg(count));
}

void MainWindow::subtract_polygons(bool delete_second) {
    bool changed = false;
    const QString result = scene_->subtract_selected_polygons(delete_second, &changed);
    if (changed || quiet_)
        show_message(result);
    else
        QMessageBox::information(this, tr("Odejmowanie polygonów"), result);
}

void MainWindow::add_viaduct_pois() {
    bool changed = false;
    const QString result = scene_->add_viaduct_pois(&changed);
    if (changed || quiet_)
        show_message(result);
    else
        QMessageBox::information(this, tr("Bojki wiadukt"), result);
}

void MainWindow::add_dead_end_pois() {
    bool changed = false;
    const QString result = scene_->add_dead_end_pois(&changed);
    if (changed || quiet_)
        show_message(result);
    else
        QMessageBox::information(this, tr("Bojki ślepy"), result);
}

void MainWindow::merge_polylines() {
    const QString title = tr("Łączenie obiektów");
    std::vector<MapObjectItem*> selected = scene_->selected_object_items_in_order();
    if (selected.size() < 2) {
        QMessageBox::information(this, title,
                                 tr("Zaznacz co najmniej dwa obiekty do połączenia (Ctrl + klik).\n"
                                    "Właściwości nowego obiektu zostaną wzięte z pierwszego zaznaczonego."));
        return;
    }
    auto kind_is = [&](ObjectKind kind) {
        return std::all_of(selected.begin(), selected.end(),
                           [kind](MapObjectItem* item) { return item->object().kind() == kind; });
    };
    if (kind_is(ObjectKind::Polygon)) {
        QMessageBox::information(this, title, tr("Łączenie polygonów nie jest jeszcze obsługiwane."));
        return;
    }
    if (!kind_is(ObjectKind::Polyline)) {
        QMessageBox::information(this, title,
                                 tr("Można łączyć tylko obiekty jednego rodzaju: same polylinie albo same polygony."));
        return;
    }
    std::vector<const DataX*> data;
    std::vector<size_t> indexes;
    for (MapObjectItem* item : selected) {
        if (!item->object().data) return;
        data.push_back(&*item->object().data);
        indexes.push_back(item->object_index());
    }
    MergeResult merged;
    try {
        merged = DataX::merge_polylines(data);
    } catch (const MergeError& e) {
        QMessageBox::warning(this, tr("Łączenie polylinii"), QString::fromUtf8(e.what()));
        return;
    }
    auto one_way = [](const MapObject& obj) {
        return obj.dirindicator || (obj.routeparam && (*obj.routeparam)[2] == 1);
    };
    if (merged.reversed_any && std::any_of(selected.begin(), selected.end(),
                                           [&](MapObjectItem* item) { return one_way(item->object()); })) {
        auto answer = QMessageBox::question(
            this, tr("Łączenie polylinii"),
            tr("Linie mają przeciwne kierunki, a co najmniej jedna z nich jest jednokierunkowa albo ma "
               "DirIndicator. Po połączeniu wszystkie odcinki będą miały kierunek pierwszej zaznaczonej linii."
               "\n\nPołączyć mimo to?"));
        if (answer != QMessageBox::Yes) return;
    }
    scene_->merge_objects(indexes, std::move(merged.data), tr("Połącz polylinie (%1)").arg(indexes.size()));
    if (!merged.skipped_levels.empty()) {
        QStringList levels;
        for (int level : merged.skipped_levels) levels << QString("Data%1").arg(level);
        QMessageBox::information(this, tr("Łączenie polylinii"),
                                 tr("Pominięto poziomy %1 - nie mają ich wszystkie linie albo linie nie tworzą "
                                    "na nich ciągłego łańcucha.")
                                     .arg(levels.join(", ")));
    }
}

// ---------------------------------------------------------------- slady GPS
void MainWindow::load_gps_dialog() {
    if (!map_) {
        QMessageBox::information(this, tr("Ślady GPS"), tr("Najpierw otwórz mapę - ślady są rysowane w jej układzie."));
        return;
    }
    const QStringList recent = recent_files();
    const QString start_dir = settings_->value("gps_dir", recent.isEmpty() ? QString() : QFileInfo(recent.front()).absolutePath())
                                  .toString();
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Wczytaj ślady GPS"), start_dir,
                                                            tr("Ślady GPS (*.gpx *.GPX *.gdb *.GDB);;GPX (*.gpx *.GPX);;Garmin GDB (*.gdb *.GDB);;Wszystkie pliki (*)"));
    if (files.isEmpty()) return;
    settings_->setValue("gps_dir", QFileInfo(files.front()).absolutePath());
    load_gps_files(files);
}

int MainWindow::load_gps_files(const QStringList& files) {
    QStringList problems;
    int loaded = 0;
    const int first_new = gps_layers_->file_count();
    for (const QString& file : files) {
        QString warning;
        const QString error = gps_layers_->load_file(file, &warning);
        if (!error.isEmpty())
            problems << QString("%1: %2").arg(QFileInfo(file).fileName(), error);
        else {
            ++loaded;
            if (!warning.isEmpty()) problems << QString("%1: %2").arg(QFileInfo(file).fileName(), warning);
        }
    }
    if (loaded) {
        gps_dock_->show();
        gps_dock_->raise();
        // pokaz wczytany slad, jesli nie ma go w widoku (slady moga lezec daleko od ogladanego miejsca)
        if (auto first = gps_layers_->first_point(first_new);
            first && !view_->mapToScene(view_->viewport()->rect()).boundingRect().contains(*first))
            view_->centerOn(*first);
        show_message(tr("Wczytano ślady GPS: %1").arg(loaded));
    }
    if (!problems.isEmpty()) {
        if (quiet_)
            show_message(problems.join("; "));
        else
            QMessageBox::warning(this, tr("Ślady GPS"), problems.join('\n'));
    }
    return loaded;
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* event) {
    QStringList gps_files;
    QString map_file;
    for (const QUrl& url : event->mimeData()->urls()) {
        const QString path = url.toLocalFile();
        const QString suffix = QFileInfo(path).suffix().toLower();
        if (suffix == QLatin1String("gpx") || suffix == QLatin1String("gdb"))
            gps_files << path;
        else if (suffix == QLatin1String("mp"))
            map_file = path;
    }
    event->acceptProposedAction();
    if (!map_file.isEmpty()) open_file(map_file);
    if (!gps_files.isEmpty()) {
        if (!map_ && map_file.isEmpty())
            QMessageBox::information(this, tr("Ślady GPS"), tr("Najpierw otwórz mapę - ślady są rysowane w jej układzie."));
        else if (map_file.isEmpty())
            load_gps_files(gps_files);
        else
            QMessageBox::information(this, tr("Ślady GPS"),
                                     tr("Mapa jest wczytywana - przeciągnij ślady ponownie, gdy się wczyta."));
    }
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (!confirm_discard_changes(tr("Zamykanie aplikacji"))) {
        event->ignore();
        return;
    }
    event->accept();
}

}  // namespace pwm::gui
