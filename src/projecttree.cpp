// src/projecttree.cpp
#include "projecttree.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHeaderView>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QRegularExpression>
#include <QTreeWidgetItemIterator>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>

#include "fsutil.h"

namespace {

constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kFolderRole = Qt::UserRole + 2;
constexpr int kStateRole = Qt::UserRole + 3;
constexpr int kPlaceholderRole = Qt::UserRole + 4;  // the row under an unlisted folder
constexpr int kReadableRole = Qt::UserRole + 5;     // its last listing succeeded

enum State { Unlisted = 0, Loading = 1, Listed = 2 };

std::atomic<int> g_lookAheadDelayMs{0};

constexpr Qt::CaseSensitivity kCase =
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    Qt::CaseInsensitive;
#else
    Qt::CaseSensitive;
#endif

QString clean(const QString &p) {
    return p.isEmpty() ? p : QDir::cleanPath(QDir::fromNativeSeparators(p));
}

bool samePath(const QString &a, const QString &b) { return a.compare(b, kCase) == 0; }

bool under(const QString &path, const QString &root) {
    if (root.isEmpty()) return false;
    if (samePath(path, root)) return true;
    const QString r = root.endsWith(QLatin1Char('/')) ? root : root + QLatin1Char('/');
    return path.startsWith(r, kCase);
}

QString pathOf(const QTreeWidgetItem *i) { return i ? i->data(0, kPathRole).toString() : QString(); }
bool isFolder(const QTreeWidgetItem *i) { return i && i->data(0, kFolderRole).toBool(); }
int stateOf(const QTreeWidgetItem *i) { return i->data(0, kStateRole).toInt(); }
bool isPlaceholder(const QTreeWidgetItem *i) { return i->data(0, kPlaceholderRole).toBool(); }

QTreeWidgetItem *placeholderOf(QTreeWidgetItem *item) {
    for (int i = 0; i < item->childCount(); ++i)
        if (isPlaceholder(item->child(i))) return item->child(i);
    return nullptr;
}

void addPlaceholder(QTreeWidgetItem *item) {
    if (placeholderOf(item)) return;
    auto *ph = new QTreeWidgetItem(item);
    ph->setData(0, kPlaceholderRole, true);
    ph->setFlags(Qt::NoItemFlags);
}

// Built on the thread that uses it: names compared exactly, anything with a
// wildcard in it as a glob. Never shared across threads.
class Excluder {
public:
    explicit Excluder(const QStringList &patterns) {
        for (const QString &p : patterns) {
            if (p.contains(QLatin1Char('*')) || p.contains(QLatin1Char('?')) ||
                p.contains(QLatin1Char('['))) {
                QRegularExpression re(QRegularExpression::wildcardToRegularExpression(p));
                if (kCase == Qt::CaseInsensitive)
                    re.setPatternOptions(QRegularExpression::CaseInsensitiveOption);
                globs_.append(re);
            } else {
                exact_.append(p);
            }
        }
    }
    bool matches(const QString &name) const {
        if (exact_.contains(name, kCase)) return true;
        for (const QRegularExpression &re : globs_)
            if (re.match(name).hasMatch()) return true;
        return false;
    }

private:
    QStringList exact_;
    QVector<QRegularExpression> globs_;
};

QIcon pythonIcon() {
    // A small "py" badge, drawn rather than shipped: one less resource, and it
    // stays sharp at any scale.
    static const QIcon icon = [] {
        QIcon ic;
        for (int scale : {1, 2}) {
            QPixmap pm(16 * scale, 16 * scale);
            pm.setDevicePixelRatio(scale);
            pm.fill(Qt::transparent);
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0x30, 0x69, 0x98));
            p.drawRoundedRect(QRectF(1, 2, 14, 12), 2.5, 2.5);
            QFont f = QApplication::font();
            f.setPixelSize(9);
            f.setBold(true);
            p.setFont(f);
            p.setPen(QColor(0xff, 0xd4, 0x3b));
            p.drawText(QRectF(1, 2, 14, 12), Qt::AlignCenter, QStringLiteral("py"));
            p.end();
            ic.addPixmap(pm);
        }
        return ic;
    }();
    return icon;
}

}  // namespace

