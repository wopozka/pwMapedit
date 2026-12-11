// pwMapEdit - edytor map w formacie mp (port C++/Qt6 wersji Python).
//   pwmapedit [plik.mp] [slad.gpx|slad.gdb ...] [--screenshot plik.png] [--zoom N] [--level L] [--select N]
//             [--edit-nodes] [--weblayer osm|geoportal|google] [--gps plik.gpx]
// Pliki podane w poleceniu (sciezka wzgledna albo pelna; tak samo przy przeciagnieciu plikow na ikone programu
// i "Otworz za pomoca"): *.gpx i *.gdb sa wczytywane jako slady GPS po wczytaniu mapy, kazdy inny plik to mapa
// (otwierana jest pierwsza).
// --screenshot: po wczytaniu mapy zapisuje zrzut okna i konczy program (do testow bez klikania);
// --zoom N: N razy powieksz (N > 0) albo pomniejsz (N < 0) przed zrzutem; --level L: poziom mapy;
// --select N: zaznacz obiekt o indeksie N i wysrodkuj na nim widok; --edit-nodes: tryb edycji wezlow;
// --weblayer: wlacz warstwe WWW (zrzut po pobraniu kafelkow, najwyzej 15 s).
// --bench wyniki.txt [--index none|bsp|bsp-toggle] [--bsp-depth N] [--bench-level L] [--bench-zoom Z]:
// pomiar indeksu sceny po wczytaniu mapy (bench.hpp), wynik dopisywany do pliku, potem koniec programu.
// --index bsp i --bsp-depth dzialaja tez bez --bench (do sprawdzenia programu z indeksem BSP w reku).
// --trail-icons on|off: ikony szlakow wlaczone/wylaczone bez zmiany zapisanego ustawienia (pomiar, zrzut).
// --theme system|light|dark: motyw okna bez zmiany zapisanego ustawienia (zrzut ekranu).
// --mcp: uruchom serwer MCP dla agenta AI (Tools -> Serwer MCP); --mcp-port N: na porcie N (wlacza tez --mcp).
#include <QApplication>
#include <memory>
#include <optional>
#include <QMessageBox>
#include <QStyleFactory>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QTimer>

