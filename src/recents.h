// src/recents.h
//
// File > Open Recent: two most-recent-first lists in the app's QSettings,
// ten entries each. A path that no longer exists is dropped when the list is
// read, which is when the menu opens.
#pragma once

#include <QString>
#include <QStringList>

namespace recents {

constexpr int kMax = 10;

QStringList files();
QStringList projects();
void addFile(const QString &path);
void addProject(const QString &path);
void clear();

// The project open when the app last closed; empty after Close Project.
QString lastProject();
void setLastProject(const QString &path);
bool reopenLastProject();  // default true, as in PyCharm
void setReopenLastProject(bool on);

}  // namespace recents
