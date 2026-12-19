// src/projecttree.h
//
// The Project tool window: the project folder's files and folders, folders
// first, in natural order, with an exclusion list from project.json.
//
// ADAPTED FROM anyfileqt's app/navpane.{h,cpp} (same author, GPLv3), copied
// rather than linked because anyfileqt is an application, not a library. What
// is kept is the hard part:
//
//   - Listing off the UI thread, in two passes: the names at once, then one
//     level of look-ahead so a folder with nothing visible in it loses its
//     arrow. A slow folder (a network mount, a macOS privacy prompt) shows one
//     "Loading..." row instead of freezing the window.
//   - Results delivered through the application object and a QPointer, so a
//     listing that finishes after the tree is gone does nothing.
//   - Expanded folders watched with QFileSystemWatcher, and changes merged
//     into the existing rows without collapsing anything.
//   - revealPath(): expand down to a path and select it. The window calls it
//     whenever the active tab changes, as PyCharm's "Always Select Opened
//     File" does.
//
// What changed: files as well as folders; one root, the project, instead of
// Quick access and volumes; an exclusion list; hidden files shown (a project's
// .env or .gitignore is worth seeing) with the exclusions doing the hiding;
// a context menu for opening, debugging and simple file operations; no drag
// and drop.
#pragma once

#include <QSet>
#include <QStringList>
#include <QTreeWidget>
#include <QVector>

class QFileSystemWatcher;

class ProjectTree : public QTreeWidget {
    Q_OBJECT
public:
    explicit ProjectTree(QWidget *parent = nullptr);

    // Shows `root` with `exclude` (names or wildcards, matched against each
    // entry's name). Folders in `expanded` are opened again as they are
    // listed. An empty root clears the tree.
    void setRoot(const QString &root, const QStringList &exclude = {},
                 const QStringList &expanded = {});
    QString root() const { return m_root; }

    // Expands down to path and selects it; asynchronous when folders on the
    // way are not listed yet. A path outside the project, or excluded, clears
    // the selection.
    void revealPath(const QString &path);

    // Folders currently open, root excluded. For workspace.json.
    QStringList expandedPaths() const;

    // File operations. Each returns the new path, or an empty string with the
    // reason in *error. The tree refreshes the folder involved.
    QString createFile(const QString &dir, const QString &name, QString *error = nullptr);
    QString createFolder(const QString &dir, const QString &name, QString *error = nullptr);
    QString renamePath(const QString &path, const QString &newName, QString *error = nullptr);
    bool trashPath(const QString &path, QString *error = nullptr);

    static bool isPython(const QString &path);

    // For the tests.
    QString currentPath() const;
    QTreeWidgetItem *itemForPath(const QString &path) const;
    QStringList childNames(QTreeWidgetItem *item) const;
    bool isIdle() const { return m_inFlight.isEmpty(); }
    // Stalls every look-ahead pass, as a pending macOS privacy prompt does.
    static void setLookAheadDelayForTests(int ms);
    // The context menu that a right-click on item would show, not executed.
    QMenu *buildContextMenu(QTreeWidgetItem *item);

signals:
    void fileOpenRequested(const QString &path);
    void debugRequested(const QString &path);
    void runRequested(const QString &path);
    void pathRenamed(const QString &from, const QString &to);
    void pathRemoved(const QString &path);
    void errorOccurred(const QString &message);

protected:
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    struct Entry {
        QString name;
        bool dir = false;
        bool hasKids = true;  // folders: until the look-ahead says otherwise
    };
    struct Listing {
        QString path;
        bool ok = false;
        bool complete = false;  // false: names only, folders not looked into yet
        QVector<Entry> entries;
    };
    static Listing list(const QString &path, const QStringList &exclude);
    static void lookAhead(Listing &l, const QStringList &exclude);

    QTreeWidgetItem *makeItem(const QString &path, const QString &name, bool dir, bool hasKids);
    void onExpanded(QTreeWidgetItem *item);
    void onCollapsed(QTreeWidgetItem *item);
    void load(QTreeWidgetItem *item);
    void refresh(const QString &dir);
    void applyListing(const Listing &l);
    void merge(QTreeWidgetItem *item, const Listing &l);
    void continueReveal();
    void syncWatches();
    QString targetDir(QTreeWidgetItem *item) const;
    void askNewFile(const QString &dir);
    void askNewFolder(const QString &dir);
    void askRename(const QString &path);
    void askTrash(const QString &path);

    QString m_root;
    QStringList m_exclude;
    QSet<QString> m_restoreExpanded;  // from workspace.json, opened as they appear
    QFileSystemWatcher *m_watcher = nullptr;
    bool m_syncing = false;           // selection changes made by revealPath()
    QString m_revealTarget;
    QSet<QString> m_inFlight;         // paths being listed
    QSet<QString> m_reloadAgain;      // changed again while being listed
};
