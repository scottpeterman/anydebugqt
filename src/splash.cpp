// src/splash.cpp
#include "splash.h"

#include <QApplication>
#include <QCheckBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QPushButton>
#include <QVBoxLayout>
#include <QPainter>
#include <QScreen>

#include <algorithm>

// The image lives in pybenchide_lib, a static library, and a static library's
// resources are linked in only when something asks for them by name.
static void initSplashResource() { Q_INIT_RESOURCE(resources); }

namespace {
// Where the text goes, as fractions of the picture: under the tagline
// ("Python Development Workbench" ends about 46% down), and near the bottom,
// both left of the lion.
constexpr qreal kLeft = 0.043;
constexpr qreal kVersionY = 0.515;
constexpr qreal kStatusY = 0.925;
const QColor kVersionColor(0x8f, 0xe8, 0xe0);  // the tagline's teal, a step down
const QColor kStatusColor(0x6f, 0x8f, 0x92);   // quieter still
}  // namespace

QPixmap Splash::image(QScreen *screen) {
    initSplashResource();
    QPixmap src(QStringLiteral(":/splash.png"));
    if (src.isNull()) return src;
    const qreal dpr = screen ? screen->devicePixelRatio() : 1.0;
    const int avail = screen ? screen->availableGeometry().width() : 1280;
    const int logical = std::min(840, int(avail * 0.6));
    QPixmap px = src.scaledToWidth(int(logical * dpr), Qt::SmoothTransformation);
    px.setDevicePixelRatio(dpr);
    return px;
}

// The picture: the image with the version and the status drawn on it.
class Splash::Picture : public QWidget {
public:
    Picture(const QPixmap &px, Splash *owner) : QWidget(owner), pixmap_(px), owner_(owner) {
        setFixedSize(px.deviceIndependentSize().toSize());
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        QPainter *p = &painter;
        p->drawPixmap(0, 0, pixmap_);

        const QSizeF size = pixmap_.deviceIndependentSize();
        const qreal w = size.width(), h = size.height();
        p->setRenderHint(QPainter::TextAntialiasing);

        QFont f = owner_->font();
        f.setPixelSize(std::max(11, int(h * 0.032)));
        p->setFont(f);
        p->setPen(kVersionColor);
        p->drawText(QPointF(w * kLeft, h * kVersionY), QStringLiteral("Version %1").arg(owner_->version_));

        if (!owner_->status_.isEmpty()) {
            f.setPixelSize(std::max(10, int(h * 0.026)));
            p->setFont(f);
            p->setPen(kStatusColor);
            p->drawText(QPointF(w * kLeft, h * kStatusY), owner_->status_);
        }
    }

private:
    QPixmap pixmap_;
    Splash *owner_;
};

Splash::Splash(const QPixmap &pixmap, const QString &version, QWidget *parent)
    : QDialog(parent, Qt::SplashScreen | Qt::FramelessWindowHint), version_(version) {
    setObjectName("splash");
    picture_ = new Picture(pixmap, this);
    dontShow_ = new QCheckBox(tr("Don't show this at startup"), this);
    dontShow_->setObjectName("splashDontShow");
    ok_ = new QPushButton(tr("OK"), this);
    ok_->setObjectName("splashOk");
    ok_->setDefault(true);
    ok_->setEnabled(false);  // until the window is up: attachTo()
    connect(ok_, &QPushButton::clicked, this, &QDialog::accept);

    auto *row = new QHBoxLayout;
    row->setContentsMargins(12, 8, 12, 10);
    row->addWidget(dontShow_);
    row->addStretch(1);
    row->addWidget(ok_);
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(0);
    col->addWidget(picture_);
    col->addLayout(row);
    col->setSizeConstraint(QLayout::SetFixedSize);

    // Its own window while the main one is built: the middle of the screen.
    adjustSize();
    if (QScreen *screen = QGuiApplication::primaryScreen())
        move(screen->availableGeometry().center() - rect().center());

    // The checkbox counts however the splash is closed: OK, Enter or Escape.
    connect(this, &QDialog::finished, this, [this] {
        if (dontShow_->isChecked()) emit dontShowAgain();
    });
}

void Splash::setStatus(const QString &text) {
    status_ = text;
    picture_->repaint();  // painted now: the work that follows blocks the event loop
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
}

void Splash::attachTo(QWidget *window) {
    const bool wasVisible = isVisible();
    // Reparenting hides it; it comes back as the window's own dialog, which
    // the window manager keeps above the window.
    setParent(window, Qt::Dialog | Qt::FramelessWindowHint);
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowModality(Qt::ApplicationModal);
    adjustSize();
    if (window) {
        const QRect w = window->frameGeometry();
        move(w.center() - rect().center());
    }
    ok_->setEnabled(true);
    if (wasVisible || window) {
        show();
        raise();
        activateWindow();
    }
    ok_->setFocus(Qt::OtherFocusReason);
}

QWidget *Splash::picture() const { return picture_; }
