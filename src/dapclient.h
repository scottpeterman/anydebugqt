// src/dapclient.h
//
// The wire half of the Debug Adapter Protocol: a transport, Content-Length
// framing, and a seq -> callback map. It knows nothing about Python, threads
// or breakpoints; DebugSession is where the protocol's meaning lives.
//
// TWO TRANSPORTS. useDevice() takes any QIODevice -- in practice a QProcess
// running `python -m debugpy.adapter`, spoken to over its stdin and stdout,
// which is what DebugSession uses and how VS Code runs debugpy.
// connectToAdapter() is TCP, kept for attaching to a debugpy that is already
// listening somewhere (and for the fake-adapter tests).
//
// WHY NOT TCP FOR LOCAL RUNS: on a managed Mac the app's socket to
// 127.0.0.1 was answered and closed by something that was not debugpy --
// debugpy's own log directory stayed empty -- while the same handshake from
// a terminal Python worked. Pipes to a child process leave nothing to
// intercept, and no port to poll while Python starts.
//
// RESPONSES ARE MATCHED BY request_seq, NOT BY ORDER. debugpy answers `attach`
// only after `configurationDone`, two requests later, so anything that assumes
// the next response belongs to the last request deadlocks on the first launch.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTcpSocket>
#include <functional>

class DapClient : public QObject {
    Q_OBJECT

public:
    // Called with the whole response message: success, message, body.
    using Callback = std::function<void(const QJsonObject &response)>;
    // Answers a reverse request (one the ADAPTER sends, such as runInTerminal)
    // at once. Return true with the response body filled in, or false with a
    // message saying why not.
    using ReverseHandler =
        std::function<bool(const QJsonObject &arguments, QJsonObject *body, QString *message)>;

    explicit DapClient(QObject *parent = nullptr);
    ~DapClient() override;

    void connectToAdapter(const QString &host, quint16 port);
    // Read from `device` (its current read channel) and write to it. The
    // caller owns it, and calls deviceClosed() when the peer is gone -- for a
    // QProcess, when it finishes. Nothing is emitted here: the device is
    // usable at once, so the caller can send initialize straight away.
    void useDevice(QIODevice *device);
    void deviceClosed(const QString &why);
    void disconnectFromAdapter();
    bool isConnected() const;

    // Returns the seq used. `arguments` is ALWAYS sent, even when empty:
    // debugpy rejects an attach whose arguments key is missing.
    int request(const QString &command, const QJsonObject &arguments = {},
                Callback callback = {});

    // Who answers the reverse request `command`. Without a handler (or with
    // an empty one) the request is refused, as every reverse request was
    // before: an adapter waiting on an answer must get one either way.
    void setReverseHandler(const QString &command, ReverseHandler handler);

    // Requests still waiting for a response. Cleared, with each callback
    // called with success=false, when the connection drops.
    int pendingCount() const { return static_cast<int>(pending_.size()); }

    // Why the last connection ended, as the socket put it ("The remote host
    // closed the connection", "Connection reset by peer"). Kept past the
    // disconnect, because the callbacks failed by it run after it.
    QString lastError() const { return lastError_; }

    // One message off the front of `buffer`, framing removed. Returns false and
    // leaves the buffer alone when it does not yet hold a whole message; sets
    // *error and returns false when the header is unusable. Static and public
    // so the framing can be tested without a socket.
    static bool takeMessage(QByteArray &buffer, QByteArray *body, QString *error);
    static QByteArray frame(const QJsonObject &message);

Q_SIGNALS:
    void connected();
    void disconnected();
    void connectFailed(const QString &reason);
    void eventReceived(const QString &event, const QJsonObject &body);
    void protocolError(const QString &message);
    // Every message both ways, for a protocol log. Off unless connected to.
    void traffic(bool outgoing, const QByteArray &json);

private:
    void onReadyRead();
    void onDisconnected();
    void handleMessage(const QJsonObject &msg);
    void failAllPending(const QString &why);

    QHash<QString, ReverseHandler> reverse_;

    struct Pending {
        QString command;
        Callback callback;
    };

    QTcpSocket socket_;
    QIODevice *device_ = nullptr;  // set by useDevice(); else the socket is used
    QMetaObject::Connection deviceRead_;
    bool closing_ = false;  // deviceClosed() drains via onReadyRead(); no re-entry
    QByteArray buffer_;
    int nextSeq_ = 1;
    QString lastError_;
    QHash<int, Pending> pending_;
};
