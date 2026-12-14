// Testy serwera MCP dla agenta AI: narzedzia McpDispatcher (na scenie z mapa i stosem undo jak w oknie)
// oraz transport HTTP McpServer. Uruchamiane bez okna: mcp_tests -platform offscreen (tak robi ctest).
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpSocket>
#include <QUndoStack>
#include <QtTest>
#include <QTableWidget>
#include <memory>

#include "bookmarks.hpp"
#include "street_list.hpp"
#include "map_scene.hpp"
#include "map_styles.hpp"
#include "map_view.hpp"
#include "mcp_server.hpp"
#include "mcp_tools.hpp"
#include "misc.hpp"

using namespace pwm;
using namespace pwm::gui;

namespace {

const char* SAMPLE_MAP =
    "[IMG ID]\n"
    "Name=test\n"
    "[END-IMG ID]\n"
    "\n"
    "[ZipCodes]\n"
    "ZipCode1=98-220\n"
    "[END-ZipCodes]\n"
    "\n"
    "[POI]\n"
    "Type=0x2f00\n"
    "Label=Stacja\n"
    "Data0=(52.10000,21.00000)\n"
    "[END]\n"
    "\n"
    "[POLYLINE]\n"
    "Type=0x6\n"
    "Label=Ulica\n"
    "DirIndicator=1\n"
    "Data0=(52.10000,21.00000),(52.10100,21.00100),(52.10200,21.00300)\n"
    "Numbers1=0,O,1,5,E,2,6\n"
    "Data1=(52.10000,21.00000),(52.10200,21.00300)\n"
    "Miasto=Test\n"
    "[END]\n"
    "\n"
    "[POLYGON]\n"
    "Type=0x4e\n"
    "Data0=(52.20000,21.10000),(52.20000,21.11000),(52.21000,21.11000),(52.21000,21.10000)\n"
    "[END]\n"
    "\n";

// Mapa, scena, widok i stos undo przygotowane tak jak w MainWindow::file_loaded.
struct Fixture {
    std::unique_ptr<MapData> map = std::make_unique<MapData>(std::make_unique<MercatorProjection>());
    MapStyles styles{MapStyles::find_icons_dir()};
    QUndoStack stack;
    MapScene scene;
    MapView view{&scene};
    McpDispatcher mcp{&scene, &view};
    std::string original;

    Fixture() {
        map->load_from_string(SAMPLE_MAP);
        Projection& projection = map->projection();
        projection.set_map_bounding_box(map->map_bounding_box());
        projection.calculate_data_offset();
        scene.set_canvas_rectangle(map->map_bounding_box(), projection);
        scene.set_undo_stack(&stack);
        scene.set_map(map.get(), &styles);
        view.set_projection(&projection);
        view.resize(800, 600);
        original = map->to_mp_string();
        mcp.set_file_name_provider([] { return QString("test.mp"); });
    }
    ~Fixture() { scene.clear_map(); }

