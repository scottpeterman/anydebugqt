// src/valueviewer.h
//
// View Value: one variable's whole value in a window of its own, wrapped and
// scrollable, for the long reprs that Variables cuts off at the end of a
// row: a device dict, a page of CLI output, a big list. Read-only, and not
// modal, so several can be open side by side while stepping. Each closes
// itself and is deleted on close.
#pragma once

#include <QDialog>

class QCheckBox;
class QPlainTextEdit;

class ValueViewer : public QDialog {
    Q_OBJECT

public:
    explicit ValueViewer(const QString &name, QWidget *parent = nullptr);

    // One form of the value, and no toggle.
    void setValue(const QString &text);
    // Two forms with a checkbox between them, `primary` shown while it is
    // ticked (the default): a str as text and as its repr, anything else
    // pretty-printed and as its repr.
    void setValues(const QString &primary, const QString &secondary, const QString &toggleLabel);
    void setFont(const QFont &font);

    QString text() const;
    QPlainTextEdit *view() const { return view_; }
    QCheckBox *toggleBox() const { return toggle_; }

private:
    void refresh();

    QPlainTextEdit *view_ = nullptr;
    QCheckBox *toggle_ = nullptr;
    QString primary_;
    QString secondary_;
    bool two_ = false;
};
