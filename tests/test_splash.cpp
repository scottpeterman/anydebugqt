// tests/test_splash.cpp
//
// The launch splash: the image compiled in and sized to the screen, the
// version and status drawn on it, OK and "Don't show this at startup", the
// splash becoming the main window's dialog, and settings.json's "splash" key
// (written as true, read as false, a non-bool refused, and set by the
// checkbox without disturbing the rest of the file). PYBENCHIDE_SHOT=/tmp/shot
// writes /tmp/shot-splash.png.
#include <QCheckBox>
#include <QCoreApplication>
#include <QFile>
#include <QKeyEvent>
#include <QMainWindow>
#include <QPointer>
#include <QPushButton>
#include <QGuiApplication>
#include <QImage>
#include <QPixmap>
#include <QScreen>

#include <cmath>

#include "appsettings.h"
#include "splash.h"
#include "testutil.h"
#include "venvutil.h"

TEST(splash_image_is_compiled_in_and_sized_to_the_screen) {
    const QPixmap px = Splash::image(QGuiApplication::primaryScreen());
    CHECK(!px.isNull());
    const QSizeF logical = px.deviceIndependentSize();
    CHECK(logical.width() <= 840.5);
    CHECK(logical.width() >= 200);
    // The picture's own 16:9-ish shape, kept.
    CHECK(std::abs(logical.width() / logical.height() - 1672.0 / 941.0) < 0.02);
}

TEST(splash_draws_the_version_and_the_status) {
    const QPixmap px = Splash::image(QGuiApplication::primaryScreen());
    if (px.isNull()) { CHECK(false); return; }
    Splash s(px, "9.9.9");
    s.show();
    const QImage before = s.picture()->grab().toImage();
    s.setStatus("Opening the project...");
    const QImage after = s.picture()->grab().toImage();
    // The status line changed the bottom-left corner and nothing else.
    const int h = after.height(), w = after.width();
    bool corner = false, lion = false;
    for (int y = int(h * 0.85); y < h; ++y)
        for (int x = 0; x < w / 3; ++x)
            if (before.pixel(x, y) != after.pixel(x, y)) corner = true;
    for (int y = 0; y < h / 2; ++y)
        for (int x = w / 2; x < w; ++x)
            if (before.pixel(x, y) != after.pixel(x, y)) lion = true;
    CHECK(corner);
    CHECK(!lion);
    const QString shot = qEnvironmentVariable("PYBENCHIDE_SHOT");
    if (!shot.isEmpty()) {
        after.save(shot + "-splash.png");
        s.grab().save(shot + "-splash-dialog.png");  // with the OK row
    }
    s.close();
}

TEST(settings_json_splash_key_defaults_on_and_can_be_turned_off) {
    SettingsFile sf;
    {
        // No file yet: the defaults are written, with "splash": true in them.
        QFile::remove(sf.path);
        AppSettings a;
        CHECK(a.load());
        CHECK(a.splash());
        QFile f(sf.path);
        CHECK(f.open(QIODevice::ReadOnly));
        CHECK(f.readAll().contains("\"splash\": true"));
    }
    sf.write(R"({"splash": false})");
    {
        AppSettings a;
        CHECK(a.load());
        CHECK(!a.splash());
    }
    sf.write(R"({"fonts": {}})");  // a file from before 0.4.0: on
    {
        AppSettings a;
        CHECK(a.load());
        CHECK(a.splash());
    }
    sf.write(R"({"splash": 2.5})");  // seconds
    {
        AppSettings a;
        CHECK(a.load());
        CHECK(a.splash());
        CHECK(a.splashSeconds() == 2.5);
    }
    sf.write(R"({"splash": 0})");  // zero seconds is off
    {
        AppSettings a;
        CHECK(a.load());
        CHECK(!a.splash());
    }
    sf.write(R"({"splash": true})");
    {
        AppSettings a;
        CHECK(a.load());
        CHECK(a.splashSeconds() == AppSettings::kSplashSeconds);
    }
    sf.write(R"({"splash": "no"})");
    {
        AppSettings a;
        QString err;
        CHECK(!a.load(&err));
        CHECK(err.contains("splash is not true, false or seconds"));
    }
    sf.write(R"({"splash": 90})");
    {
        AppSettings a;
        QString err;
        CHECK(!a.load(&err));
        CHECK(err.contains("0 to 30"));
    }
}

// --- OK and the window --------------------------------------------------------

TEST(splash_waits_for_ok_which_is_off_until_the_window_is_up) {
    const QPixmap px = Splash::image(QGuiApplication::primaryScreen());
    if (px.isNull()) { CHECK(false); return; }
    Splash s(px, "9.9.9");
    s.show();
    CHECK(!s.okButton()->isEnabled());
    CHECK(s.okButton()->text() == "OK");
    CHECK(!s.dontShowBox()->isChecked());
    pump(100);
    CHECK(s.isVisible());  // no timer takes it down
    s.close();
}