ProjectTree::ProjectTree(QWidget *parent) : QTreeWidget(parent) {
    setObjectName("projectTree");
    setHeaderHidden(true);
    setRootIsDecorated(true);
    setIndentation(14);
    setUniformRowHeights(true);
    setExpandsOnDoubleClick(true);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setMinimumWidth(150);
    // A long path scrolls sideways rather than eliding every name in it.
    header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    header()->setStretchLastSection(false);

    m_watcher = new QFileSystemWatcher(this);
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, [this](const QString &p) {
        if (m_inFlight.contains(p)) {
            m_reloadAgain.insert(p);
            return;
        }
        if (QTreeWidgetItem *it = itemForPath(p)) load(it);
    });

    connect(this, &QTreeWidget::itemExpanded, this, &ProjectTree::onExpanded);
    connect(this, &QTreeWidget::itemCollapsed, this, &ProjectTree::onCollapsed);
    // Double-click (or Enter) on a file opens it; on a folder, Qt's own
    // expand-on-double-click does the work.
    connect(this, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *i) {
        if (i && !isFolder(i) && !isPlaceholder(i)) emit fileOpenRequested(pathOf(i));
    });
}

void ProjectTree::setLookAheadDelayForTests(int ms) { g_lookAheadDelayMs = ms; }

bool ProjectTree::isPython(const QString &path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == QLatin1String("py") || suffix == QLatin1String("pyw");
}

void ProjectTree::setRoot(const QString &root, const QStringList &exclude,
                          const QStringList &expanded) {
    const QStringList watched = m_watcher->directories();
    if (!watched.isEmpty()) m_watcher->removePaths(watched);
    m_revealTarget.clear();
    clear();
    m_root = clean(root);
    m_exclude = exclude;
    m_restoreExpanded.clear();
    for (const QString &e : expanded) m_restoreExpanded.insert(clean(e));
    if (m_root.isEmpty()) return;

    QTreeWidgetItem *top = makeItem(m_root, QFileInfo(m_root).fileName(), true, true);
    QFont bold = font();
    bold.setBold(true);
    top->setFont(0, bold);
    addTopLevelItem(top);
    top->setExpanded(true);  // lists it
}

QTreeWidgetItem *ProjectTree::makeItem(const QString &path, const QString &name, bool dir,
                                       bool hasKids) {
    static const QIcon folderIcon = QFileIconProvider().icon(QFileIconProvider::Folder);
    static const QIcon fileIcon = QFileIconProvider().icon(QFileIconProvider::File);
    auto *it = new QTreeWidgetItem({name});
    it->setData(0, kPathRole, path);
    it->setData(0, kFolderRole, dir);
    it->setToolTip(0, QDir::toNativeSeparators(path));
    if (dir) {
        it->setIcon(0, folderIcon);
        it->setData(0, kStateRole, Unlisted);
        if (hasKids) addPlaceholder(it);
    } else {
        it->setIcon(0, isPython(path) ? pythonIcon() : fileIcon);
    }
    return it;
}

// --- listing ------------------------------------------------------------------

ProjectTree::Listing ProjectTree::list(const QString &path, const QStringList &exclude) {
    // Runs on a worker thread: QDir and QFileInfo only, no widgets.
    Listing l;
    l.path = path;
    const QDir dir(path);
    if (!dir.exists() || !QFileInfo(path).isReadable()) return l;
    l.ok = true;

    const Excluder ex(exclude);
    const QFileInfoList kids = dir.entryInfoList(
        QDir::Dirs | QDir::Files | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
        QDir::NoSort);
    for (const QFileInfo &k : kids) {
        if (ex.matches(k.fileName())) continue;
        l.entries.append({k.fileName(), k.isDir(), k.isDir()});
    }
    std::sort(l.entries.begin(), l.entries.end(), [](const Entry &a, const Entry &b) {
        if (a.dir != b.dir) return a.dir;
        return fsutil::naturalCompare(a.name, b.name) < 0;
    });
    return l;
}

