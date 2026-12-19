// src/mainwindow_find.cpp
//
// MainWindow: Edit → Find in Files and its tab in the bottom panel.
// One of the mainwindow*.cpp files; see mainwindow.h for the class and
// mainwindow_p.h for what they share.
#include "mainwindow_p.h"

#include "findinfiles.h"

QString MainWindow::searchRoot() const {
    if (project_) return project_->root();
    if (EditorWidget *ed = currentEditor()) {
        const QString path = pathOf(ed);
        if (!path.isEmpty()) return QFileInfo(path).absolutePath();
    }
    return QString();
}

void MainWindow::showFindInFiles() {
    if (!findFiles_) {
        findFiles_ = new FindInFilesPanel(this);
        findFiles_->hide();
        findFiles_->setResultFont(terminalFont());
        // Open tabs are searched as the editor holds them, unsaved edits
        // included, so the line a result names is the line the tab shows.
        findFiles_->setOpenTextsProvider([this] {
            QHash<QString, QString> texts;
            for (auto it = editors_.cbegin(); it != editors_.cend(); ++it)
                texts.insert(it.key(), QString::fromStdString(it.value()->document()->text()));
            return texts;
        });
        connect(findFiles_, &FindInFilesPanel::openRequested, this,
                [this](const QString &path, int row, int column, int length) {
                    EditorWidget *ed = jumpTo(path, {row, column});
                    if (ed && length > 0)
                        ed->setSelection({{row, column}, {row, column + length}});
                });
        // Escape in the tab goes back to the editor, as it does from the find bar.
        auto *esc = new QShortcut(QKeySequence(Qt::Key_Escape), findFiles_);
        esc->setContext(Qt::WidgetWithChildrenShortcut);
        connect(esc, &QShortcut::activated, this, [this] {
            if (EditorWidget *ed = currentEditor()) ed->setFocus();
        });
    }
    findFiles_->setScope(searchRoot(),
                         project_ ? project_->exclude : Project::defaultExcludes());
    if (panel_->indexOf(findFiles_) < 0) panel_->addTab(findFiles_, tr("Find"));
    panel_->setCurrentWidget(findFiles_);
    if (auto *dock = findChild<QDockWidget *>(QStringLiteral("consoleDock"))) dock->show();

    // Seeded from a one-line selection, like the find bar, and searched at
    // once; otherwise the field keeps what it had.
    QString seed;
    if (EditorWidget *ed = currentEditor(); ed && ed->hasSelection()) {
        const aced::Range sel = ed->selection();
        if (sel.start.row == sel.end.row)
            seed = QString::fromStdString(ed->document()->textInRange(sel));
    }
    if (!seed.isEmpty()) {
        findFiles_->setSearchText(seed);
        findFiles_->start();
    }
    findFiles_->focusSearch();
}
