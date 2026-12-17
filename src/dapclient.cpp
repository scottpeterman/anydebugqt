// src/dapclient.cpp
#include "dapclient.h"

#include <QJsonDocument>
#include <QJsonParseError>

DapClient::DapClient(QObject *parent) : QObject(parent) {
    connect(&socket_, &QTcpSocket::connected, this, &DapClient::connected);
    connect(&socket_, &QTcpSocket::readyRead, this, &DapClient::onReadyRead);
    connect(&socket_, &QTcpSocket::disconnected, this, &DapClient::onDisconnected);
    connect(&socket_, &QAbstractSocket::errorOccurred, this,
            [this](QAbstractSocket::SocketError) {
                // A refused connect is routine while debugpy is still starting;
                // the session retries. Only report errors on a live connection
                // through disconnected().
                if (socket_.state() != QAbstractSocket::ConnectedState)
                    Q_EMIT connectFailed(socket_.errorString());
            });
}

DapClient::~DapClient() {
    // Callbacks may capture objects that are being destroyed alongside this
    // one; do not run them from a destructor.
    pending_.clear();
    socket_.disconnect(this);
    socket_.abort();
}

void DapClient::connectToAdapter(const QString &host, quint16 port) {
    if (device_) deviceClosed(QStringLiteral("switched to TCP"));
    buffer_.clear();
    lastError_.clear();
    socket_.abort();
    socket_.connectToHost(host, port);
}

void DapClient::useDevice(QIODevice *device) {
    socket_.abort();
    disconnect(deviceRead_);
    buffer_.clear();
    lastError_.clear();
    device_ = device;
    deviceRead_ = connect(device_, &QIODevice::readyRead, this, &DapClient::onReadyRead);
}

void DapClient::deviceClosed(const QString &why) {
    if (!device_ || closing_) return;
    closing_ = true;
    disconnect(deviceRead_);
    // Whatever is still buffered was sent before the close: the last events
    // (exited, terminated) and the disconnect response arrive exactly then.
    onReadyRead();
    device_ = nullptr;
    lastError_ = why;
    failAllPending("disconnected: " + why);
    buffer_.clear();
    closing_ = false;
    Q_EMIT disconnected();
}

void DapClient::disconnectFromAdapter() {
    if (device_) {
        deviceClosed(QStringLiteral("closed by anydebugqt"));
        return;
    }
    if (socket_.state() == QAbstractSocket::UnconnectedState) return;
    socket_.disconnectFromHost();
}

bool DapClient::isConnected() const {
    if (device_) return true;
    return socket_.state() == QAbstractSocket::ConnectedState;
}

QByteArray DapClient::frame(const QJsonObject &message) {
    const QByteArray body = QJsonDocument(message).toJson(QJsonDocument::Compact);
    return "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body;
}

int DapClient::request(const QString &command, const QJsonObject &arguments,
                       Callback callback) {
    const int seq = nextSeq_++;
    QJsonObject msg{{"seq", seq},
                    {"type", "request"},
                    {"command", command},
                    {"arguments", arguments}};
    if (!isConnected()) {
        if (callback)
            callback(QJsonObject{{"success", false},
                                 {"command", command},
                                 {"message", "not connected"}});
        return seq;
    }
    pending_.insert(seq, Pending{command, std::move(callback)});
    const QByteArray framed = frame(msg);
    Q_EMIT traffic(true, QJsonDocument(msg).toJson(QJsonDocument::Compact));
    if (device_) device_->write(framed);
    else socket_.write(framed);
    return seq;
}

