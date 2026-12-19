// src/splash.cpp
#include "splash.h"

#include <QApplication>
#include <QPainter>
#include <QPointer>
#include <QScreen>
#include <QTimer>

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

Splash::Splash(const QPixmap &pixmap, const QString &version)
    : QSplashScreen(pixmap), version_(version) {
    shown_.start();
}

void Splash::setStatus(const QString &text) {
    status_ = text;
    repaint();  // painted now: the work that follows blocks the event loop
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
}

void Splash::finishAfter(QWidget *w, int minMs) {
    const int wait = std::max(0, minMs - int(shown_.elapsed()));
    QPointer<QWidget> guard(w);
    QTimer::singleShot(wait, this, [this, guard] {
        if (guard) finish(guard);
        else close();
    });
}

void Splash::drawContents(QPainter *p) {
    const QSizeF size = pixmap().deviceIndependentSize();
    const qreal w = size.width(), h = size.height();
    p->setRenderHint(QPainter::TextAntialiasing);

    QFont f = font();
    f.setPixelSize(std::max(11, int(h * 0.032)));
    p->setFont(f);
    p->setPen(kVersionColor);
    p->drawText(QPointF(w * kLeft, h * kVersionY), QStringLiteral("Version %1").arg(version_));

    if (!status_.isEmpty()) {
        f.setPixelSize(std::max(10, int(h * 0.026)));
        p->setFont(f);
        p->setPen(kStatusColor);
        p->drawText(QPointF(w * kLeft, h * kStatusY), status_);
    }
}

void Splash::mousePressEvent(QMouseEvent *) { hide(); }  // a click dismisses it, as usual
