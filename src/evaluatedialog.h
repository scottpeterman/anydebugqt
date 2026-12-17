// src/evaluatedialog.h
//
// Debug > Evaluate Expression (Option+F8 on a Mac, Alt+F8 elsewhere), after
// PyCharm's: an expression field with its history, and a result tree that
// expands like Variables. Not modal: stepping and the editor stay usable
// while it is open, as in PyCharm.
//
// The dialog is only the widgets. MainWindow does the evaluating and fills
// the tree, through the same lazy-children code as Variables and Watch, so
// there is one place that knows about variablesReference and the generation
// counters that keep stale answers out.
#pragma once

#include <QDialog>
#include <QStringList>

class QComboBox;
class QPushButton;
class QTreeWidget;

class EvaluateDialog : public QDialog {
    Q_OBJECT

public:
    explicit EvaluateDialog(QWidget *parent = nullptr);

    QString expression() const;
    // Fills the field, selects it and gives it the focus; does not evaluate.
    void setExpression(const QString &text);

    // Most recent first. Taken from and given back to the window, which keeps
    // it in QSettings.
    void setHistory(const QStringList &history);
    QStringList history() const;
    // Puts `expression` at the top of the history, once.
    void remember(const QString &expression);

    QComboBox *expressionBox() const { return box_; }
    QTreeWidget *resultTree() const { return tree_; }

    static constexpr int kHistoryMax = 50;

Q_SIGNALS:
    // Enter, or the Evaluate button.
    void evaluateRequested(const QString &expression);
    // Ctrl+Shift+Enter (Cmd+Shift+Enter on a Mac), or Add to Watches.
    void addWatchRequested(const QString &expression);

private:
    QComboBox *box_ = nullptr;
    QTreeWidget *tree_ = nullptr;
    QPushButton *evalButton_ = nullptr;
    QPushButton *watchButton_ = nullptr;
};