// Headers are "Name: value\r\n" lines ended by a blank line. DAP defines only
// Content-Length, but a header block may legally carry others, so each line is
// parsed rather than assuming the block is exactly one line.
bool DapClient::takeMessage(QByteArray &buffer, QByteArray *body, QString *error) {
    if (error) error->clear();
    const int headerEnd = buffer.indexOf("\r\n\r\n");
    if (headerEnd < 0) {
        // A header block this long with no terminator is not a slow adapter,
        // it is not DAP at all.
        if (buffer.size() > 8192 && error) *error = "no header terminator in 8KB";
        return false;
    }
    qint64 length = -1;
    const QList<QByteArray> lines = buffer.left(headerEnd).split('\n');
    for (QByteArray line : lines) {
        line = line.trimmed();
        if (line.isEmpty()) continue;
        const int colon = line.indexOf(':');
        if (colon < 0) continue;
        if (line.left(colon).trimmed().toLower() == "content-length") {
            bool ok = false;
            length = line.mid(colon + 1).trimmed().toLongLong(&ok);
            if (!ok || length < 0) length = -1;
        }
    }
    if (length < 0) {
        if (error) *error = "missing or bad Content-Length";
        return false;
    }
    const qint64 start = headerEnd + 4;
    if (buffer.size() - start < length) return false;  // body not all here yet
    *body = buffer.mid(start, length);
    buffer.remove(0, start + length);
    return true;
}

void DapClient::onReadyRead() {
    buffer_.append(device_ ? device_->readAll() : socket_.readAll());
    for (;;) {
        QByteArray body;
        QString err;
        if (!takeMessage(buffer_, &body, &err)) {
            if (!err.isEmpty()) {
                Q_EMIT protocolError(err);
                // The stream is unrecoverable once framing is lost.
                buffer_.clear();
                if (device_) {
                    if (!closing_) deviceClosed(QStringLiteral("protocol error: ") + err);
                    return;
                }
                socket_.abort();
            }
            return;
        }
        QJsonParseError pe;
        const QJsonDocument doc = QJsonDocument::fromJson(body, &pe);
        if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
            Q_EMIT protocolError("bad JSON body: " + pe.errorString());
            continue;
        }
        Q_EMIT traffic(false, body);
        handleMessage(doc.object());
    }
}

void DapClient::handleMessage(const QJsonObject &msg) {
    const QString type = msg.value("type").toString();
    if (type == "response") {
        const int seq = msg.value("request_seq").toInt();
        auto it = pending_.find(seq);
        if (it == pending_.end()) return;  // answered after a timeout or a drop
        Pending p = std::move(it.value());
        pending_.erase(it);
        if (p.callback) p.callback(msg);
    } else if (type == "event") {
        Q_EMIT eventReceived(msg.value("event").toString(), msg.value("body").toObject());
    } else if (type == "request") {
        // Reverse requests: runInTerminal, startDebugging. Answered by a
        // registered handler, or refused.
        const QString command = msg.value("command").toString();
        QJsonObject body;
        QString message = QStringLiteral("not supported by anydebugqt");
        bool ok = false;
        if (const ReverseHandler h = reverse_.value(command)) {
            message.clear();
            ok = h(msg.value("arguments").toObject(), &body, &message);
        }
        QJsonObject reply{{"seq", nextSeq_++},
                          {"type", "response"},
                          {"request_seq", msg.value("seq").toInt()},
                          {"command", command},
                          {"success", ok}};
        if (ok) reply.insert("body", body);
        else reply.insert("message", message);
        Q_EMIT traffic(true, QJsonDocument(reply).toJson(QJsonDocument::Compact));
        if (device_) device_->write(frame(reply));
        else socket_.write(frame(reply));
    }
}

void DapClient::setReverseHandler(const QString &command, ReverseHandler handler) {
    if (handler) reverse_.insert(command, std::move(handler));
    else reverse_.remove(command);
}

void DapClient::failAllPending(const QString &why) {
    // Moved out first: a callback may issue a request, which would otherwise
    // insert into the hash being iterated.
    QHash<int, Pending> dead;
    dead.swap(pending_);
    for (auto it = dead.begin(); it != dead.end(); ++it) {
        if (it->callback)
            it->callback(QJsonObject{{"success", false},
                                     {"command", it->command},
                                     {"message", why}});
    }
}

void DapClient::onDisconnected() {
    // QAbstractSocket::errorString() says "Unknown error" for a clean close by
    // the peer; the error CODE says which it was.
    lastError_ = socket_.error() == QAbstractSocket::RemoteHostClosedError
                     ? QStringLiteral("the adapter closed the connection")
                     : socket_.errorString();
    failAllPending("disconnected: " + lastError_);
    buffer_.clear();
    Q_EMIT disconnected();
}