void ProjectTree::lookAhead(Listing &l, const QStringList &exclude) {
    if (const int ms = g_lookAheadDelayMs.load())
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    const Excluder ex(exclude);
    const QString base = l.path.endsWith(QLatin1Char('/')) ? l.path : l.path + QLatin1Char('/');
    for (Entry &e : l.entries) {
        if (!e.dir) continue;
        // Anything visible inside? Stops at the first, so a big folder costs
        // one entry -- unless everything in it is excluded, and then a bounded
        // number before assuming yes.
        QDirIterator it(base + e.name,
                        QDir::Dirs | QDir::Files | QDir::Hidden | QDir::System |
                            QDir::NoDotAndDotDot);
        bool any = false;
        for (int n = 0; it.hasNext() && n < 2000; ++n) {
            it.next();
            if (!ex.matches(it.fileName())) {
                any = true;
                break;
            }
            if (n == 1999) any = true;
        }
        e.hasKids = any;
    }
    l.complete = true;
}

void ProjectTree::load(QTreeWidgetItem *item) {
    if (!isFolder(item)) return;
    const QString path = pathOf(item);
    item->setData(0, kStateRole, Loading);
    if (QTreeWidgetItem *ph = placeholderOf(item)) ph->setText(0, tr("Loading..."));
    if (m_inFlight.contains(path)) return;  // already on its way; applies to this row too
    m_inFlight.insert(path);

    QPointer<ProjectTree> self(this);
    const QStringList exclude = m_exclude;
    // Detached, as in anyfileqt: a listing stuck on a dead mount is abandoned
    // at exit rather than waited for. Delivered through the application
    // object; the QPointer is checked on the UI thread.
    std::thread([self, path, exclude] {
        Listing l = list(path, exclude);
        const auto post = [self](const Listing &copy) {
            QCoreApplication *app = QCoreApplication::instance();
            if (!app) return;
            QMetaObject::invokeMethod(
                app,
                [self, copy] {
                    if (self) self->applyListing(copy);
                },
                Qt::QueuedConnection);
        };
        const bool anyDir = std::any_of(l.entries.cbegin(), l.entries.cend(),
                                        [](const Entry &e) { return e.dir; });
        if (!l.ok || !anyDir) {
            l.complete = true;
            post(l);
            return;
        }
        post(l);  // the names, now
        lookAhead(l, exclude);
        post(l);  // and the arrows
    }).detach();
}

void ProjectTree::refresh(const QString &dir) {
    QTreeWidgetItem *it = itemForPath(clean(dir));
    if (it && isFolder(it) && stateOf(it) != Unlisted) load(it);
}

void ProjectTree::applyListing(const Listing &l) {
    if (l.complete) m_inFlight.remove(l.path);
    QTreeWidgetItem *row = nullptr;
    for (QTreeWidgetItemIterator it(this); *it; ++it)
        if (isFolder(*it) && pathOf(*it) == l.path && stateOf(*it) != Unlisted) {
            row = *it;
            break;
        }
    if (row) {
        merge(row, l);
        row->setData(0, kStateRole, Listed);
        row->setData(0, kReadableRole, l.ok);
    }
    if (l.complete && m_reloadAgain.remove(l.path) && row) load(row);
    syncWatches();
    continueReveal();
}

