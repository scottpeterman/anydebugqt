// src/grammarpath.cpp
#include "grammarpath.h"

#include <QCoreApplication>
#include <QFileInfo>

QString findGrammarCorpus() {
    const QString env = qEnvironmentVariable("PYBENCHIDEQT_GRAMMARS");
    if (!env.isEmpty() && QFileInfo(env).isFile()) return env;
    const QString appDir = QCoreApplication::applicationDirPath();
    for (const QString &c : {appDir + "/Resources/grammars.json",
                             appDir + "/../Resources/grammars.json"}) {
        if (QFileInfo(c).isFile()) return QFileInfo(c).absoluteFilePath();
    }
#ifdef PYBENCHIDE_SOURCE_GRAMMARS
    if (QFileInfo(QStringLiteral(PYBENCHIDE_SOURCE_GRAMMARS)).isFile())
        return QStringLiteral(PYBENCHIDE_SOURCE_GRAMMARS);
#endif
    return QString();
}
