// src/evaluatedialog.cpp
#include "evaluatedialog.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QShortcut>
#include <QTreeWidget>
#include <QVBoxLayout>

EvaluateDialog::EvaluateDialog(QWidget *parent) : QDialog(parent) {
    setObjectName("evaluateDialog");
    setWindowTitle(tr("Evaluate Expression"));
    setModal(false);
    resize(640, 420);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(tr("Expression:"), this));

    box_ = new QComboBox(this);
    box_->setObjectName("evaluateExpression");
    box_->setEditable(true);
    // History is managed here, most recent first; Qt's own insert-on-Enter
    // would add duplicates at the bottom.
    box_->setInsertPolicy(QComboBox::NoInsert);
    box_->setMaxCount(kHistoryMax);
    box_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box_->setMinimumContentsLength(40);
    layout->addWidget(box_);

    tree_ = new QTreeWidget(this);
    tree_->setObjectName("evaluateResult");
    tree_->setColumnCount(3);
    tree_->setHeaderLabels({tr("Name"), tr("Value"), tr("Type")});
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    tree_->header()->resizeSection(0, 220);
    tree_->setUniformRowHeights(true);
    layout->addWidget(tree_, 1);

    auto *buttons = new QHBoxLayout;
    watchButton_ = new QPushButton(tr("Add to Watches"), this);
    watchButton_->setObjectName("evaluateAddWatch");
    evalButton_ = new QPushButton(tr("Evaluate"), this);
    evalButton_->setObjectName("evaluateButton");
    auto *close = new QPushButton(tr("Close"), this);
    // Enter belongs to the expression field: with a default button it would
    // evaluate twice, once from the field and once from the button.
    for (QPushButton *b : {watchButton_, evalButton_, close}) {
        b->setAutoDefault(false);
        b->setDefault(false);
    }
    buttons->addWidget(watchButton_);
    buttons->addStretch(1);
    buttons->addWidget(evalButton_);
    buttons->addWidget(close);
    layout->addLayout(buttons);

    connect(box_->lineEdit(), &QLineEdit::returnPressed, this,
            [this] { Q_EMIT evaluateRequested(expression()); });
    connect(evalButton_, &QPushButton::clicked, this,
            [this] { Q_EMIT evaluateRequested(expression()); });
    connect(watchButton_, &QPushButton::clicked, this,
            [this] { Q_EMIT addWatchRequested(expression()); });
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    // PyCharm's Add to Watches: Shift+Cmd+Enter. Qt::CTRL is Cmd on a Mac.
    for (const auto key : {Qt::Key_Return, Qt::Key_Enter}) {
        auto *sc = new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | key), this);
        connect(sc, &QShortcut::activated, this,
                [this] { Q_EMIT addWatchRequested(expression()); });
    }
}

QString EvaluateDialog::expression() const { return box_->currentText().trimmed(); }

void EvaluateDialog::setExpression(const QString &text) {
    box_->setCurrentIndex(-1);
    box_->setEditText(text);
    box_->lineEdit()->selectAll();
    box_->setFocus(Qt::OtherFocusReason);
}

void EvaluateDialog::setHistory(const QStringList &history) {
    const QString text = box_->currentText();
    box_->clear();
    box_->addItems(history.mid(0, kHistoryMax));
    box_->setCurrentIndex(-1);
    box_->setEditText(text);
}

QStringList EvaluateDialog::history() const {
    QStringList out;
    for (int i = 0; i < box_->count(); ++i) out << box_->itemText(i);
    return out;
}

void EvaluateDialog::remember(const QString &expression) {
    const QString e = expression.trimmed();
    if (e.isEmpty()) return;
    QStringList h = history();
    h.removeAll(e);
    h.prepend(e);
    setHistory(h);
    box_->setEditText(e);
}