void ProjectTree::merge(QTreeWidgetItem *item, const Listing &l) {
    delete placeholderOf(item);

    QHash<QString, QTreeWidgetItem *> have;
    for (int i = 0; i < item->childCount(); ++i)
        have.insert(item->child(i)->text(0), item->child(i));

    // Gone first -- or changed kind, a file replaced by a folder of the same
    // name -- so what remains is already in the new order.
    QHash<QString, bool> want;
    for (const Entry &e : l.entries) want.insert(e.name, e.dir);
    for (auto it = have.begin(); it != have.end();) {
        const auto w = want.constFind(it.key());
        if (w == want.cend() || w.value() != isFolder(it.value())) {
            delete it.value();
            it = have.erase(it);
        } else {
            ++it;
        }
    }

    const QString base = l.path.endsWith(QLatin1Char('/')) ? l.path : l.path + QLatin1Char('/');
    QVector<QTreeWidgetItem *> toExpand;
    for (int i = 0; i < l.entries.size(); ++i) {
        const Entry &e = l.entries.at(i);
        QTreeWidgetItem *row = have.value(e.name);
        if (!row) {
            row = makeItem(base + e.name, e.name, e.dir, e.hasKids);
            item->insertChild(i, row);
        } else {
            if (item->indexOfChild(row) != i) {
                item->takeChild(item->indexOfChild(row));
                item->insertChild(i, row);
            }
            // An unlisted folder only knows whether to show an arrow, and
            // only once the look-ahead has run.
            if (e.dir && l.complete && stateOf(row) == Unlisted) {
                if (e.hasKids)
                    addPlaceholder(row);
                else
                    delete placeholderOf(row);
            }
        }
        if (e.dir && !m_restoreExpanded.isEmpty() && m_restoreExpanded.remove(pathOf(row)))
            toExpand.append(row);
    }
    // After the rows are in place: expanding starts a listing of its own.
    for (QTreeWidgetItem *r : toExpand) r->setExpanded(true);
}

void ProjectTree::onExpanded(QTreeWidgetItem *item) {
    if (!isFolder(item)) return;
    // A folder listed earlier and collapsed since was not watched meanwhile;
    // listing it again brings it up to date without collapsing anything.
    if (stateOf(item) == Unlisted ||
        (stateOf(item) == Listed && !m_watcher->directories().contains(pathOf(item))))
        load(item);
    else
        syncWatches();
}

void ProjectTree::onCollapsed(QTreeWidgetItem *) {
    if (!m_syncing) syncWatches();
}

void ProjectTree::syncWatches() {
    QSet<QString> want;
    for (QTreeWidgetItemIterator it(this); *it; ++it)
        if (isFolder(*it) && (*it)->isExpanded() && stateOf(*it) == Listed &&
            (*it)->data(0, kReadableRole).toBool())
            want.insert(pathOf(*it));
    const QStringList now = m_watcher->directories();
    QStringList drop;
    for (const QString &p : now)
        if (!want.remove(p)) drop.append(p);
    if (!drop.isEmpty()) m_watcher->removePaths(drop);
    if (!want.isEmpty()) m_watcher->addPaths(QStringList(want.cbegin(), want.cend()));
}

QStringList ProjectTree::expandedPaths() const {
    QStringList out;
    for (QTreeWidgetItemIterator it(const_cast<ProjectTree *>(this)); *it; ++it)
        if (isFolder(*it) && (*it)->parent() && (*it)->isExpanded()) out << pathOf(*it);
    // Still waiting to be listed: keep them, or a save made before the tree
    // finished loading would forget them.
    for (const QString &p : m_restoreExpanded) out << p;
    return out;
}

// --- following the editor -----------------------------------------------------

void ProjectTree::revealPath(const QString &path) {
    const QString target = clean(path);
    if (currentItem() && samePath(pathOf(currentItem()), target)) {
        m_revealTarget.clear();
        return;
    }
    m_revealTarget = target;
    continueReveal();
}

void ProjectTree::continueReveal() {
    if (m_revealTarget.isEmpty()) return;
    const QString target = m_revealTarget;
    const auto select = [this](QTreeWidgetItem *i) {
        m_syncing = true;
        setCurrentItem(i);
        if (i) scrollToItem(i);
        m_syncing = false;
    };
    QTreeWidgetItem *item = topLevelItem(0);
    if (!item || !under(target, pathOf(item))) {
        m_revealTarget.clear();
        select(nullptr);
        return;
    }
    for (;;) {
        if (samePath(pathOf(item), target)) {
            m_revealTarget.clear();
            select(item);
            return;
        }
        if (!isFolder(item)) break;
        if (stateOf(item) != Listed) {
            // Listed first; applyListing() calls back in here.
            if (!item->isExpanded())
                item->setExpanded(true);
            else if (stateOf(item) == Unlisted)
                load(item);
            return;
        }
        QTreeWidgetItem *next = nullptr;
        for (int i = 0; i < item->childCount(); ++i)
            if (under(target, pathOf(item->child(i)))) next = item->child(i);
        if (!next) break;  // excluded, or gone
        item->setExpanded(true);
        item = next;
    }
    m_revealTarget.clear();
    select(nullptr);
}

