// src/fsutil.cpp
#include "fsutil.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QThread>
#include <QStandardPaths>
#include <QUrl>

namespace fsutil {

NameFilter::NameFilter(const QStringList &patterns) {
    for (const QString &p : patterns) {
        if (p.contains(QLatin1Char('*')) || p.contains(QLatin1Char('?')) ||
            p.contains(QLatin1Char('['))) {
            QRegularExpression re(QRegularExpression::wildcardToRegularExpression(p));
            if (kPathCase == Qt::CaseInsensitive)
                re.setPatternOptions(QRegularExpression::CaseInsensitiveOption);
            globs_.append(re);
        } else {
            exact_.append(p);
        }
    }
}

bool NameFilter::matches(const QString &name) const {
    if (exact_.contains(name, kPathCase)) return true;
    for (const QRegularExpression &re : globs_)
        if (re.match(name).hasMatch()) return true;
    return false;
}

bool saveFileAtomically(const QString &path, const QByteArray &bytes, QString *error) {
    QString why;
    for (int attempt = 0, wait = 50; attempt < 5; ++attempt, wait *= 2) {
        if (attempt > 0) QThread::msleep(static_cast<unsigned long>(wait / 2));
        QSaveFile f(path);
        if (!f.open(QIODevice::WriteOnly)) {
            why = f.errorString();
            continue;
        }
        if (f.write(bytes) != bytes.size()) {
            why = f.errorString();
            f.cancelWriting();
            continue;
        }
        if (f.commit()) return true;
        why = f.errorString();
    }
    if (error) *error = why;
    return false;
}

bool looksBinary(const QByteArray &head) {
    return head.left(kBinarySniffBytes).contains('\0');
}

int naturalCompare(const QString &a, const QString &b) {
    const qsizetype na = a.size(), nb = b.size();
    qsizetype i = 0, j = 0;
    while (i < na && j < nb) {
        const bool da = a.at(i).isDigit(), db = b.at(j).isDigit();
        if (da && db) {
            // Digit runs by value without converting: skip leading zeros,
            // then the longer run is bigger, then digit by digit.
            qsizetype si = i, sj = j;
            while (si < na && a.at(si) == QLatin1Char('0')) ++si;
            while (sj < nb && b.at(sj) == QLatin1Char('0')) ++sj;
            qsizetype ei = si, ej = sj;
            while (ei < na && a.at(ei).isDigit()) ++ei;
            while (ej < nb && b.at(ej).isDigit()) ++ej;
            const qsizetype la = ei - si, lb = ej - sj;
            if (la != lb) return la < lb ? -1 : 1;
            for (qsizetype k = 0; k < la; ++k) {
                const int d = a.at(si + k).unicode() - b.at(sj + k).unicode();
                if (d != 0) return d;
            }
            const qsizetype za = si - i, zb = sj - j;  // 1 before 01
            if (za != zb) return za < zb ? -1 : 1;
            i = ei;
            j = ej;
            continue;
        }
        qsizetype ei = i, ej = j;
        while (ei < na && !a.at(ei).isDigit()) ++ei;
        while (ej < nb && !b.at(ej).isDigit()) ++ej;
        if (ei == i || ej == j) return ei == i ? -1 : 1;  // digits first
        const QString ca = a.mid(i, ei - i).toCaseFolded();
        const QString cb = b.mid(j, ej - j).toCaseFolded();
        int c = QString::localeAwareCompare(ca, cb);
        if (c == 0) c = ca.compare(cb);
        if (c != 0) return c;
        i = ei;
        j = ej;
    }
    if (i < na) return 1;
    if (j < nb) return -1;
    return a.compare(b);  // stable, case-sensitive tiebreak
}

QString fileManagerName() {
#if defined(Q_OS_WIN)
    return QStringLiteral("Explorer");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("Finder");
#else
    return QStringLiteral("Files");
#endif
}

bool revealInFileManager(const QString &path) {
#if defined(Q_OS_WIN)
    // explorer.exe wants /select,"<path>" as one token with the quotes
    // inside; QProcess's own quoting would make Explorer open Documents.
    QProcess p;
    p.setProgram(QStringLiteral("explorer.exe"));
    p.setNativeArguments(QStringLiteral("/select,\"%1\"").arg(QDir::toNativeSeparators(path)));
    return p.startDetached();
#elif defined(Q_OS_MACOS)
    return QProcess::startDetached(QStringLiteral("/usr/bin/open"), {QStringLiteral("-R"), path});
#else
    // org.freedesktop.FileManager1.ShowItems selects the item in Nautilus,
    // Dolphin, Nemo, Thunar and Caja. Without dbus-send, open the folder.
    const QString dbus = QStandardPaths::findExecutable(QStringLiteral("dbus-send"));
    if (!dbus.isEmpty()) {
        const QString url = QString::fromUtf8(QUrl::fromLocalFile(path).toEncoded());
        if (QProcess::startDetached(
                dbus, {QStringLiteral("--session"),
                       QStringLiteral("--dest=org.freedesktop.FileManager1"),
                       QStringLiteral("--type=method_call"),
                       QStringLiteral("/org/freedesktop/FileManager1"),
                       QStringLiteral("org.freedesktop.FileManager1.ShowItems"),
                       QStringLiteral("array:string:%1").arg(url), QStringLiteral("string:")}))
            return true;
    }
    return QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
}

}  // namespace fsutil