TEST(splash_becomes_the_windows_dialog_centred_on_it) {
    const QPixmap px = Splash::image(QGuiApplication::primaryScreen());
    if (px.isNull()) { CHECK(false); return; }
    QMainWindow w;
    w.resize(1000, 700);
    w.move(100, 80);
    auto *s = new Splash(px, "9.9.9");
    s->show();
    w.show();
    QPointer<Splash> alive(s);
    s->attachTo(&w);
    CHECK(s->parentWidget() == &w);
    CHECK(s->windowType() == Qt::Dialog);  // kept above the window by the WM
    CHECK(s->isModal());
    CHECK(s->isVisible());
    CHECK(s->okButton()->isEnabled());
    CHECK(s->okButton()->isDefault());
    const QPoint off = s->geometry().center() - w.frameGeometry().center();
    CHECK(std::abs(off.x()) <= 2 && std::abs(off.y()) <= 2);
    s->okButton()->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    CHECK(alive.isNull());  // deletes itself on OK
}

TEST(splash_dont_show_counts_on_ok_and_on_escape_and_not_unticked) {
    const QPixmap px = Splash::image(QGuiApplication::primaryScreen());
    if (px.isNull()) { CHECK(false); return; }
    QMainWindow w;
    w.show();
    int asked = 0;
    {
        auto *s = new Splash(px, "9.9.9");
        QObject::connect(s, &Splash::dontShowAgain, [&] { ++asked; });
        s->attachTo(&w);
        s->okButton()->click();  // unticked
    }
    CHECK_EQ(asked, 0);
    {
        auto *s = new Splash(px, "9.9.9");
        QObject::connect(s, &Splash::dontShowAgain, [&] { ++asked; });
        s->attachTo(&w);
        s->dontShowBox()->setChecked(true);
        s->okButton()->click();
    }
    CHECK_EQ(asked, 1);
    {
        auto *s = new Splash(px, "9.9.9");
        QObject::connect(s, &Splash::dontShowAgain, [&] { ++asked; });
        s->attachTo(&w);
        s->dontShowBox()->setChecked(true);
        QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QCoreApplication::sendEvent(s, &esc);
        CHECK(!s->isVisible());
    }
    CHECK_EQ(asked, 2);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

// --- writing "splash" ---------------------------------------------------------

TEST(settings_json_set_splash_changes_only_that_value) {
    SettingsFile sf;
    // Hand-written: two-space indents, an odd key order, a number for splash.
    const QByteArray before =
        "{\n"
        "  \"tools\": {\"python\": \"~/venvs/tools/bin/python\"},\n"
        "  \"splash\":   2.5,\n"
        "  \"fonts\": {\"editor\": {\"family\": \"JetBrains Mono\", \"size\": 13}}\n"
        "}\n";
    sf.write(before);
    AppSettings a;
    QString err;
    CHECK(a.load(&err));
    const bool set = a.setSplash(false, &err);
    if (!set) std::fprintf(stderr, "  setSplash: %s\n", qPrintable(err));
    CHECK(set);
    QByteArray want = before;
    want.replace("\"splash\":   2.5", "\"splash\":   false");
    CHECK(sf.read() == want);
    CHECK(!a.splash());
    AppSettings b;
    CHECK(b.load());
    CHECK(!b.splash());
    CHECK(b.toolsPython().endsWith("venvs/tools/bin/python"));
}

TEST(settings_json_set_splash_adds_the_key_when_missing) {
    SettingsFile sf;
    sf.write("{\n    \"fonts\": {}\n}\n");
    AppSettings a;
    CHECK(a.load());
    QString err;
    CHECK(a.setSplash(false, &err));
    CHECK(sf.read() == QByteArray("{\n    \"splash\": false,\n    \"fonts\": {}\n}\n"));

    sf.write("{\"fonts\": {}}");
    CHECK(a.setSplash(false, &err));
    AppSettings b;
    CHECK(b.load());
    CHECK(!b.splash());

    sf.write("{ }");
    CHECK(a.setSplash(false, &err));
    AppSettings c;
    CHECK(c.load());
    CHECK(!c.splash());
}

TEST(settings_json_set_splash_leaves_a_broken_file_alone) {
    SettingsFile sf;
    const QByteArray broken = "{\"fonts\": {,}";
    sf.write(broken);
    AppSettings a;
    QString err;
    CHECK(!a.setSplash(false, &err));
    CHECK(!err.isEmpty());
    CHECK(sf.read() == broken);
}

TEST(settings_json_set_splash_turns_it_back_on) {
    SettingsFile sf;
    sf.write("{\"splash\": false}");
    AppSettings a;
    CHECK(a.load());
    CHECK(a.setSplash(true));
    CHECK(sf.read() == QByteArray("{\"splash\": true}"));
    CHECK(a.splash());
}