QString ProjectTree::currentPath() const {
    return currentItem() ? pathOf(currentItem()) : QString();
}

QTreeWidgetItem *ProjectTree::itemForPath(const QString &path) const {
    const QString p = clean(path);
    for (QTreeWidgetItemIterator it(const_cast<ProjectTree *>(this)); *it; ++it)
        if (!isPlaceholder(*it) && samePath(pathOf(*it), p)) return *it;
    return nullptr;
}

QStringList ProjectTree::childNames(QTreeWidgetItem *item) const {
    QStringList out;
    if (!item) return out;
    for (int i = 0; i < item->childCount(); ++i)
        if (!isPlaceholder(item->child(i))) out.append(item->child(i)->text(0));
    return out;
}

// --- file operations ----------------------------------------------------------

namespace {

bool validName(const QString &name, QString *error) {
    const QString n = name.trimmed();
    if (n.isEmpty() || n == "." || n == ".." || n.contains(QLatin1Char('/')) ||
        n.contains(QLatin1Char('\\'))) {
        if (error) *error = QObject::tr("not a valid name: %1").arg(name);
        return false;
    }
    return true;
}

}  // namespace

QString ProjectTree::createFile(const QString &dir, const QString &name, QString *error) {
    if (!validName(name, error)) return {};
    const QString path = clean(dir) + QLatin1Char('/') + name.trimmed();
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        if (error) *error = tr("cannot create %1: %2").arg(path, f.errorString());
        return {};
    }
    f.close();
    refresh(dir);
    return path;
}

QString ProjectTree::createFolder(const QString &dir, const QString &name, QString *error) {
    if (!validName(name, error)) return {};
    const QString path = clean(dir) + QLatin1Char('/') + name.trimmed();
    if (QFileInfo::exists(path) || !QDir().mkdir(path)) {
        if (error) *error = tr("cannot create folder %1").arg(path);
        return {};
    }
    refresh(dir);
    return path;
}

QString ProjectTree::renamePath(const QString &path, const QString &newName, QString *error) {
    if (!validName(newName, error)) return {};
    const QString from = clean(path);
    const QString parent = QFileInfo(from).absolutePath();
    const QString to = parent + QLatin1Char('/') + newName.trimmed();
    if (samePath(from, to)) return to;
    // A case-only rename on a case-insensitive disk is the same file, so
    // exists() says yes; anything else already there is a clash.
    if (QFileInfo::exists(to) && from.compare(to, Qt::CaseInsensitive) != 0) {
        if (error) *error = tr("%1 already exists").arg(to);
        return {};
    }
    if (!QDir().rename(from, to)) {
        if (error) *error = tr("cannot rename %1").arg(from);
        return {};
    }
    refresh(parent);
    emit pathRenamed(from, to);
    return to;
}

bool ProjectTree::trashPath(const QString &path, QString *error) {
    const QString p = clean(path);
    if (samePath(p, m_root)) {
        if (error) *error = tr("the project folder itself cannot be deleted here");
        return false;
    }
    if (!QFile::moveToTrash(p)) {
        if (error) *error = tr("cannot move %1 to the trash").arg(p);
        return false;
    }
    refresh(QFileInfo(p).absolutePath());
    emit pathRemoved(p);
    return true;
}

// --- context menu -------------------------------------------------------------

QString ProjectTree::targetDir(QTreeWidgetItem *item) const {
    if (!item) return m_root;
    return isFolder(item) ? pathOf(item) : QFileInfo(pathOf(item)).absolutePath();
}

