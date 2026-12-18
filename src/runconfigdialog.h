// src/runconfigdialog.h
//
// Run > Edit Configurations, after PyCharm's: the project's run
// configurations on the left, the selected one's fields on the right. Works on
// a copy; nothing reaches the project until OK.
//
// Paths are shown relative to the project root when they are inside it, and
// stored absolute. A blank Working directory is the project root, a blank
// Interpreter the project's.
#pragma once

#include <QDialog>
#include <QVector>

#include "project.h"

class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QWidget;

class RunConfigDialog : public QDialog {
    Q_OBJECT

public:
    // `newScript`: what + fills in as the script (the current tab), if any.
    RunConfigDialog(const Project &project, const QString &newScript, QWidget *parent = nullptr);

    QVector<Project::RunConfig> configs() const { return configs_; }
    // The configuration selected when OK was pressed; empty if there is none.
    QString selectedName() const;

    // For tests and the window: select by name.
    void select(const QString &name);
    QListWidget *list() const { return list_; }
    QLineEdit *nameField() const { return name_; }
    QLineEdit *scriptField() const { return script_; }
    QLineEdit *argsField() const { return args_; }
    QLineEdit *cwdField() const { return cwd_; }
    QLineEdit *interpreterField() const { return interp_; }
    QLabel *errorLabel() const { return error_; }
    void addConfig();
    void copyConfig();
    void removeConfig();
    // OK: false (and the reason in errorLabel) if a name is blank or taken
    // twice, or a configuration has no script.
    bool validate();

private:
    void load(int row);
    void store();
    QString shown(const QString &absolute) const;
    QString stored(const QString &typed) const;
    void browseScript();
    void browseCwd();
    void updateEnabled();

    const Project &project_;
    QString newScript_;
    QVector<Project::RunConfig> configs_;
    int row_ = -1;  // the configuration the fields show
    bool loading_ = false;

    QListWidget *list_ = nullptr;
    QPushButton *copyBtn_ = nullptr;
    QPushButton *removeBtn_ = nullptr;
    QWidget *form_ = nullptr;
    QLineEdit *name_ = nullptr;
    QLineEdit *script_ = nullptr;
    QLineEdit *args_ = nullptr;
    QLineEdit *cwd_ = nullptr;
    QLineEdit *interp_ = nullptr;
    QLabel *error_ = nullptr;
    QDialogButtonBox *buttons_ = nullptr;
};
