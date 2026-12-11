#include "mcp_server.hpp"

#include <QHostAddress>
#include <QPointer>
#include <memory>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>

#include "mcp_tools.hpp"

namespace pwm::gui {

namespace {

QByteArray status_text(int status) {
    switch (status) {
        case 200: return "OK";
        case 202: return "Accepted";
        case 400: return "Bad Request";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 411: return "Length Required";
        case 413: return "Payload Too Large";
        case 431: return "Request Header Fields Too Large";
        case 501: return "Not Implemented";
        default: return "Error";
    }
}

// Origin dozwolony: brak naglowka (klient spoza przegladarki) albo strona z tego komputera.
bool origin_allowed(const QByteArray& origin) {
    if (origin.isEmpty()) return true;
    const QString host = QUrl(QString::fromLatin1(origin)).host();
    return host == "localhost" || host == "127.0.0.1" || host == "::1";
}

}  // namespace

McpServer::McpServer(McpDispatcher* dispatcher, QObject* parent)
    : QObject(parent), dispatcher_(dispatcher), server_(new QTcpServer(this)) {
    connect(server_, &QTcpServer::newConnection, this, &McpServer::new_connection);
}

McpServer::~McpServer() { stop(); }

bool McpServer::start(quint16 port) {
    if (server_->isListening()) return true;
    if (!server_->listen(QHostAddress::LocalHost, port)) {
        error_ = server_->errorString();
        return false;
    }
    error_.clear();
    emit running_changed(true);
    return true;
}

void McpServer::stop() {
    if (!server_->isListening() && buffers_.isEmpty()) return;
    const bool was_running = server_->isListening();
    server_->close();
    const QList<QTcpSocket*> sockets = buffers_.keys();
    buffers_.clear();
    busy_.clear();
    for (QTcpSocket* socket : sockets) {
        socket->disconnect(this);
        socket->abort();
        socket->deleteLater();
    }
    if (was_running) emit running_changed(false);
}

bool McpServer::running() const { return server_->isListening(); }

quint16 McpServer::port() const { return server_->serverPort(); }

QString McpServer::url() const { return QString("http://127.0.0.1:%1/mcp").arg(port()); }

void McpServer::new_connection() {
    while (QTcpSocket* socket = server_->nextPendingConnection()) {
        buffers_.insert(socket, QByteArray());
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] { read_client(socket); });
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            buffers_.remove(socket);
            busy_.remove(socket);
            socket->deleteLater();
        });
    }
}

void McpServer::read_client(QTcpSocket* socket) {
    if (!buffers_.contains(socket)) return;
    buffers_[socket] += socket->readAll();
    process_buffer(socket);
}

void McpServer::process_buffer(QTcpSocket* socket) {
    // w jednym pakiecie moze byc kilka zadan (keep-alive)
    while (buffers_.contains(socket) && !busy_.contains(socket)) {
        QByteArray& buffer = buffers_[socket];
        const qsizetype header_end = buffer.indexOf("\r\n\r\n");
        if (header_end < 0) {
            if (buffer.size() > MAX_HEADER_SIZE) {
                send_response(socket, 431, {}, {}, true);
                buffers_.remove(socket);
            }
            return;
        }
        const QList<QByteArray> header_lines = buffer.left(header_end).split('\n');
        const QList<QByteArray> request_line = header_lines.value(0).trimmed().split(' ');
        if (request_line.size() != 3 || !request_line[2].startsWith("HTTP/1.")) {
            send_response(socket, 400, {}, {}, true);
            buffers_.remove(socket);
            return;
        }
        QHash<QByteArray, QByteArray> headers;
        for (qsizetype i = 1; i < header_lines.size(); ++i) {
            const QByteArray& line = header_lines[i];
            const qsizetype colon = line.indexOf(':');
            if (colon > 0) headers.insert(line.left(colon).trimmed().toLower(), line.mid(colon + 1).trimmed());
        }
        if (headers.contains("transfer-encoding")) {
            send_response(socket, 501, {}, {}, true);  // chunked nie jest obslugiwane - klienci MCP podaja dlugosc
            buffers_.remove(socket);
            return;
        }
        bool ok = true;
        const qint64 length = headers.contains("content-length") ? headers.value("content-length").toLongLong(&ok) : 0;
        if (!ok || length < 0) {
            send_response(socket, 400, {}, {}, true);
            buffers_.remove(socket);
            return;
        }
        if (length > MAX_BODY_SIZE) {
            send_response(socket, 413, {}, {}, true);
            buffers_.remove(socket);
            return;
        }
        const qsizetype body_start = header_end + 4;
        if (buffer.size() < body_start + length) return;  // czekamy na reszte tresci
        const QByteArray body = buffer.mid(body_start, length);
        buffer.remove(0, body_start + length);
        process_request(socket, request_line[0], request_line[1], headers, body);
    }
}

void McpServer::process_request(QTcpSocket* socket, const QByteArray& method, const QByteArray& path,
                                 const QHash<QByteArray, QByteArray>& headers, const QByteArray& body) {
    const bool close = headers.value("connection").toLower() == "close";
    auto reply = [&](int status, const QByteArray& content = {}, const QByteArray& type = {},
                     const QList<QPair<QByteArray, QByteArray>>& extra = {}) {
        send_response(socket, status, content, type, close, extra);
        if (close) buffers_.remove(socket);
    };
    const QByteArray route = path.left(path.indexOf('?') < 0 ? path.size() : path.indexOf('?'));
    if (route != "/mcp" && route != "/") return reply(404);
    if (!origin_allowed(headers.value("origin"))) return reply(403);
    // bez strumienia SSE (GET) i bez sesji (DELETE) - dozwolone przez specyfikacje: 405
    if (method != "POST") return reply(405, {}, {}, {{"Allow", "POST"}});
    busy_.insert(socket);
    const QPointer<QTcpSocket> guard(socket);
    auto synchronous = std::make_shared<bool>(true);
    dispatcher_->handle_body_async(body, [this, guard, close, synchronous](const QByteArray& response, bool parse_error) {
        // polaczenie zerwane albo serwer zatrzymany w trakcie - odpowiedz nie ma dokad isc
        if (!guard || !buffers_.contains(guard)) return;
        busy_.remove(guard);
        if (parse_error)
            send_response(guard, 400, response, "application/json", close);
        else if (response.isEmpty())
            send_response(guard, 202, {}, {}, close);  // same powiadomienia
        else
            send_response(guard, 200, response, "application/json", close);
        if (close)
            buffers_.remove(guard);
        else if (!*synchronous)
            process_buffer(guard);  // zadania, ktore przyszly w trakcie (odpowiedz natychmiastowa - petla wyzej)
    });
    *synchronous = false;
}

void McpServer::send_response(QTcpSocket* socket, int status, const QByteArray& body, const QByteArray& content_type,
                              bool close, const QList<QPair<QByteArray, QByteArray>>& extra_headers) {
    QByteArray head = "HTTP/1.1 " + QByteArray::number(status) + " " + status_text(status) + "\r\n";
    if (!content_type.isEmpty()) head += "Content-Type: " + content_type + "\r\n";
    head += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    for (const auto& [name, value] : extra_headers) head += name + ": " + value + "\r\n";
    head += close ? "Connection: close\r\n" : "Connection: keep-alive\r\n";
    head += "\r\n";
    socket->write(head + body);
    if (close) socket->disconnectFromHost();
}

}  // namespace pwm::gui
