// src/splash.h
//
// The launch splash: the mountain lion with the PyBenchIDE wordmark
// (resources/splash.png, compiled in), the version under the tagline, and
// what the app is doing at the bottom left, both in the dark half of the
// picture where they read.
//
// Sized to the screen: 840 points wide, or 60% of the screen on a small one
// (a Pi's 7" panel), drawn from the full 1672 px image so it is sharp on a
// Retina display. Up for 4 seconds, or "splash": <seconds> in settings.json;
// off with "splash": false or --no-splash. A click dismisses it.
#pragma once

#include <QElapsedTimer>
#include <QSplashScreen>

class Splash : public QSplashScreen {
public:
    // Null pixmap if the resource is missing, which a build never ships
    // without; then nothing is shown.
    static QPixmap image(QScreen *screen);

    explicit Splash(const QPixmap &pixmap, const QString &version);

    // The line at the bottom left, painted at once (no event loop needed).
    void setStatus(const QString &text);
    // Closes once `w` is up, but not before `minMs` since the splash first
    // showed, so a fast start does not flash it.
    void finishAfter(QWidget *w, int minMs);

protected:
    void drawContents(QPainter *painter) override;
    void mousePressEvent(QMouseEvent *e) override;

private:
    QString version_;
    QString status_;
    QElapsedTimer shown_;
};
