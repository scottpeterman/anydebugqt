// src/filewatch.cpp
#include "filewatch.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <utility>

namespace {

QString folderOf(const QString &path) { return QFileInfo(path).absolutePath(); }

}  // namespace

FileWatch::FileWatch(QObject *parent) : QObject(parent) {
    watcher_ = new QFileSystemWatcher(this);
    settle_.setSingleShot(true);
    settle_.setInterval(150);
    connect(&settle_, &QTimer::timeout, this, &FileWatch::settle);
    connect(watcher_, &QFileSystemWatcher::fileChanged, this, &FileWatch::schedule);
    connect(watcher_, &QFileSystemWatcher::directoryChanged, this, [this](const QString &dir) {
        // Which of ours changed isn't said: check each one in that folder.
        const QString d = QDir::cleanPath(dir);
        for (auto it = files_.cbegin(); it != files_.cend(); ++it)
            if (folderOf(it.key()) == d) schedule(it.key());
    });
}

FileWatch::State FileWatch::probe(const QString &path) {
    State s;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        // Unreadable but present (a permissions change) is not "deleted".
        s.exists = QFileInfo::exists(path);
        return s;
    }
    s.exists = true;
    QCryptographicHash h(QCryptographicHash::Sha1);
    h.addData(&f);
    s.hash = h.result();
    return s;
}

void FileWatch::watch(const QString &path) {
    if (files_.contains(path)) return;
    files_.insert(path, probe(path));
    if (QFileInfo::exists(path)) watcher_->addPath(path);
    addDir(folderOf(path));
}

void FileWatch::unwatch(const QString &path) {
    if (!files_.remove(path)) return;
    pending_.remove(path);
    if (watcher_->files().contains(path)) watcher_->removePath(path);
    removeDir(folderOf(path));
}

void FileWatch::addDir(const QString &dir) {
    if (dirs_[dir]++ == 0 && QFileInfo(dir).isDir()) watcher_->addPath(dir);
}

void FileWatch::removeDir(const QString &dir) {
    auto it = dirs_.find(dir);
    if (it == dirs_.end()) return;
    if (--*it > 0) return;
    dirs_.erase(it);
    if (watcher_->directories().contains(dir)) watcher_->removePath(dir);
}

void FileWatch::noteSaved(const QString &path) {
    if (!files_.contains(path)) return;
    accept(path);
    // A save to a deleted file recreates it, and its watch with it.
    if (QFileInfo::exists(path) && !watcher_->files().contains(path)) watcher_->addPath(path);
}

void FileWatch::accept(const QString &path) {
    auto it = files_.find(path);
    if (it != files_.end()) *it = probe(path);
}

void FileWatch::recheckAll() {
    for (auto it = files_.cbegin(); it != files_.cend(); ++it) pending_.insert(it.key());
    settle();
}

void FileWatch::schedule(const QString &path) {
    if (!files_.contains(path)) return;
    pending_.insert(path);
    settle_.start();
}

void FileWatch::settle() {
    settle_.stop();
    const QSet<QString> now = std::exchange(pending_, {});
    for (const QString &p : now) check(p);
}

void FileWatch::check(const QString &path) {
    auto it = files_.find(path);
    if (it == files_.end()) return;  // closed or renamed while events settled
    const State now = probe(path);
    // The watch is gone after a replace or a delete; put it back if there is
    // a file to watch again.
    if (now.exists && !watcher_->files().contains(path)) watcher_->addPath(path);
    // And the folder's, if the folder itself was replaced.
    const QString dir = folderOf(path);
    if (QFileInfo(dir).isDir() && !watcher_->directories().contains(dir)) watcher_->addPath(dir);

    const State was = *it;
    *it = now;
    if (!now.exists) {
        if (was.exists) Q_EMIT removed(path);
        return;
    }
    // Unreadable: nothing to compare and nothing to reload.
    if (now.hash.isEmpty()) return;
    if (!was.exists || now.hash != was.hash) Q_EMIT changed(path);
}
