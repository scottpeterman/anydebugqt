// src/runinstance.cpp
#include "runinstance.h"

#include "terminaltab.h"

RunInstance::RunInstance(const QString &key, const QString &title, QObject *parent)
    : QObject(parent), key_(key), title_(title) {}

RunInstance::~RunInstance() {
    // The engines are children and go with this object; their processes are
    // ended by their own destructors. Nothing is reported on the way out.
    if (debug_) debug_->disconnect(this);
    if (run_) run_->disconnect(this);
}

void RunInstance::prepare(Mode m) {
    if (isActive()) return;
    mode_ = m;
    if (m == Mode::Debug && !debug_) {
        debug_ = new DebugSession(this);
        connect(debug_, &DebugSession::stateChanged, this, &RunInstance::stateChanged);
        connect(debug_, &DebugSession::output, this, &RunInstance::output);
        connect(debug_, &DebugSession::errorOccurred, this, &RunInstance::errorOccurred);
        connect(debug_, &DebugSession::terminated, this, &RunInstance::terminated);
    } else if (m == Mode::Run && !run_) {
        run_ = new RunProcess(this);
        connect(run_, &RunProcess::stateChanged, this, &RunInstance::stateChanged);
        connect(run_, &RunProcess::output, this, &RunInstance::output);
        connect(run_, &RunProcess::errorOccurred, this, &RunInstance::errorOccurred);
        connect(run_, &RunProcess::terminated, this, &RunInstance::terminated);
    }
}

bool RunInstance::startModule(const QString &module, const QStringList &args,
                              const QString &cwd) {
    script_.clear();
    module_ = module;
    stopRequested = false;
    frames.clear();
    selectedFrame = 0;
    if (mode_ == Mode::Debug) return debug_ && debug_->startModule(module, args, cwd);
    return run_ && run_->startModule(module, args, cwd);
}

bool RunInstance::start(const QString &script, const QStringList &args, const QString &cwd) {
    script_ = script;
    module_.clear();
    stopRequested = false;
    frames.clear();
    selectedFrame = 0;
    if (mode_ == Mode::Debug) return debug_ && debug_->start(script, args, cwd);
    return run_ && run_->start(script, args, cwd);
}

void RunInstance::stop() {
    if (!isActive()) return;
    stopRequested = true;
    if (mode_ == Mode::Debug) {
        if (debug_) debug_->stop();
    } else if (run_) {
        run_->stop();
    }
}

DebugSession::State RunInstance::state() const {
    if (mode_ == Mode::Debug) return debug_ ? debug_->state() : DebugSession::State::Idle;
    return run_ ? run_->state() : DebugSession::State::Idle;
}
