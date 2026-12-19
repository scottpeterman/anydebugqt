// tests/test_splash.cpp
//
// The launch splash: the image compiled in and sized to the screen, the
// version and status drawn on it, and settings.json's "splash" key (written
// as true, read as false, a non-bool refused). PYBENCHIDE_SHOT=/tmp/shot writes
// /tmp/shot-splash.png.
#include <QFile>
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
    const QImage before = s.grab().toImage();
    s.setStatus("Opening the project...");
    const QImage after = s.grab().toImage();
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
    if (!shot.isEmpty()) after.save(shot + "-splash.png");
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