QMenu *ProjectTree::buildContextMenu(QTreeWidgetItem *item) {
    auto *menu = new QMenu(this);
    if (item && isPlaceholder(item)) item = nullptr;
    const QString path = item ? pathOf(item) : m_root;
    const bool file = item && !isFolder(item);
    const bool isRoot = !item || samePath(path, m_root);
    const QString name = QFileInfo(path).fileName();

    if (file) {
        if (isPython(path)) {
            QAction *run = menu->addAction(tr("Run '%1'").arg(name), this,
                                           [this, path] { emit runRequested(path); });
            run->setObjectName("treeRun");
            QAction *dbg = menu->addAction(tr("Debug '%1'").arg(name), this,
                                           [this, path] { emit debugRequested(path); });
            dbg->setObjectName("treeDebug");
        }
        menu->addAction(tr("Open"), this, [this, path] { emit fileOpenRequested(path); })
            ->setObjectName("treeOpen");
        menu->addSeparator();
    }
    const QString dir = targetDir(item);
    menu->addAction(tr("New File..."), this, [this, dir] { askNewFile(dir); })
        ->setObjectName("treeNewFile");
    menu->addAction(tr("New Folder..."), this, [this, dir] { askNewFolder(dir); })
        ->setObjectName("treeNewFolder");
    if (!isRoot) {
        menu->addSeparator();
        menu->addAction(tr("Rename..."), this, [this, path] { askRename(path); })
            ->setObjectName("treeRename");
        menu->addAction(tr("Delete"), this, [this, path] { askTrash(path); })
            ->setObjectName("treeDelete");
    }
    menu->addSeparator();
    menu->addAction(tr("Copy Path"), this, [path] {
        QApplication::clipboard()->setText(QDir::toNativeSeparators(path));
    })->setObjectName("treeCopyPath");
    menu->addAction(tr("Reveal in %1").arg(fsutil::fileManagerName()), this, [this, path] {
        if (!fsutil::revealInFileManager(path))
            emit errorOccurred(tr("could not open %1").arg(fsutil::fileManagerName()));
    })->setObjectName("treeReveal");
    return menu;
}

void ProjectTree::contextMenuEvent(QContextMenuEvent *event) {
    if (m_root.isEmpty()) return;
    // QAbstractScrollArea hands the viewport's event on with viewport
    // coordinates, which is what itemAt() wants.
    QTreeWidgetItem *item = itemAt(event->pos());
    if (item) setCurrentItem(item);
    QMenu *menu = buildContextMenu(item);
    menu->exec(event->globalPos());
    menu->deleteLater();
}

void ProjectTree::askNewFile(const QString &dir) {
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("New File"),
                                               tr("Name (in %1):").arg(QFileInfo(dir).fileName()),
                                               QLineEdit::Normal, QStringLiteral(".py"), &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    QString err;
    const QString p = createFile(dir, name, &err);
    if (p.isEmpty()) {
        emit errorOccurred(err);
        return;
    }
    revealPath(p);
    emit fileOpenRequested(p);
}

void ProjectTree::askNewFolder(const QString &dir) {
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("New Folder"),
                                               tr("Name (in %1):").arg(QFileInfo(dir).fileName()),
                                               QLineEdit::Normal, QString(), &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    QString err;
    const QString p = createFolder(dir, name, &err);
    if (p.isEmpty())
        emit errorOccurred(err);
    else
        revealPath(p);
}

void ProjectTree::askRename(const QString &path) {
    bool ok = false;
    const QString old = QFileInfo(path).fileName();
    const QString name = QInputDialog::getText(this, tr("Rename"), tr("New name:"),
                                               QLineEdit::Normal, old, &ok);
    if (!ok || name.trimmed().isEmpty() || name == old) return;
    QString err;
    const QString p = renamePath(path, name, &err);
    if (p.isEmpty())
        emit errorOccurred(err);
    else
        revealPath(p);
}

void ProjectTree::askTrash(const QString &path) {
    const auto b = QMessageBox::question(
        this, tr("Delete"),
        tr("Move %1 to the trash?").arg(QDir::toNativeSeparators(QFileInfo(path).fileName())),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    if (b != QMessageBox::Yes) return;
    QString err;
    if (!trashPath(path, &err)) emit errorOccurred(err);
}