#include "bench.hpp"
#include "main_window.hpp"
#include "map_items.hpp"
#include "map_scene.hpp"
#include "web_layers.hpp"
#include "gps_dock.hpp"
#include "map_styles.hpp"
#include "map_view.hpp"
#include "theme.hpp"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName("pwMapEdit");
    app.setStyle(QStyleFactory::create("Fusion"));

    QString file_name, screenshot;
    int zoom = 0, level = 0, select = -1;
    bool edit_nodes = false;
    QString weblayer;
    QStringList gps_files;
    pwm::gui::IndexBenchOptions bench;
    bool index_given = false;
    QString trail_icons;
    QString theme;
    bool mcp = false;
    std::optional<quint16> mcp_port;
    const QStringList args = QApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        if (args[i] == "--screenshot" && i + 1 < args.size())
            screenshot = args[++i];
        else if (args[i] == "--bench" && i + 1 < args.size())
            bench.output = args[++i];
        else if (args[i] == "--index" && i + 1 < args.size()) {
            bench.index = args[++i].toLower();
            index_given = true;
        } else if (args[i] == "--bsp-depth" && i + 1 < args.size()) {
            bench.bsp_depth = args[++i].toInt();
            index_given = true;
        } else if (args[i] == "--bench-level" && i + 1 < args.size())
            bench.level = args[++i].toInt();
        else if (args[i] == "--bench-zoom" && i + 1 < args.size())
            bench.zoom = args[++i].toInt();
        else if (args[i] == "--trail-icons" && i + 1 < args.size())
            trail_icons = args[++i].toLower();
        else if (args[i] == "--mcp")
            mcp = true;
        else if (args[i] == "--mcp-port" && i + 1 < args.size()) {
            mcp = true;
            mcp_port = static_cast<quint16>(args[++i].toUInt());
        } else if (args[i] == "--theme" && i + 1 < args.size())
            theme = args[++i];
        else if (args[i] == "--zoom" && i + 1 < args.size())
            zoom = args[++i].toInt();
        else if (args[i] == "--level" && i + 1 < args.size())
            level = args[++i].toInt();
        else if (args[i] == "--select" && i + 1 < args.size())
            select = args[++i].toInt();
        else if (args[i] == "--edit-nodes")
            edit_nodes = true;
        else if (args[i] == "--weblayer" && i + 1 < args.size())
            weblayer = args[++i].toLower();
        else if (args[i] == "--gps" && i + 1 < args.size())
            gps_files << args[++i];
        else if (const QString suffix = QFileInfo(args[i]).suffix().toLower();
                 suffix == QLatin1String("gpx") || suffix == QLatin1String("gdb"))
            gps_files << args[i];
        else if (file_name.isEmpty())
            file_name = args[i];
    }

    QString icons_dir = pwm::gui::MapStyles::find_icons_dir();
    if (icons_dir.isEmpty() && screenshot.isEmpty()) {
        QMessageBox::warning(nullptr, "pwMapEdit",
                             "Nie znaleziono katalogu z ikonami (icons). Ustaw zmienną PWMAPEDIT_ICONS "
                             "albo umieść katalog icons obok programu.");
    }

    pwm::gui::MainWindow window(icons_dir);
    window.set_quiet(!screenshot.isEmpty() || !bench.output.isEmpty());  // nie czekaj na okno komunikatu
    if (index_given || !bench.output.isEmpty()) pwm::gui::apply_index_mode(window, bench);
    if (!trail_icons.isEmpty()) window.scene()->set_trail_icons(trail_icons != "off");
    if (!theme.isEmpty()) window.set_theme_mode(pwm::gui::theme_mode_from_name(theme), false);
    if (!bench.output.isEmpty()) {
        window.resize(1400, 900);  // ten sam rozmiar widoku we wszystkich pomiarach
        // pomiar od razu w slocie - powrot do petli zdarzen przerysowalby widok (i zbudowal indeks) poza pomiarem
        QObject::connect(&window, &pwm::gui::MainWindow::map_loaded, &window, [&](bool ok) {
            if (!ok) {
                QApplication::exit(1);
                return;
            }
            QApplication::exit(pwm::gui::run_index_bench(window, bench, file_name) ? 0 : 2);
        });
    }
    window.show();
    if (mcp) window.start_mcp_server(mcp_port);
    if (!screenshot.isEmpty()) {
        QObject::connect(&window, &pwm::gui::MainWindow::map_loaded, &window, [&](bool ok) {
            if (!ok) {
                QApplication::exit(1);
                return;
            }
            for (int i = 0; i < zoom; ++i) window.view()->zoom_in();
            for (int i = 0; i < -zoom; ++i) window.view()->zoom_out();
            if (level) window.select_map_level(level);
            if (edit_nodes) window.select_tool(pwm::gui::Tool::EditNodes);
            if (!gps_files.isEmpty()) window.load_gps_files(gps_files);
            if (select >= 0) {
                if (auto* item = window.scene()->item_for_object(static_cast<size_t>(select))) {
                    item->graphics_item()->setSelected(true);
                    window.view()->centerOn(item->graphics_item());
                }
            }
            if (!weblayer.isEmpty()) {
                const pwm::web::Layer layer = weblayer == "google"      ? pwm::web::Layer::GoogleOrto
                                              : weblayer == "geoportal" ? pwm::web::Layer::GeoportalOrto
                                                                        : pwm::web::Layer::Osm;
                window.web_layers()->set_layer(layer);
            }
            // zrzut, gdy nie ma juz pobieranych kafelkow (najwyzej po 15 s)
            auto* poll = new QTimer(&window);
            auto* waited = new QElapsedTimer;
            waited->start();
            QObject::connect(poll, &QTimer::timeout, &window, [&, poll, waited] {
                if (window.web_layers()->pending_downloads() > 0 && waited->elapsed() < 15000) return;
                poll->stop();
                delete waited;
                if (!window.grab().save(screenshot)) QApplication::exit(2);
                else QApplication::quit();
            });
            poll->start(300);
        });
    }
    if (screenshot.isEmpty() && !gps_files.isEmpty()) {
        if (file_name.isEmpty()) {
            // slady sa rysowane w ukladzie mapy - bez mapy nie ma ich gdzie pokazac
            QTimer::singleShot(0, &window, [&] {
                QMessageBox::information(&window, "pwMapEdit",
                                         QObject::tr("Ślady GPS z linii poleceń wymagają mapy - podaj też plik .mp "
                                                     "albo otwórz mapę i wczytaj ślady z menu File."));
            });
        } else {
            // slady po pierwszym udanym wczytaniu mapy
            auto loaded = std::make_shared<bool>(false);
            QObject::connect(&window, &pwm::gui::MainWindow::map_loaded, &window, [&, loaded](bool ok) {
                if (!ok || *loaded) return;
                *loaded = true;
                window.load_gps_files(gps_files);
            });
        }
    }
    if (!file_name.isEmpty()) window.open_file(file_name);
    return app.exec();
}
