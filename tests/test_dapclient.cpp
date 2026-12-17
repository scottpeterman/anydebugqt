// tests/test_dapclient.cpp
//
// Framing on its own, then the client against a scripted fake adapter on a
// local QTcpServer: responses matched by request_seq whatever order they come
// in, events delivered, reverse requests refused, pending callbacks failed
// when the connection drops.
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <memory>

#include "dapclient.h"
#include "testutil.h"

namespace {

QByteArray framed(const QByteArray &json) {
    return "Content-Length: " + QByteArray::number(json.size()) + "\r\n\r\n" + json;
}

// A fake adapter: accepts one connection, collects the requests it is sent,
// and writes whatever the test tells it to.
struct FakeAdapter {
    QTcpServer server;
    QTcpSocket *peer = nullptr;
    QByteArray buf;
    QVector<QJsonObject> received;

    FakeAdapter() {
        server.listen(QHostAddress::LocalHost, 0);
        QObject::connect(&server, &QTcpServer::newConnection, [this] {
            peer = server.nextPendingConnection();
            QObject::connect(peer, &QTcpSocket::readyRead, [this] {
                buf += peer->readAll();
                QByteArray body;
                QString err;
                while (DapClient::takeMessage(buf, &body, &err))
                    received.push_back(QJsonDocument::fromJson(body).object());
            });
        });
    }
    void send(const QJsonObject &o) {
        peer->write(DapClient::frame(o));
        peer->flush();
    }
    void respond(int requestSeq, const QString &cmd, bool ok, const QJsonObject &body = {}) {
        send(QJsonObject{{"seq", 1000 + requestSeq},
                         {"type", "response"},
                         {"request_seq", requestSeq},
                         {"command", cmd},
                         {"success", ok},
                         {"body", body}});
    }
};

}  // namespace

TEST(take_message_needs_the_whole_header_and_body) {
    QByteArray buf = "Content-Length: 7\r\n";
    QByteArray body;
    QString err;
    CHECK(!DapClient::takeMessage(buf, &body, &err));
    CHECK(err.isEmpty());
    buf += "\r\n{\"a\":";
    CHECK(!DapClient::takeMessage(buf, &body, &err));
    CHECK(err.isEmpty());
    buf += "1}";
    CHECK(DapClient::takeMessage(buf, &body, &err));
    CHECK_EQ(body.toStdString(), std::string("{\"a\":1}"));
    CHECK(buf.isEmpty());
}

TEST(take_message_splits_two_messages_in_one_read) {
    QByteArray buf = framed("{\"n\":1}") + framed("{\"n\":22}") + "Content-Len";
    QByteArray body;
    QString err;
    CHECK(DapClient::takeMessage(buf, &body, &err));
    CHECK_EQ(body.toStdString(), std::string("{\"n\":1}"));
    CHECK(DapClient::takeMessage(buf, &body, &err));
    CHECK_EQ(body.toStdString(), std::string("{\"n\":22}"));
    CHECK(!DapClient::takeMessage(buf, &body, &err));
    CHECK_EQ(buf.toStdString(), std::string("Content-Len"));
}

TEST(content_length_counts_bytes_not_characters) {
    // "é" is two bytes in UTF-8. A client that counted QString characters
    // would cut the body one byte short and lose the stream from there.
    const QByteArray json = QStringLiteral("{\"s\":\"caf\u00e9\"}").toUtf8();
    QByteArray buf = framed(json);
    QByteArray body;
    QString err;
    CHECK(DapClient::takeMessage(buf, &body, &err));
    CHECK_EQ(body.size(), json.size());
    CHECK(DapClient::frame(QJsonDocument::fromJson(json).object()).startsWith(
        "Content-Length: " + QByteArray::number(json.size())));
}

TEST(take_message_tolerates_other_headers_and_case) {
    QByteArray buf = "Content-Type: application/json\r\ncontent-length: 2\r\n\r\n{}";
    QByteArray body;
    QString err;
    CHECK(DapClient::takeMessage(buf, &body, &err));
    CHECK_EQ(body.toStdString(), std::string("{}"));
}

