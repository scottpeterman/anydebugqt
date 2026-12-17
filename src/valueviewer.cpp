// src/valueviewer.cpp
#include "valueviewer.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QHBoxLayout>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

ValueViewer::ValueViewer(const QString &name, QWidget *parent) : QDialog(parent) {
    setObjectName("valueViewer");
    setAttribute(Qt::WA_DeleteOnClose);
    setModal(false);
    setWindowTitle(tr("View: %1").arg(name));
    resize(720, 480);

    auto *layout = new QVBoxLayout(this);
    view_ = new QPlainTextEdit(this);
    view_->setObjectName("valueText");
    view_->setReadOnly(true);
    view_->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    view_->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    view_->setPlainText(tr("loading..."));
    layout->addWidget(view_, 1);

    auto *buttons = new QHBoxLayout;
    toggle_ = new QCheckBox(this);
    toggle_->setObjectName("valueToggle");
    toggle_->setChecked(true);
    toggle_->hide();  // until there are two forms
    connect(toggle_, &QCheckBox::toggled, this, [this] { refresh(); });
    auto *wrap = new QCheckBox(tr("Wrap"), this);
    wrap->setObjectName("valueWrap");
    wrap->setChecked(true);
    connect(wrap, &QCheckBox::toggled, this, [this](bool on) {
        view_->setLineWrapMode(on ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
    });
    auto *copy = new QPushButton(tr("Copy"), this);
    connect(copy, &QPushButton::clicked, this,
            [this] { QApplication::clipboard()->setText(view_->toPlainText()); });
    auto *close = new QPushButton(tr("Close"), this);
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    for (QPushButton *b : {copy, close}) b->setAutoDefault(false);
    buttons->addWidget(toggle_);
    buttons->addWidget(wrap);
    buttons->addStretch(1);
    buttons->addWidget(copy);
    buttons->addWidget(close);
    layout->addLayout(buttons);
}

void ValueViewer::setValue(const QString &text) {
    two_ = false;
    primary_ = text;
    secondary_.clear();
    toggle_->hide();
    refresh();
}

void ValueViewer::setValues(const QString &primary, const QString &secondary,
                            const QString &toggleLabel) {
    two_ = true;
    primary_ = primary;
    secondary_ = secondary;
    toggle_->setText(toggleLabel);
    toggle_->show();
    refresh();
}

void ValueViewer::setFont(const QFont &font) { view_->setFont(font); }

QString ValueViewer::text() const { return view_->toPlainText(); }

void ValueViewer::refresh() {
    view_->setPlainText(two_ && !toggle_->isChecked() ? secondary_ : primary_);
}
