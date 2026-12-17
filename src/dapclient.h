// src/dapclient.h
//
// The wire half of the Debug Adapter Protocol: a TCP socket, Content-Length
// framing, and a seq -> callback map. It knows nothing about Python, threads
// or breakpoints; DebugSession is where the protocol's meaning lives.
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

    explicit DapClient(QObject *parent = nullptr);
    ~DapClient() override;

    void connectToAdapter(const QString &host, quint16 port);
    void disconnectFromAdapter();
    bool isConnected() const;

    // Returns the seq used. `arguments` is ALWAYS sent, even when empty:
    // debugpy rejects an attach whose arguments key is missing.
    int request(const QString &command, const QJsonObject &arguments = {},
                Callback callback = {});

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

    struct Pending {
        QString command;
        Callback callback;
    };

    QTcpSocket socket_;
    QByteArray buffer_;
    int nextSeq_ = 1;
    QString lastError_;
    QHash<int, Pending> pending_;
};