TEST(take_message_reports_a_missing_length) {
    QByteArray buf = "X-Nothing: 1\r\n\r\n{}";
    QByteArray body;
    QString err;
    CHECK(!DapClient::takeMessage(buf, &body, &err));
    CHECK(!err.isEmpty());
}

TEST(responses_are_matched_by_request_seq_not_order) {
    FakeAdapter fake;
    DapClient client;
    bool up = false;
    QObject::connect(&client, &DapClient::connected, [&] { up = true; });
    client.connectToAdapter("127.0.0.1", fake.server.serverPort());
    CHECK(waitFor([&] { return up && fake.peer; }, 5000));

    QString first, second;
    const int a = client.request("attach", QJsonObject{{"x", 1}},
                                 [&](const QJsonObject &r) { first = r.value("command").toString(); });
    const int b = client.request("configurationDone", {},
                                 [&](const QJsonObject &r) { second = r.value("command").toString(); });
    CHECK(waitFor([&] { return fake.received.size() == 2; }, 5000));
    // Every request carries an arguments object, even an empty one.
    CHECK(fake.received[1].contains("arguments"));

    // debugpy's order: the later request is answered first.
    fake.respond(b, "configurationDone", true);
    CHECK(waitFor([&] { return !second.isEmpty(); }, 5000));
    CHECK(first.isEmpty());
    fake.respond(a, "attach", true);
    CHECK(waitFor([&] { return !first.isEmpty(); }, 5000));
    CHECK_EQ(first.toStdString(), std::string("attach"));
    CHECK_EQ(client.pendingCount(), 0);
}

TEST(events_arrive_and_reverse_requests_are_refused) {
    FakeAdapter fake;
    DapClient client;
    QString gotEvent;
    QJsonObject gotBody;
    QObject::connect(&client, &DapClient::eventReceived, [&](const QString &e, const QJsonObject &b) {
        gotEvent = e;
        gotBody = b;
    });
    client.connectToAdapter("127.0.0.1", fake.server.serverPort());
    CHECK(waitFor([&] { return client.isConnected() && fake.peer; }, 5000));

    fake.send(QJsonObject{{"seq", 1}, {"type", "event"}, {"event", "stopped"},
                          {"body", QJsonObject{{"threadId", 7}}}});
    CHECK(waitFor([&] { return !gotEvent.isEmpty(); }, 5000));
    CHECK_EQ(gotEvent.toStdString(), std::string("stopped"));
    CHECK_EQ(gotBody.value("threadId").toInt(), 7);

    fake.send(QJsonObject{{"seq", 2}, {"type", "request"}, {"command", "runInTerminal"},
                          {"arguments", QJsonObject{}}});
    CHECK(waitFor([&] { return !fake.received.isEmpty(); }, 5000));
    const QJsonObject reply = fake.received.first();
    CHECK_EQ(reply.value("type").toString().toStdString(), std::string("response"));
    CHECK_EQ(reply.value("request_seq").toInt(), 2);
    CHECK(!reply.value("success").toBool());
}

TEST(a_dropped_connection_fails_every_pending_request) {
    auto fake = std::make_unique<FakeAdapter>();
    DapClient client;
    client.connectToAdapter("127.0.0.1", fake->server.serverPort());
    CHECK(waitFor([&] { return client.isConnected() && fake->peer; }, 5000));
    int failed = 0;
    for (int i = 0; i < 3; ++i)
        client.request("threads", {}, [&](const QJsonObject &r) {
            if (!r.value("success").toBool()) ++failed;
        });
    CHECK(waitFor([&] { return fake->received.size() == 3; }, 5000));
    fake->peer->abort();
    CHECK(waitFor([&] { return failed == 3; }, 5000));
    CHECK_EQ(client.pendingCount(), 0);
}

TEST(a_request_while_disconnected_fails_at_once) {
    DapClient client;
    bool called = false, ok = true;
    client.request("threads", {}, [&](const QJsonObject &r) {
        called = true;
        ok = r.value("success").toBool();
    });
    CHECK(called);
    CHECK(!ok);
}
