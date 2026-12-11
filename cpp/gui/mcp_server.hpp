// Serwer MCP dla agenta AI: transport "Streamable HTTP" protokolu MCP w najprostszej postaci - POST /mcp
// z wiadomoscia JSON-RPC, odpowiedz application/json (bez strumienia SSE). Wiadomosci obsluguje McpDispatcher.
//
// Bezpieczenstwo: nasluch tylko na 127.0.0.1; zadania z naglowkiem Origin spoza localhost sa odrzucane (ochrona
// przed DNS rebinding ze strony WWW otwartej w przegladarce). Serwer dziala w watku GUI - wywolania narzedzi
// sa zwyklymi wywolaniami na scenie.
//
// Podlaczenie w Claude Code: claude mcp add --transport http pwmapedit http://127.0.0.1:8765/mcp
#pragma once

#include <QHash>
#include <QSet>
#include <QObject>
#include <QString>

class QTcpServer;
class QTcpSocket;

namespace pwm::gui {

class McpDispatcher;

class McpServer : public QObject {
    Q_OBJECT
public:
    static constexpr quint16 DEFAULT_PORT = 8765;
    static constexpr qint64 MAX_HEADER_SIZE = 64 * 1024;
    static constexpr qint64 MAX_BODY_SIZE = 32 * 1024 * 1024;

    explicit McpServer(McpDispatcher* dispatcher, QObject* parent = nullptr);
    ~McpServer() override;

    // Nasluch na 127.0.0.1:port (0 - dowolny wolny port). false - blad w error_string().
    bool start(quint16 port = DEFAULT_PORT);
    void stop();
    bool running() const;
    quint16 port() const;
    QString error_string() const { return error_; }
    // Adres do podania agentowi, np. http://127.0.0.1:8765/mcp
    QString url() const;

signals:
    void running_changed(bool running);

private:
    void new_connection();
    void read_client(QTcpSocket* socket);
    // Kolejne pelne zadania z bufora polaczenia; przerwa, gdy polaczenie czeka na odpowiedz narzedzia
    // (odpowiedzi HTTP/1.1 musza isc w kolejnosci zadan).
    void process_buffer(QTcpSocket* socket);
    void process_request(QTcpSocket* socket, const QByteArray& method, const QByteArray& path,
                         const QHash<QByteArray, QByteArray>& headers, const QByteArray& body);
    static void send_response(QTcpSocket* socket, int status, const QByteArray& body, const QByteArray& content_type,
                              bool close, const QList<QPair<QByteArray, QByteArray>>& extra_headers = {});

    McpDispatcher* dispatcher_;
    QTcpServer* server_;
    QHash<QTcpSocket*, QByteArray> buffers_;
    QSet<QTcpSocket*> busy_;  // polaczenia czekajace na odpowiedz narzedzia (np. add_streets pyta UUG)
    QString error_;
};

}  // namespace pwm::gui