    QJsonObject rpc(const QString& method, const QJsonObject& params = {}, int id = 1) {
        return mcp.handle({{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", params}});
    }
    // Wynik narzedzia: tresc pierwszego bloku tekstu jako JSON; error - czy narzedzie zglosilo blad
    // (wtedy text to komunikat).
    QJsonObject call(const QString& name, const QJsonObject& args = {}, bool* error = nullptr, QString* text = nullptr) {
        const QJsonObject response = rpc("tools/call", {{"name", name}, {"arguments", args}});
        const QJsonObject result = response.value("result").toObject();
        if (error) *error = result.value("isError").toBool();
        QString t;
        for (const QJsonValue& c : result.value("content").toArray())
            if (c.toObject().value("type").toString() == "text") {
                t = c.toObject().value("text").toString();
                break;
            }
        if (text) *text = t;
        return QJsonDocument::fromJson(t.toUtf8()).object();
    }
    QString record(size_t id) {
        return call("get_objects", {{"ids", QJsonArray{static_cast<qint64>(id)}}})
            .value("objects").toArray().at(0).toObject().value("record").toString();
    }
};

// Zadanie HTTP do serwera; zwraca odpowiedz (status w status, tresc w body).
QByteArray http(quint16 port, const QByteArray& request, int* status, QByteArray* body) {
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, port);
    if (!socket.waitForConnected(3000)) return {};
    socket.write(request);
    QByteArray response;
    QElapsedTimer timer;
    timer.start();
    // odpowiedz konczy sie po Content-Length bajtach tresci
    while (timer.elapsed() < 5000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        socket.waitForReadyRead(20);
        response += socket.readAll();
        const qsizetype end = response.indexOf("\r\n\r\n");
        if (end < 0) continue;
        const QByteArray head = response.left(end);
        const qsizetype cl = head.toLower().indexOf("content-length:");
        const qint64 length = cl < 0 ? 0 : head.mid(cl + 15, head.indexOf("\r\n", cl) - cl - 15).trimmed().toLongLong();
        if (response.size() >= end + 4 + length) {
            *status = response.mid(9, 3).toInt();
            *body = response.mid(end + 4, length);
            return response;
        }
    }
    return {};
}

// Odpowiedzi UUG dla add_streets (zapytanie "miejscowosc, ulica" -> JSON) jako adresy data: - bez internetu.
std::function<QUrl(const QString&)> uug_stub() {
    static const QHash<QString, QByteArray> replies{
        {"Test, Nowa",
         R"j({"type":"street","results":{"1":{"city":"Test","street":"Nowa","jednostka":"{Test,146501}","accuracy":"1",)j"
         R"j("geometry_wkt":"MULTILINESTRING((21.0005 52.1005,21.0010 52.1008),(21.0020 52.1012,21.0010 52.1008))"}}})j"},
        {"Test, Ulica",
         R"j({"type":"street","results":{"1":{"city":"Test","street":"Ulica","accuracy":"1",)j"
         R"j("geometry_wkt":"MULTILINESTRING((21.0000 52.1000,21.0030 52.1020))"}}})j"},
        {"Test, Andersa",
         R"j({"type":"street","results":{"1":{"city":"Test","street":"Generała Władysława Andersa","accuracy":"0.8",)j"
         R"j("geometry_wkt":"MULTILINESTRING((21.0000 52.1100,21.0030 52.1120))"}}})j"},
        {"Daleko, Polna",
         R"j({"type":"street","results":{"1":{"city":"Daleko","street":"Polna","accuracy":"1",)j"
         R"j("geometry_wkt":"MULTILINESTRING((21.0000 52.5000,21.0030 52.5020))"}}})j"},
        {"Test, Brak", R"j({"type":"street","found objects":0,"returned objects":0})j"},
    };
    return [](const QString& query) {
        return QUrl("data:application/json;base64," + QString::fromLatin1(replies.value(query, "{}").toBase64()));
    };
}

QByteArray post(const QByteArray& json, const QByteArray& extra_headers = {}) {
    return "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Type: application/json\r\n"
           "Accept: application/json, text/event-stream\r\n" +
           extra_headers + "Content-Length: " + QByteArray::number(json.size()) + "\r\n\r\n" + json;
}

}  // namespace

class McpTests : public QObject {
    Q_OBJECT
private slots:
    void protocol_messages();
    void map_info_and_types();
    void query_and_get_objects();
    void add_objects_is_one_undo_command();
    void add_objects_rejects_bad_input();
    void update_objects_fields_and_geometry();
    void delete_undo_redo();
    void show_and_screenshot();
    void add_streets_from_uug();
    void street_list_parsing();
    void street_list_add_and_find();
    void existing_street_objects_by_words();
    void http_transport();
};

void McpTests::protocol_messages() {
    Fixture f;
    QJsonObject r = f.rpc("initialize", {{"protocolVersion", "2025-06-18"}, {"capabilities", QJsonObject{}}});
    QCOMPARE(r.value("id").toInt(), 1);
    QCOMPARE(r.value("result").toObject().value("protocolVersion").toString(), QString("2025-06-18"));
    QVERIFY(r.value("result").toObject().value("capabilities").toObject().contains("tools"));
    QCOMPARE(r.value("result").toObject().value("serverInfo").toObject().value("name").toString(), QString("pwmapedit"));
    // nieznana wersja - serwer proponuje najnowsza
    r = f.rpc("initialize", {{"protocolVersion", "1999-01-01"}});
    QCOMPARE(r.value("result").toObject().value("protocolVersion").toString(), McpDispatcher::protocol_versions().front());
    // powiadomienie - bez odpowiedzi
    QVERIFY(f.mcp.handle({{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}}).isEmpty());
    QCOMPARE(f.rpc("ping").value("result").toObject(), QJsonObject());
    // lista narzedzi z poprawnymi schematami
    const QJsonArray tools = f.rpc("tools/list").value("result").toObject().value("tools").toArray();
    QCOMPARE(tools.size(), McpDispatcher::tool_definitions().size());
    QVERIFY(tools.size() >= 10);
    for (const QJsonValue& t : tools) {
        QVERIFY(!t.toObject().value("name").toString().isEmpty());
        QCOMPARE(t.toObject().value("inputSchema").toObject().value("type").toString(), QString("object"));
    }
    QCOMPARE(f.rpc("no/such").value("error").toObject().value("code").toInt(), -32601);
    QCOMPARE(f.rpc("tools/call", {{"name", "no_such_tool"}}).value("error").toObject().value("code").toInt(), -32602);
    // tresc HTTP: bledny JSON i batch
    bool parse_error = false;
    QVERIFY(QJsonDocument::fromJson(f.mcp.handle_body("{zly", &parse_error)).object().contains("error"));
    QVERIFY(parse_error);
    const QByteArray batch = f.mcp.handle_body(
        R"([{"jsonrpc":"2.0","id":7,"method":"ping"},{"jsonrpc":"2.0","method":"notifications/initialized"}])");
    QCOMPARE(QJsonDocument::fromJson(batch).array().size(), 1);
    QVERIFY(f.mcp.handle_body(R"({"jsonrpc":"2.0","method":"notifications/initialized"})").isEmpty());
}

void McpTests::map_info_and_types() {
    Fixture f;
    const QJsonObject info = f.call("map_info");
    QCOMPARE(info.value("file").toString(), QString("test.mp"));
    const QJsonObject objects = info.value("objects").toObject();
    QCOMPARE(objects.value("poi").toInt(), 1);
    QCOMPARE(objects.value("polyline").toInt(), 1);
    QCOMPARE(objects.value("polygon").toInt(), 1);
    QCOMPARE(info.value("bbox").toArray().size(), 4);
    QVERIFY(info.value("header").toArray().contains(QString("Name=test")));
    QVERIFY(!info.value("header").toArray().contains(QString("ZipCode1=98-220")));  // tylko [IMG ID]

    bool error = false;
    QJsonObject types = f.call("list_types", {{"kind", "polyline"}, {"query", "0x6"}}, &error);
    QVERIFY(!error);
    bool found = false;
    for (const QJsonValue& t : types.value("types").toArray()) found = found || t.toObject().value("type") == "0x6";
    QVERIFY(found);
    types = f.call("list_types", {{"kind", "poi"}, {"limit", 3}});
    QCOMPARE(types.value("types").toArray().size(), 3);
    QVERIFY(types.value("total").toInt() > 3);
    f.call("list_types", {{"kind", "lake"}}, &error);
    QVERIFY(error);
}

void McpTests::query_and_get_objects() {
    Fixture f;
    // cala mapa
    QJsonObject r = f.call("query_objects", {{"bbox", QJsonArray{52.0, 20.9, 52.3, 21.2}}});
    QCOMPARE(r.value("total").toInt(), 3);
    // tylko okolice ulicy i POI
    r = f.call("query_objects", {{"bbox", QJsonArray{52.09, 20.99, 52.15, 21.05}}});
    QCOMPARE(r.value("total").toInt(), 2);
    r = f.call("query_objects", {{"bbox", QJsonArray{52.0, 20.9, 52.3, 21.2}}, {"kind", "polyline"}});
    QCOMPARE(r.value("total").toInt(), 1);
    const QJsonObject line = r.value("objects").toArray().at(0).toObject();
    QCOMPARE(line.value("id").toInt(), 1);
    QCOMPARE(line.value("type").toString(), QString("0x6"));
    QCOMPARE(line.value("label").toString(), QString("Ulica"));
    QCOMPARE(line.value("levels").toArray(), (QJsonArray{0, 1}));
    QCOMPARE(line.value("nodes").toInt(), 3);
    r = f.call("query_objects", {{"bbox", QJsonArray{52.0, 20.9, 52.3, 21.2}}, {"label", "stac"}});
    QCOMPARE(r.value("total").toInt(), 1);
    r = f.call("query_objects", {{"bbox", QJsonArray{52.0, 20.9, 52.3, 21.2}}, {"type", "0x4e"}});
    QCOMPARE(r.value("objects").toArray().at(0).toObject().value("id").toInt(), 2);
    // stronicowanie
    r = f.call("query_objects", {{"bbox", QJsonArray{52.0, 20.9, 52.3, 21.2}}, {"limit", 2}});
    QCOMPARE(r.value("objects").toArray().size(), 2);
    QCOMPARE(r.value("next_offset").toInt(), 2);
    r = f.call("query_objects", {{"bbox", QJsonArray{52.0, 20.9, 52.3, 21.2}}, {"limit", 2}, {"offset", 2}});
    QCOMPARE(r.value("objects").toArray().size(), 1);
    QVERIFY(!r.contains("next_offset"));

    const QString rec = f.record(1);
    QVERIFY(rec.startsWith("[POLYLINE]\nType=0x6\nLabel=Ulica"));
    QVERIFY(rec.contains("Data0=(52.10000,21.00000),(52.10100,21.00100),(52.10200,21.00300)"));
    QVERIFY(rec.endsWith("[END]"));
    bool error = false;
    f.call("get_objects", {{"ids", QJsonArray{99}}}, &error);
    QVERIFY(error);
}

void McpTests::add_objects_is_one_undo_command() {
    Fixture f;
    QSignalSpy activity(&f.mcp, &McpDispatcher::activity);
    bool error = false;
    QString text;
    const QJsonObject r = f.call(
        "add_objects",
        {{"objects",
          QJsonArray{
              QJsonObject{{"kind", "polyline"},
                          {"type", "0x6"},
                          {"label", QString::fromUtf8("Główna")},
                          {"coords", QJsonArray{QJsonArray{52.105, 21.0}, QJsonArray{52.106, 21.002}}},
                          {"fields", QJsonObject{{"endlevel", 1}, {"DirIndicator", 1}}}},
              QJsonObject{{"kind", "poi"}, {"type", 0x2f06}, {"coords", QJsonArray{52.1055, 21.001}}},
              // polygon z powtorzonym pierwszym wezlem i druga czescia (dziura)
              QJsonObject{{"kind", "polygon"},
                          {"type", "0x4e"},
                          {"coords", QJsonArray{QJsonArray{QJsonArray{52.0, 21.0}, QJsonArray{52.0, 21.01},
                                                           QJsonArray{52.01, 21.01}, QJsonArray{52.0, 21.0}},
                                                QJsonArray{QJsonArray{52.002, 21.002}, QJsonArray{52.002, 21.004},
                                                           QJsonArray{52.004, 21.004}}}}},
          }}},
        &error, &text);
    QVERIFY2(!error, qPrintable(text));
    QCOMPARE(r.value("ids").toArray(), (QJsonArray{3, 4, 5}));
    QCOMPARE(f.stack.count(), 1);
    QVERIFY(f.stack.undoText().startsWith("AI:"));
    QCOMPARE(activity.count(), 1);
    // obiekty sa na scenie
    QVERIFY(f.scene.item_for_object(3));
    const QString line = f.record(3);
    QVERIFY2(line.contains(QString::fromUtf8("Label=Główna")), qPrintable(line));
    QVERIFY(line.contains("EndLevel=1"));
    QVERIFY(line.contains("DirIndicator=1"));
    QVERIFY(line.contains("Data0=(52.10500,21.00000),(52.10600,21.00200)"));
    QCOMPARE(f.record(4).section('\n', 1, 1), QString("Type=0x2f06"));
    const QString polygon = f.record(5);
    QCOMPARE(polygon.count("Data0="), 2);
    QVERIFY(polygon.contains("Data0=(52.00000,21.00000),(52.00000,21.01000),(52.01000,21.01000)\n"));
    // jedno Ctrl+Z cofa wszystko
    f.stack.undo();
    QCOMPARE(f.map->to_mp_string(), f.original);
    f.stack.redo();
    QCOMPARE(f.call("map_info").value("objects").toObject().value("poi").toInt(), 2);
}

void McpTests::add_objects_rejects_bad_input() {
    Fixture f;
    const auto add = [&](const QJsonObject& obj, const char* expected) {
        bool error = false;
        QString text;
        f.call("add_objects", {{"objects", QJsonArray{obj}}}, &error, &text);
        QVERIFY2(error, expected);
        QVERIFY2(text.contains(QString::fromUtf8(expected)), qPrintable(text));
    };
    const QJsonArray line{QJsonArray{52.1, 21.0}, QJsonArray{52.2, 21.0}};
    add({{"kind", "poi"}, {"type", "0x2f00"}, {"coords", line}}, "POI");
    add({{"kind", "polyline"}, {"type", "0x6"}, {"coords", QJsonArray{QJsonArray{52.1, 21.0}}}}, "co najmniej 2");
    add({{"kind", "polygon"}, {"type", "0x4e"}, {"coords", line}}, "co najmniej 3");
    add({{"kind", "polyline"}, {"type", "zielony"}, {"coords", line}}, "type");
    add({{"kind", "polyline"}, {"type", "0x6"}, {"coords", QJsonArray{QJsonArray{95.0, 21.0}, QJsonArray{52.2, 21.0}}}},
        "poza zakresem");
    add({{"kind", "polyline"}, {"type", "0x6"}, {"coords", line}, {"label", QString::fromUtf8("日本")}}, "cp1250");
    add({{"kind", "polyline"}, {"type", "0x6"}, {"coords", line}, {"fields", QJsonObject{{"CityName", "X"}}}},
        "nie jest zapisywane");
    add({{"kind", "polyline"}, {"type", "0x6"}, {"coords", line}, {"fields", QJsonObject{{"Data1", "(1,2)"}}}},
        "coords");
    add({{"kind", "polyline"}, {"type", "0x6"}, {"coords", line}, {"level", 7}}, "level");
    // blad w jednym obiekcie - nic nie dodano
    bool error = false;
    f.call("add_objects",
           {{"objects", QJsonArray{QJsonObject{{"kind", "polyline"}, {"type", "0x6"}, {"coords", line}},
                                   QJsonObject{{"kind", "poi"}, {"type", "0x6"}, {"coords", line}}}}},
           &error);
    QVERIFY(error);
    QCOMPARE(f.stack.count(), 0);
    QCOMPARE(f.map->to_mp_string(), f.original);
}

void McpTests::update_objects_fields_and_geometry() {
    Fixture f;
    bool error = false;
    QString text;
    QJsonObject r = f.call(
        "update_objects",
        {{"changes",
          QJsonArray{
              QJsonObject{{"id", 1},
                          {"label", QString::fromUtf8("Długa")},
                          {"fields", QJsonObject{{"DirIndicator", QJsonValue::Null}, {"StreetDesc", "opis"}}}},
              QJsonObject{{"id", 0}, {"type", "0x2f00"}},  // bez zmian
              QJsonObject{{"id", 2},
                          {"geometry", QJsonObject{{"level", 0},
                                                   {"coords", QJsonArray{QJsonArray{52.2, 21.1}, QJsonArray{52.2, 21.12},
                                                                         QJsonArray{52.22, 21.11}}}}}}}}},
        &error, &text);
    QVERIFY2(!error, qPrintable(text));
    QCOMPARE(r.value("changed").toArray(), (QJsonArray{1, 2}));
    QCOMPARE(r.value("unchanged").toArray(), (QJsonArray{0}));
    QCOMPARE(f.stack.count(), 1);
    QString line = f.record(1);
    QVERIFY(line.contains(QString::fromUtf8("Label=Długa")));
    QVERIFY(!line.contains("DirIndicator"));
    QVERIFY(line.contains("StreetDesc=opis"));
    QVERIFY(line.contains("Numbers1=0,O,1,5,E,2,6"));  // geometria nietknieta
    QVERIFY(f.record(2).contains("Data0=(52.20000,21.10000),(52.20000,21.12000),(52.22000,21.11000)\n"));

    // nowa geometria Data0 linii z numeracja: numeracja usunieta, Data1 zostaje
    r = f.call("update_objects",
               {{"changes", QJsonArray{QJsonObject{
                                {"id", 1},
                                {"geometry", QJsonObject{{"level", 0},
                                                         {"coords", QJsonArray{QJsonArray{52.1, 21.0},
                                                                               QJsonArray{52.103, 21.004}}}}}}}}},
               &error, &text);
    QVERIFY2(!error, qPrintable(text));
    QCOMPARE(r.value("numbering_dropped").toArray(), (QJsonArray{1}));
    line = f.record(1);
    QVERIFY(!line.contains("Numbers"));
    QVERIFY(line.contains("Data0=(52.10000,21.00000),(52.10300,21.00400)\nData1="));
    // usuniecie poziomu Data1
    f.call("update_objects",
           {{"changes", QJsonArray{QJsonObject{{"id", 1}, {"geometry", QJsonObject{{"level", 1}, {"coords", QJsonArray{}}}}}}}},
           &error);
    QVERIFY(!error);
    QVERIFY(!f.record(1).contains("Data1"));
    // ostatniego poziomu nie da sie usunac
    f.call("update_objects",
           {{"changes", QJsonArray{QJsonObject{{"id", 1}, {"geometry", QJsonObject{{"level", 0}, {"coords", QJsonArray{}}}}}}}},
           &error, &text);
    QVERIFY(error);
    QCOMPARE(f.stack.count(), 3);
    while (f.stack.canUndo()) f.stack.undo();
    QCOMPARE(f.map->to_mp_string(), f.original);
}

void McpTests::delete_undo_redo() {
    Fixture f;
    bool error = false;
    QJsonObject r = f.call("delete_objects", {{"ids", QJsonArray{0, 2}}}, &error);
    QVERIFY(!error);
    QCOMPARE(r.value("deleted").toArray(), (QJsonArray{0, 2}));
    QCOMPARE(f.call("query_objects", {{"bbox", QJsonArray{52.0, 20.9, 52.3, 21.2}}}).value("total").toInt(), 1);
    f.call("get_objects", {{"ids", QJsonArray{0}}}, &error);
    QVERIFY(error);  // usuniety
    r = f.call("undo");
    QCOMPARE(r.value("undone").toArray().size(), 1);
    QCOMPARE(f.map->to_mp_string(), f.original);
    r = f.call("redo", {{"steps", 5}});
    QCOMPARE(r.value("redone").toArray().size(), 1);
    QCOMPARE(f.call("map_info").value("objects").toObject().value("poi").toInt(), 0);
}

void McpTests::show_and_screenshot() {
    Fixture f;
    bool error = false;
    QJsonObject r = f.call("show", {{"ids", QJsonArray{1}}}, &error);
    QVERIFY(!error);
    QCOMPARE(r.value("selected").toInt(), 1);
    const QJsonArray vb = r.value("view_bbox").toArray();
    QVERIFY(vb.size() == 4);
    // linia (52.100-52.102, 21.000-21.003) w widoku
    QVERIFY(vb[0].toDouble() <= 52.1 && vb[2].toDouble() >= 52.102);
    QVERIFY(vb[1].toDouble() <= 21.0 && vb[3].toDouble() >= 21.003);
    // query_objects bez bbox - widoczny obszar
    QVERIFY(f.call("query_objects").value("total").toInt() >= 1);

    const QJsonObject response =
        f.rpc("tools/call", {{"name", "screenshot"}, {"arguments", QJsonObject{{"max_size", 400}}}});
    const QJsonArray content = response.value("result").toObject().value("content").toArray();
    QCOMPARE(content.size(), 2);
    const QJsonObject image = content[0].toObject();
    QCOMPARE(image.value("type").toString(), QString("image"));
    QCOMPARE(image.value("mimeType").toString(), QString("image/png"));
    const QImage png = QImage::fromData(QByteArray::fromBase64(image.value("data").toString().toLatin1()), "PNG");
    QVERIFY(!png.isNull());
    QVERIFY(png.width() <= 400 && png.height() <= 400);
}

void McpTests::add_streets_from_uug() {
    Fixture f;
    f.mcp.set_address_url_provider(uug_stub());
    Bookmarks bookmarks;
    f.mcp.set_bookmarks(&bookmarks);
    const QJsonObject args{
        {"streets", QJsonArray{QJsonObject{{"city", "Test"}, {"street", "Nowa"}},
                               QJsonObject{{"city", "Test"}, {"street", "Ulica"}},  // juz jest w mapie
                               QJsonObject{{"city", "Test"}, {"street", "Andersa"}},
                               QJsonObject{{"city", "Daleko"}, {"street", "Polna"}},
                               QJsonObject{{"city", "Test"}, {"street", "Brak"}},
                               QJsonObject{{"city", "test"}, {"street", "NOWA"}}}}};  // powtorzona
    const QJsonObject message{{"jsonrpc", "2.0"}, {"id", 5}, {"method", "tools/call"},
                              {"params", QJsonObject{{"name", "add_streets"}, {"arguments", args}}}};
    // bez transportu asynchronicznego - blad narzedzia
    QVERIFY(f.mcp.handle(message).value("result").toObject().value("isError").toBool());

    QJsonObject response;
    bool got = false;
    f.mcp.handle_async(message, [&](const QJsonObject& r) {
        response = r;
        got = true;
    });
    QTRY_VERIFY_WITH_TIMEOUT(got, 10000);
    QCOMPARE(response.value("id").toInt(), 5);
    const QJsonObject result = response.value("result").toObject();
    QVERIFY(!result.value("isError").toBool());
    const QJsonObject r =
        QJsonDocument::fromJson(result.value("content").toArray().at(0).toObject().value("text").toString().toUtf8()).object();

    const QJsonArray added = r.value("added").toArray();
    QCOMPARE(added.size(), 1);
    QCOMPARE(added[0].toObject().value("street").toString(), QString("Nowa"));
    QCOMPARE(added[0].toObject().value("ids").toArray(), (QJsonArray{3}));  // odcinki polaczone w jedna linie
    const QString record = f.record(3);
    QVERIFY2(record.contains("Label=Nowa"), qPrintable(record));
    QVERIFY(record.contains("Miasto=Test"));
    QVERIFY(record.contains("Type=0x16"));  // Walkway, gdy nie podano typu
    QVERIFY(record.contains("Data0=(52.10050,21.00050),(52.10080,21.00100),(52.10120,21.00200)"));
    // bookmark w srodku obwiedni dodanej ulicy
    QCOMPARE(added[0].toObject().value("bookmark").toString(), QString("Test, Nowa"));
    QCOMPARE(bookmarks.items().size(), 1);
    QCOMPARE(bookmarks.items()[0].name, QString("Test, Nowa"));
    QVERIFY(std::abs(bookmarks.items()[0].latitude - 52.10085) < 1e-9);
    QVERIFY(std::abs(bookmarks.items()[0].longitude - 21.00125) < 1e-9);

    const QJsonArray existing = r.value("existing").toArray();
    QCOMPARE(existing.size(), 1);
    QCOMPARE(existing[0].toObject().value("ids").toArray(), (QJsonArray{1}));

    const QJsonArray not_found = r.value("not_found").toArray();
    QCOMPARE(not_found.size(), 3);
    QCOMPARE(not_found[0].toObject().value("street").toString(), QString("Andersa"));
    QVERIFY(not_found[0].toObject().value("similar").toArray().at(0).toString().contains(QString::fromUtf8("Andersa")));
    QVERIFY(not_found[1].toObject().value("reason").toString().contains("poza obszarem mapy"));
    QCOMPARE(not_found[2].toObject().value("street").toString(), QString("Brak"));
    QCOMPARE(r.value("duplicates").toArray().size(), 1);
    QVERIFY(r.value("summary").toString().contains(QString::fromUtf8("Nie można znaleźć: Test, Andersa")));

    // jedna komenda undo
    QCOMPARE(f.stack.count(), 1);
    f.stack.undo();
    QCOMPARE(f.map->to_mp_string(), f.original);

    // bledne wywolanie - od razu blad
    got = false;
    f.mcp.handle_async(QJsonObject{{"jsonrpc", "2.0"}, {"id", 6}, {"method", "tools/call"},
                                   {"params", QJsonObject{{"name", "add_streets"}, {"arguments", QJsonObject{}}}}},
                       [&](const QJsonObject& r2) {
                           response = r2;
                           got = true;
                       });
    QVERIFY(got);
    QVERIFY(response.value("result").toObject().value("isError").toBool());
}

void McpTests::street_list_parsing() {
    auto u = [](const char* s) { return QString::fromUtf8(s); };
    // cp1250 czytany jako cp1252/Latin-1, UTF-8 czytany jako Latin-1 i cp1250; poprawny tekst bez zmian
    QCOMPARE(repair_polish_text(u("Bia³a")), u("Biała"));
    QCOMPARE(repair_polish_text(u("Œwiêtego Ducha")), u("Świętego Ducha"));
    QCOMPARE(repair_polish_text(u("¯ó³kiewskiego")), u("Żółkiewskiego"));
    QCOMPARE(repair_polish_text(u("BiaÅ‚a")), u("Biała"));
    QCOMPARE(repair_polish_text(u("BiaĹ‚a")), u("Biała"));
    // UTF-8 czytany jako Latin-2 (ISO-8859-2): bajt 0x82 zostaje znakiem sterujacym U+0082
    QCOMPARE(repair_polish_text(QString("D") + QChar(0x0139) + QChar(0x0082) + "uga"), u("Długa"));
    QCOMPARE(repair_polish_text(QString(QChar(0x0139)) + QChar(0x009A) + "wi" + QChar(0x00C4) + QChar(0x0099) + "tego"),
             u("Świętego"));
    QCOMPARE(repair_polish_text(u("Łódź, Kórnik")), u("Łódź, Kórnik"));
    QCOMPARE(repair_polish_text(u("Kórnik")), u("Kórnik"));
    QCOMPARE(repair_polish_text(u("Akacjowa")), u("Akacjowa"));
    // plik: UTF-8 (z BOM) albo cp1250
    QCOMPARE(decode_text_file(QByteArray("\xA3\xF3\x64\x9F")), u("Łódź"));
    QCOMPARE(decode_text_file(QByteArray("\xEF\xBB\xBF\xC5\x81\xC3\xB3\x64\xC5\xBA")), u("Łódź"));

    const QList<StreetListRow> rows = parse_street_list(
        u("województwo,powiat,gmina,miejscowość,ulica\n"
          "-POMORSKIE,kartuski,Chmielno,Borzestowo,Akacjowa-\r\n"
          "+  MAZOWIECKIE,warszawski zachodni,Ożarów Mazowiecki,Ożarów Mazowiecki,Leśna +\n"
          "---\n"
          "\n"
          "Kraków,Długa\n"
          "ŁÓDZKIE,zgierski,Zgierz,Zgierz,Aleja 1 Maja, boczna\n"
          "samo słowo\n"));
    QCOMPARE(rows.size(), 4);
    QCOMPARE(rows[0].voivodeship, u("POMORSKIE"));
    QCOMPARE(rows[0].county, u("kartuski"));
    QCOMPARE(rows[0].commune, u("Chmielno"));
    QCOMPARE(rows[0].city, u("Borzestowo"));
    QCOMPARE(rows[0].street, u("Akacjowa"));
    QCOMPARE(rows[1].voivodeship, u("MAZOWIECKIE"));
    QCOMPARE(rows[1].street, u("Leśna"));
    QCOMPARE(rows[2].city, u("Kraków"));
    QCOMPARE(rows[2].street, u("Długa"));
    QVERIFY(rows[2].voivodeship.isEmpty());
    QCOMPARE(rows[3].street, u("Aleja 1 Maja, boczna"));
    // cala wklejka w zlym kodowaniu
    const QList<StreetListRow> broken = parse_street_list(u("-POMORSKIE,kartuski,Chmielno,Borzestowo,Œwiêtego-"));
    QCOMPARE(broken.size(), 1);
    QCOMPARE(broken[0].street, u("Świętego"));
    // linie naprawiane osobno: poprawna linia ze "ś" obok zepsutej
    const QList<StreetListRow> mixed = parse_street_list(QString("-X,y,z,Kraków,Śląska-\n-X,y,z,Kraków,D") + QChar(0x0139) +
                                                         QChar(0x0082) + "uga-\n");
    QCOMPARE(mixed.size(), 2);
    QCOMPARE(mixed[0].street, u("Śląska"));
    QCOMPARE(mixed[1].street, u("Długa"));
}

void McpTests::street_list_add_and_find() {
    Fixture f;
    Bookmarks bookmarks;
    StreetListDialog dialog(&f.scene, &bookmarks, {});
    dialog.set_address_url_provider(uug_stub());
    QSignalSpy finished(&dialog, &StreetListDialog::work_finished);
    QCOMPARE(dialog.append_text("-X,y,z,Test,Nowa-\n"
                                "-X,y,z,Test,Ulica-\n"  // juz jest w mapie - konflikt
                                "-X,y,z,Test,Andersa-\n"  // tylko przyblizone trafienie
                                "-X,y,z,Daleko,Polna-\n"  // poza mapa
                                "-X,y,z,Test,Nowa-\n"),  // powtorzony wiersz
             5);
    const int commands = f.stack.count();
    dialog.add_streets();
    QVERIFY(dialog.busy());
    QVERIFY(finished.wait(5000));
    QVERIFY(!dialog.busy());
    using State = StreetListDialog::State;
    QCOMPARE(dialog.state(0), State::Added);
    QCOMPARE(dialog.state(1), State::Conflict);
    QCOMPARE(dialog.state(2), State::NotFound);
    QCOMPARE(dialog.state(3), State::NotFound);
    QVERIFY(dialog.result_text(3).contains(QString::fromUtf8("poza obszarem mapy")));
    QCOMPARE(dialog.state(4), State::NotFound);
    QVERIFY(dialog.result_text(4).contains(QString::fromUtf8("powtórzony")));
    QCOMPARE(f.stack.count(), commands + 1);  // jedna komenda undo
    QCOMPARE(bookmarks.items().size(), 2);
    QCOMPARE(bookmarks.items()[0].name, QString("Test/Nowa"));
    QCOMPARE(bookmarks.items()[1].name, QString("Test/Ulica - konflikt"));
    QVERIFY(std::abs(bookmarks.items()[0].latitude - 52.10085) < 1e-9);
    const std::string mp = f.map->to_mp_string();
    QVERIFY(mp.find("Type=0x16\nLabel=Nowa") != std::string::npos);
    QVERIFY(mp.find("Type=0x16\nLabel=Ulica") != std::string::npos);

    // drugi raz Dodaj - dodane i powtorzone wiersze pominiete (bez duplikatow w mapie), nieznalezione szukane znowu
    dialog.add_streets();
    QVERIFY(dialog.busy());
    QVERIFY(finished.wait(5000));
    QCOMPARE(dialog.state(0), State::Added);
    QCOMPARE(dialog.state(2), State::NotFound);
    QCOMPARE(dialog.state(4), State::NotFound);
    QCOMPARE(f.stack.count(), commands + 1);
    f.stack.undo();
    QCOMPARE(f.map->to_mp_string(), f.original);

    // reczna poprawka komorki: kodowanie naprawione, wynik wiersza skasowany
    auto* table = dialog.findChild<QTableWidget*>();
    QVERIFY(table);
    table->item(2, 4)->setText(QString::fromUtf8("Bia³a"));
    QCOMPARE(dialog.row(2).street, QString::fromUtf8("Biała"));
    QCOMPARE(dialog.state(2), State::None);
    QVERIFY(dialog.result_text(2).isEmpty());
    QCOMPARE(dialog.state(0), State::Added);

    // Znajdz: ulica w mapie i podpowiedz dla fragmentu nazwy
    dialog.clear_rows();
    dialog.append_text("POMORSKIE,kartuski,Chmielno,Test,Ulica\nPOMORSKIE,kartuski,Chmielno,Test,Uli\n");
    bookmarks.clear();
    dialog.find_streets();
    QCOMPARE(dialog.state(0), State::Found);
    QCOMPARE(dialog.state(1), State::NotFound);
    QVERIFY(dialog.result_text(1).contains("podobne: Ulica (Test)"));
    QCOMPARE(bookmarks.items().size(), 1);
    QCOMPARE(bookmarks.items()[0].name, QString("Test/Ulica"));
    QVERIFY(std::abs(bookmarks.items()[0].latitude - 52.101) < 1e-6);
}

void McpTests::existing_street_objects_by_words() {
    // ta sama ulica: numer drogi po kodzie oznaczenia pomijany, te same slowa w dowolnej kolejnosci;
    // czesc slow to tylko podobna ulica
    MapData map;
    map.load_from_string(encoding::utf8_to_cp1250(
        "[IMG ID]\nName=x\n[END-IMG ID]\n\n"
        "[POLYLINE]\nType=0x3\nLabel=~[0x05]91 Marii Skłodowskiej-Curie\nData0=(51.7,19.5),(51.71,19.51)\n"
        "Miasto=Łódź\n[END]\n\n"
        "[POLYLINE]\nType=0x6\nLabel=Marii Skłodowskiej-Curie\nData0=(51.71,19.51),(51.72,19.52)\nMiasto=Łódź\n[END]\n\n"
        "[POLYLINE]\nType=0x6\nLabel=~[0x1e]12 Polna Dolna\nData0=(51.8,19.5),(51.81,19.51)\nMiasto=Łódź\n[END]\n"));
    auto u = [](const char* s) { return QString::fromUtf8(s); };
    QCOMPARE(existing_street_objects(map, u("Skłodowskiej-Curie Marii"), u("Łódź"), 0x16), (std::vector<size_t>{0, 1}));
    QCOMPARE(existing_street_objects(map, u("marii sklodowskiej curie"), u("lodz"), 0x16), (std::vector<size_t>{0, 1}));
    QVERIFY(existing_street_objects(map, u("Skłodowskiej"), u("Łódź"), 0x16).empty());
    QCOMPARE(existing_street_objects(map, u("Polna Dolna"), u("Łódź"), 0x16), (std::vector<size_t>{2}));
    QVERIFY(existing_street_objects(map, u("Polna"), u("Łódź"), 0x16).empty());
}

void McpTests::http_transport() {
    Fixture f;
    McpServer server(&f.mcp);
    QVERIFY2(server.start(0), qPrintable(server.error_string()));
    QVERIFY(server.running());
    QVERIFY(server.url().endsWith(QString(":%1/mcp").arg(server.port())));
    int status = 0;
    QByteArray body;
    QVERIFY(!http(server.port(), post(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18"}})"),
                  &status, &body).isEmpty());
    QCOMPARE(status, 200);
    QCOMPARE(QJsonDocument::fromJson(body).object().value("result").toObject().value("protocolVersion").toString(),
             QString("2025-06-18"));
    // powiadomienie - 202 bez tresci
    http(server.port(), post(R"({"jsonrpc":"2.0","method":"notifications/initialized"})"), &status, &body);
    QCOMPARE(status, 202);
    QVERIFY(body.isEmpty());
    // wywolanie narzedzia zmieniajacego mape
    http(server.port(),
         post(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"delete_objects","arguments":{"ids":[0]}}})"),
         &status, &body);
    QCOMPARE(status, 200);
    QVERIFY(f.map->objects()[0].deleted);
    // bez SSE, obca strona, zly adres, bledny JSON
    http(server.port(), "GET /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\nAccept: text/event-stream\r\n\r\n", &status, &body);
    QCOMPARE(status, 405);
    http(server.port(), post(R"({"jsonrpc":"2.0","id":3,"method":"ping"})", "Origin: https://evil.example\r\n"), &status,
         &body);
    QCOMPARE(status, 403);
    http(server.port(), post(R"({"jsonrpc":"2.0","id":3,"method":"ping"})", "Origin: http://localhost:3000\r\n"), &status,
         &body);
    QCOMPARE(status, 200);
    http(server.port(), "POST /inne HTTP/1.1\r\nContent-Length: 0\r\n\r\n", &status, &body);
    QCOMPARE(status, 404);
    http(server.port(), post("{zly"), &status, &body);
    QCOMPARE(status, 400);
    // narzedzie czekajace na siec - odpowiedz HTTP po odpowiedzi UUG
    f.mcp.set_address_url_provider(uug_stub());
    http(server.port(),
         post(R"({"jsonrpc":"2.0","id":9,"method":"tools/call","params":{"name":"add_streets","arguments":{"streets":[{"city":"Test","street":"Nowa"}]}}})"),
         &status, &body);
    QCOMPARE(status, 200);
    QVERIFY(body.contains(R"(\"street\":\"Nowa\")"));
    server.stop();
    QVERIFY(!server.running());
}

QTEST_MAIN(McpTests)
#include "test_mcp.moc"
