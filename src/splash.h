// src/splash.h
//
// The launch splash: the mountain lion with the PyBenchIDE wordmark
// (resources/splash.png, compiled in), the version under the tagline, and
// what the app is doing at the bottom left, both in the dark half of the
// picture where they read. Under the picture, "Don't show this at startup"
// and OK.
//
// Sized to the screen: 840 points wide, or 60% of the screen on a small one
// (a Pi's 7" panel), drawn from the full 1672 px image so it is sharp on a
// Retina display.
//
// It stays until OK (or Enter, or Escape), not on a timer. While the window
// is being built it is a window of its own; once the main window is up,
// attachTo() makes it a dialog of that window. A window manager keeps a
// window's dialogs above it, so the main window appearing cannot cover the
// splash -- which a plain splash screen relies on "stay on top" for, and
// which the Chromebook's Linux (Sommelier) does not honour: there the splash
// was up for its full time, behind the window.
//
// Off with "splash": false in settings.json (the checkbox writes it) or
// --no-splash.
#pragma once

#include <QDialog>
#include <QPixmap>

class QCheckBox;
class QPushButton;

class Splash : public QDialog {
    Q_OBJECT

public:
    // Null pixmap if the resource is missing, which a build never ships
    // without; then nothing is shown.
    static QPixmap image(QScreen *screen);

    explicit Splash(const QPixmap &pixmap, const QString &version, QWidget *parent = nullptr);

    // The line at the bottom left, painted at once (no event loop needed).
    void setStatus(const QString &text);
    QString status() const { return status_; }

    // The main window is up: become its dialog, centred on it, modal, with
    // OK enabled and focused. The window owns the splash from here, and it
    // deletes itself when closed.
    void attachTo(QWidget *window);

    // The picture with the version and status on it, without the row under
    // it. For tests.
    QWidget *picture() const;
    QCheckBox *dontShowBox() const { return dontShow_; }
    QPushButton *okButton() const { return ok_; }

signals:
    // OK with "Don't show this at startup" ticked.
    void dontShowAgain();

private:
    class Picture;
    Picture *picture_ = nullptr;
    QCheckBox *dontShow_ = nullptr;
    QPushButton *ok_ = nullptr;
    QString version_;
    QString status_;
};
