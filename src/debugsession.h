// src/debugsession.h
//
// One debug run of one Python script under debugpy: the process, the DAP
// handshake, and the protocol state that the UI needs (where it stopped, what
// the variables are). The UI never sees a JSON object.
//
// THE HANDSHAKE debugpy actually wants, confirmed against debugpy 1.8:
//
//   initialize            -> response
//   attach {non-empty}    -> (no response yet)
//                         <- event initialized
//   setBreakpoints xN     -> responses
//   setExceptionBreakpoints
//   configurationDone     -> response
//                         <- response to attach, at last
//
// An attach with an empty arguments object is rejected outright
// ("AttachRequest.__init__() missing ... 'arguments'"), and waiting for the
// attach response before sending breakpoints never ends.
//
// The debuggee is started as `python -m debugpy --listen 127.0.0.1:PORT
// --wait-for-client script`, so its stdout and stderr belong to our QProcess
// and come out of output(), not out of DAP output events.
#pragma once

#include <QHash>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringDecoder>
#include <QStringList>
#include <QTimer>
#include <QVector>
#include <functional>

#include "dapclient.h"

class DebugSession : public QObject {
    Q_OBJECT

public:
    enum class State {
        Idle,      // nothing running
        Starting,  // process launched, handshake in progress
        Running,   // debuggee running
        Stopped,   // paused at a breakpoint, step or exception
    };
    Q_ENUM(State)

    struct StackFrame {
        int id = 0;
        QString name;
        QString path;  // empty for frames with no source on disk
        int line = 0;  // 1-based
        int column = 0;
    };
    struct Variable {
        QString name;
        QString value;
        QString type;
        QString evaluateName;
        int ref = 0;  // > 0 when it has children
    };
    struct EvalResult {
        bool ok = false;
        QString result;  // the value, or the error message when !ok
        QString type;
        int ref = 0;
    };
    // One per requested line, in the order requested.
    struct BreakpointResult {
        bool verified = false;
        int line = 0;  // where the adapter actually put it; may differ
        QString message;
    };

    explicit DebugSession(QObject *parent = nullptr);
    ~DebugSession() override;

    // Interpreter to run. Needs debugpy importable. Default "python3", or
    // "python" on Windows.
    void setPython(const QString &python);
    QString python() const { return python_; }

    // Exception breakpoint filters debugpy offers: "raised", "uncaught",
    // "userUnhandled". Default {"uncaught"}.
    void setExceptionFilters(const QStringList &filters);

    // When set, debugpy is started with --log-to DIR and writes its own logs
    // there (one file per debugpy process: the debuggee, the adapter). For a
    // run that fails in the handshake, these say whether debugpy saw the
    // connection at all.
    void setDebugpyLogDir(const QString &dir) { debugpyLogDir_ = dir; }

    // Starts the run. Returns false (and emits errorOccurred) when it cannot
    // even launch; later failures arrive as errorOccurred + terminated.
    bool start(const QString &script, const QStringList &args = {},
               const QString &workingDir = QString());
    // Ends the run: DAP disconnect with terminateDebuggee, then a kill if the
    // process has not gone within two seconds.
    void stop();

    State state() const { return state_; }
    bool isActive() const { return state_ != State::Idle; }
    int stoppedThread() const { return thread_; }

    // Lines are 1-based. Stored either way and sent now if the adapter is
    // configured, so breakpoints set before start() are sent at the handshake.
    void setBreakpoints(const QString &path, const QVector<int> &lines);
    QHash<QString, QVector<int>> breakpoints() const { return breakpoints_; }

    // Only meaningful while Stopped. Each is a no-op otherwise.
    void resume();
    void stepOver();
    void stepInto();
    void stepOut();
    // Only meaningful while Running.
    void pause();

    void scopes(int frameId, std::function<void(QVector<Variable>)> done);
    void variables(int ref, std::function<void(QVector<Variable>)> done);
    // context: "watch", "repl" or "hover".
    void evaluate(const QString &expression, int frameId, const QString &context,
                  std::function<void(EvalResult)> done);

    DapClient *client() { return &client_; }

    // A path as both sides compare it: absolute, symlinks resolved.
    static QString normalizePath(const QString &path);

Q_SIGNALS:
    void stateChanged(DebugSession::State state);
    void stopped(const QString &reason, const QString &description,
                 const QVector<DebugSession::StackFrame> &frames);
    void resumed();
    // `killed`: the process did not exit on its own; anydebugqt killed it
    // (Stop, or cleanup after a failed handshake). exitCode is then the
    // signal number on Unix and means nothing about the script.
    void terminated(int exitCode, bool killed);
    // Debuggee stdout/stderr, and debugpy's own console messages.
    void output(const QString &text, bool isError);
    void errorOccurred(const QString &message);
    void breakpointsUpdated(const QString &path, const QVector<int> &requested,
                            const QVector<DebugSession::BreakpointResult> &results);

private:
    void setState(State s);
    void tryConnect();
    void onConnected();
    void onEvent(const QString &event, const QJsonObject &body);
    void onProcessFinished(int exitCode, QProcess::ExitStatus status);
    void sendBreakpoints(const QString &path);
    void stepCommand(const QString &command);
    void finish();

    DapClient client_;
    QProcess process_;
    QTimer connectTimer_;
    QTimer killTimer_;
    QStringDecoder outDecoder_{QStringDecoder::Utf8};
    QStringDecoder errDecoder_{QStringDecoder::Utf8};
    QString python_;
    QStringList exceptionFilters_{"uncaught"};
    QHash<QString, QVector<int>> breakpoints_;
    State state_ = State::Idle;
    quint16 port_ = 0;
    int connectAttempts_ = 0;
    bool configured_ = false;  // configurationDone sent
    bool finishing_ = false;
    int thread_ = 0;           // thread of the last stop
    QVector<int> threads_;     // live threads, for pause()
    int exitCode_ = 0;
    QString stderrTail_;       // last bit of stderr, for launch failures
    QString debugpyLogDir_;
    bool killed_ = false;
};

Q_DECLARE_METATYPE(DebugSession::StackFrame)
