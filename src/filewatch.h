// src/filewatch.h
//
// Watches the files open in editor tabs and says when one has changed or gone
// on disk, so a tab never holds old text after a `git pull` or `git checkout`
// and Save never writes it back over the new file.
//
// CONTENT, NOT TIMESTAMPS. Each file's bytes are hashed when it is watched and
// after every save of ours. A change event whose file still hashes the same is
// dropped: that is our own save coming back, a `touch`, or a checkout that
// rewrote the file with what it already held. mtime alone would report all of
// those, and on some filesystems misses a write within the same second.
//
// THE FOLDER TOO. A tool that replaces a file (git, most editors' safe save)
// unlinks it and writes a new one, and an inotify watch dies with the old
// inode: QFileSystemWatcher drops the path. Each file's folder is watched as
// well, so the new file is noticed and watched again, and a file deleted and
// later recreated (switching to a branch that has it) is reported as changed.
//
// Events are gathered for a short while before anything is checked, because
// one checkout or one safe save is several events for the same file.
// recheckAll() is for when the app comes back to the front, as PyCharm syncs
// on activation: it catches anything the OS didn't report (a network share, a
// watch limit reached).
#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>

class QFileSystemWatcher;

class FileWatch : public QObject {
    Q_OBJECT

public:
    explicit FileWatch(QObject *parent = nullptr);

    // Paths are used as given; the window passes the normalized key its tabs
    // are filed under. Watching a path twice is harmless.
    void watch(const QString &path);
    void unwatch(const QString &path);
    bool isWatched(const QString &path) const { return files_.contains(path); }
    QStringList watchedFiles() const { return files_.keys(); }

    // After we wrote the file: what is on disk now is known, not news.
    void noteSaved(const QString &path);
    // The file as it stands on disk becomes the known version without a
    // signal. Not needed after a reload: the hash was taken before changed()
    // was sent.
    void accept(const QString &path);

    // Check every watched file now, not waiting for an event.
    void recheckAll();
    // How long events are gathered before checking. Tests shorten it.
    void setSettleMs(int ms) { settle_.setInterval(ms); }

Q_SIGNALS:
    // The file's content differs from the last known version, or a file that
    // was gone is back.
    void changed(const QString &path);
    // The file no longer exists.
    void removed(const QString &path);

private:
    struct State {
        bool exists = false;
        QByteArray hash;
    };
    static State probe(const QString &path);
    void schedule(const QString &path);
    void settle();
    void check(const QString &path);
    void addDir(const QString &dir);
    void removeDir(const QString &dir);

    QFileSystemWatcher *watcher_ = nullptr;
    QHash<QString, State> files_;
    QHash<QString, int> dirs_;  // folder -> watched files in it
    QSet<QString> pending_;
    QTimer settle_;
};
