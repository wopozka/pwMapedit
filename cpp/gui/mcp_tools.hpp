// Serwer MCP (Model Context Protocol) dla agenta AI: obsluga wiadomosci JSON-RPC 2.0 i narzedzia, ktorymi agent
// czyta i zmienia mape otwarta w oknie. Niezalezna od transportu - McpServer (mcp_server.hpp) podaje tu tresc
// zadan HTTP, a testy wolaja handle() bezposrednio.
//
// Zasady:
//  * kazde narzedzie zmieniajace mape to jedna komenda na stosie undo okna (tekst "AI: ..."), wiec zmiany
//    widac od razu, a Ctrl+Z cofa cala operacje agenta;
//  * obiekty wskazywane sa indeksem w MapData (jak w calym programie) - indeksy sie nie zmieniaja, usuniecie
//    tylko oznacza obiekt jako usuniety;
//  * wspolrzedne geograficzne [lat, lon] (WGS84, jak w pliku MP), obwiednie [poludnie, zachod, polnoc, wschod];
//  * teksty w UTF-8 (w MapObject sa w cp1250 - konwersja tutaj);
//  * zmiany pol obiektu ida przez rekord MP (to_mp_record -> zmiana linii -> object_from_record), wiec agent
//    moze ustawic kazde pole, ktore program umie zapisac.
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QUrl>
#include <functional>

class QNetworkAccessManager;

namespace pwm::gui {

class MapScene;
class MapView;
class Bookmarks;

class McpDispatcher : public QObject {
    Q_OBJECT
public:
    explicit McpDispatcher(MapScene* scene, MapView* view = nullptr, QObject* parent = nullptr);

    // Odpowiedz na jedna wiadomosc JSON-RPC; pusty obiekt dla powiadomien (bez id) i odpowiedzi klienta.
    QJsonObject handle(const QJsonObject& message);
    // Tresc zadania HTTP -> tresc odpowiedzi: pojedyncza wiadomosc albo tablica (batch). Pusta, gdy nie ma na
    // co odpowiadac (same powiadomienia). Niepoprawny JSON - blad -32700.
    QByteArray handle_body(const QByteArray& body, bool* parse_error = nullptr);

    // Jak handle/handle_body, ale z narzedziami czekajacymi na siec (add_streets): wynik przez done, gdy gotowy
    // (dla narzedzi bez sieci - od razu, jeszcze przed powrotem). Tego uzywa McpServer.
    void handle_async(const QJsonObject& message, std::function<void(const QJsonObject&)> done);
    void handle_body_async(const QByteArray& body, std::function<void(const QByteArray&, bool parse_error)> done);

    // Adres zapytania UUG o ulice (domyslnie Search::uug_url); testy podstawiaja odpowiedzi lokalne.
    void set_address_url_provider(std::function<QUrl(const QString&)> provider) {
        address_url_provider_ = std::move(provider);
    }

    // Nazwa otwartego pliku mapy (narzedzie map_info) - podaje okno.
    void set_file_name_provider(std::function<QString()> provider) { file_name_ = std::move(provider); }

    // Lista bookmarkow okna: add_streets dodaje bookmark "miejscowosc, ulica" w miejscu kazdej dodanej ulicy.
    void set_bookmarks(Bookmarks* bookmarks);

    // Definicje narzedzi (tools/list).
    static QJsonArray tool_definitions();
    // Wersje protokolu MCP, ktore serwer rozumie (od najnowszej).
    static const QStringList& protocol_versions();

signals:
    // Agent zmienil mape albo widok - krotki opis dla paska stanu.
    void activity(const QString& text);

private:
    struct ToolResult {
        QJsonArray content;
        bool error = false;
    };
    ToolResult call_tool(const QString& name, const QJsonObject& args);
    static ToolResult error_result(const QString& text);
    static QJsonObject tool_response(const QJsonValue& id, const ToolResult& result);

    QJsonObject tool_map_info();
    QJsonObject tool_list_types(const QJsonObject& args);
    QJsonObject tool_query_objects(const QJsonObject& args);
    QJsonObject tool_get_objects(const QJsonObject& args);
    QJsonObject tool_add_objects(const QJsonObject& args);
    QJsonObject tool_update_objects(const QJsonObject& args);
    QJsonObject tool_delete_objects(const QJsonObject& args);
    QJsonObject tool_undo(const QJsonObject& args, bool redo);
    QJsonObject tool_show(const QJsonObject& args);
    ToolResult tool_screenshot(const QJsonObject& args);
    // add_streets: zapytania UUG o kazda ulice, potem jedna komenda undo z nowymi poliliniami.
    void tool_add_streets(const QJsonObject& args, std::function<void(const ToolResult&)> done);

    MapScene* scene_;
    QPointer<MapView> view_;
    QPointer<Bookmarks> bookmarks_;
    std::function<QString()> file_name_;
    std::function<QUrl(const QString&)> address_url_provider_;
    QNetworkAccessManager* network_ = nullptr;
};

}  // namespace pwm::gui
