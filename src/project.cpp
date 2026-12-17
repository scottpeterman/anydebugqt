// src/project.cpp
#include "project.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include "debugsession.h"

namespace {

constexpr int kFormat = 1;

QJsonArray toArray(const QStringList &l) { return QJsonArray::fromStringList(l); }

QStringList toStrings(const QJsonValue &v) {
    QStringList out;
    for (const QJsonValue &e : v.toArray())
        if (e.isString()) out << e.toString();
    return out;
}

// Missing: ok, empty object. Present but unreadable or not a JSON object:
// false, with the reason.
bool readJson(const QString &path, QJsonObject *out, QString *why) {
    *out = {};
    QFile f(path);
    if (!f.exists()) return true;
    if (!f.open(QIODevice::ReadOnly)) {
        *why = f.errorString();
        return false;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    if (pe.error != QJsonParseError::NoError) {
        *why = QStringLiteral("%1 at offset %2").arg(pe.errorString()).arg(pe.offset);
        return false;
    }
    if (!doc.isObject()) {
        *why = QStringLiteral("not a JSON object");
        return false;
    }
    *out = doc.object();
    return true;
}

bool writeJson(const QString &path, const QJsonObject &o, QString *error) {
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = QStringLiteral("%1: %2").arg(path, f.errorString());
        return false;
    }
    f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        if (error) *error = QStringLiteral("%1: %2").arg(path, f.errorString());
        return false;
    }
    return true;
}

bool isExecutableFile(const QString &p) {
    const QFileInfo fi(p);
    return fi.isFile() && fi.isExecutable();
}

}  // namespace

QStringList Project::defaultExcludes() {
    return {".git", "__pycache__", ".venv", "venv", "node_modules", ".anydebugqt",
            "*.pyc", ".DS_Store", ".idea", ".vscode", ".mypy_cache", ".pytest_cache"};
}

QString Project::name() const { return QFileInfo(root_).fileName(); }

QString Project::settingsDir() const { return root_ + QLatin1Char('/') + kDirName; }

bool Project::open(const QString &rootPath, QString *error) {
    warnings_.clear();
    const QFileInfo fi(rootPath);
    if (!fi.isDir()) {
        if (error) *error = QStringLiteral("not a folder: %1").arg(rootPath);
        return false;
    }
    root_ = DebugSession::normalizePath(rootPath);
    if (!QDir().mkpath(settingsDir())) {
        if (error) *error = QStringLiteral("cannot create %1").arg(settingsDir());
        return false;
    }

    QJsonObject p, w;
    QString why;
    const QString pPath = settingsDir() + "/project.json";
    const QString wPath = settingsDir() + "/workspace.json";
    projectReadable_ = readJson(pPath, &p, &why);
    if (!projectReadable_)
        warnings_ << QStringLiteral("%1 was not loaded (%2); it will not be overwritten")
                         .arg(pPath, why);
    workspaceReadable_ = readJson(wPath, &w, &why);
    if (!workspaceReadable_)
        warnings_ << QStringLiteral("%1 was not loaded (%2); it will not be overwritten")
                         .arg(wPath, why);

    interpreter = p.value("interpreter").toString();
    args = p.value("args").toString();
    exclude = p.contains("exclude") ? toStrings(p.value("exclude")) : defaultExcludes();

    openFiles.clear();
    for (const QJsonValue &v : w.value("openFiles").toArray()) {
        const QJsonObject o = v.toObject();
        const QString path = o.value("path").toString();
        if (path.isEmpty()) continue;
        openFiles.append({absolute(path), o.value("row").toInt(), o.value("column").toInt()});
    }
    const QString cur = w.value("currentFile").toString();
    currentFile = cur.isEmpty() ? QString() : absolute(cur);
    watches = toStrings(w.value("watches"));
    expanded.clear();
    for (const QString &e : toStrings(w.value("expanded"))) expanded << absolute(e);

    // First open: write what there is, so the folder shows what can be set.
    const QString ignore = settingsDir() + "/.gitignore";
    if (!QFileInfo::exists(ignore)) {
        QFile f(ignore);
        if (f.open(QIODevice::WriteOnly | QIODevice::Text))
            f.write("# Per-user state. project.json is meant to be shared.\nworkspace.json\n");
    }
    if (!QFileInfo::exists(pPath) || !QFileInfo::exists(wPath)) save(nullptr);
    return true;
}

bool Project::save(QString *error) const {
    if (root_.isEmpty()) return false;
    bool ok = true;
    if (projectReadable_) {
        QJsonObject p{{"version", kFormat},
                      {"interpreter", interpreter},
                      {"args", args},
                      {"exclude", toArray(exclude)}};
        ok &= writeJson(settingsDir() + "/project.json", p, error);
    }
    if (workspaceReadable_) {
        QJsonArray files;
        for (const OpenFile &f : openFiles)
            files.append(QJsonObject{{"path", relative(f.path)}, {"row", f.row},
                                     {"column", f.column}});
        QStringList exp;
        for (const QString &e : expanded) exp << relative(e);
        QJsonObject w{{"version", kFormat},
                      {"openFiles", files},
                      {"currentFile", currentFile.isEmpty() ? QString() : relative(currentFile)},
                      {"watches", toArray(watches)},
                      {"expanded", toArray(exp)}};
        ok &= writeJson(settingsDir() + "/workspace.json", w, error);
    }
    return ok;
}

QString Project::detectedPython() const {
    if (root_.isEmpty()) return {};
    for (const char *venv : {".venv", "venv"}) {
#ifdef Q_OS_WIN
        const QString p = root_ + "/" + venv + "/Scripts/python.exe";
#else
        const QString p = root_ + "/" + venv + "/bin/python";
#endif
        if (isExecutableFile(p)) return p;
    }
    return {};
}

QString Project::effectivePython() const {
    const QString i = interpreter.trimmed();
    if (i.isEmpty()) return detectedPython();
    // A bare name ("python3.12") is looked up on PATH by the session; only a
    // path with a separator in it is the project's to resolve.
    const bool hasSep = i.contains(QLatin1Char('/')) || i.contains(QLatin1Char('\\'));
    if (!hasSep || QDir::isAbsolutePath(i)) return i;
    return QDir::cleanPath(root_ + QLatin1Char('/') + i);
}

bool Project::contains(const QString &abs) const {
    if (root_.isEmpty() || abs.isEmpty()) return false;
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    const Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#else
    const Qt::CaseSensitivity cs = Qt::CaseSensitive;
#endif
    const QString r = root_.endsWith(QLatin1Char('/')) ? root_ : root_ + QLatin1Char('/');
    return abs.compare(root_, cs) == 0 || abs.startsWith(r, cs);
}

QString Project::relative(const QString &abs) const {
    if (!contains(abs)) return abs;
    const QString rel = QDir(root_).relativeFilePath(abs);
    return rel.isEmpty() ? QStringLiteral(".") : rel;
}

QString Project::absolute(const QString &stored) const {
    if (stored.isEmpty() || QDir::isAbsolutePath(stored)) return stored;
    return QDir::cleanPath(root_ + QLatin1Char('/') + stored);
}
