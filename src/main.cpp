#include <QQuickWebEngineProfile>
#include <QtWebEngineQuick/qtwebenginequickglobal.h>
#include <QCommandLineParser>
#include <QDir>

#include <QGuiApplication>
#include <QIcon>
#include <QKeySequence>
#include <QLocale>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <optional>

#include "backend.h"
#include "theme.h"

int main(int argc, char *argv[]) {
    if (qEnvironmentVariable("QT_QPA_PLATFORM") == "offscreen" && qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT")) {
        qputenv("QT_QUICK_BACKEND", "software");
        qputenv("QTWEBENGINE_CHROMIUM_FLAGS", "--disable-gpu");
    }
    QLocale::setDefault(QLocale::English);
    QtWebEngineQuick::initialize();
    QGuiApplication app(argc, argv);
    // Wayland captures and resizes can lose Chromium's GPU raster context and leave the page blank.
    if (app.platformName().startsWith("wayland") && qEnvironmentVariableIsEmpty("QTWEBENGINE_CHROMIUM_FLAGS"))
        qputenv("QTWEBENGINE_CHROMIUM_FLAGS", "--disable-gpu-rasterization");
    app.setOrganizationName("teleprompter");
    app.setApplicationName("teleprompter");
    app.setApplicationVersion("0.1.0");

    // Matches the window to teleprompter.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("teleprompter");
    app.setWindowIcon(QIcon::fromTheme("teleprompter", QIcon(":/teleprompter.svg")));

    QQuickStyle::setStyle("Material");

    // A look for a screenshot starts from the real settings and changes only a copy.
    std::optional<QTemporaryDir> lookSettings;
    if (!qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT")) {
        lookSettings.emplace();
        QDir(lookSettings->path()).mkdir("teleprompter");
        QFile::copy(QSettings().fileName(), lookSettings->filePath("teleprompter/teleprompter.conf"));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, lookSettings->path());
    }

    Theme theme;
    Backend backend;
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument("path", "Markdown, source file or directory", "[path ...]");
    parser.process(app);
    // A screenshot of a given file shows only that file, not the saved tabs.
    const bool fileOnly = !parser.positionalArguments().isEmpty() && !qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT");
    const bool restored = !fileOnly && backend.restore();
    if (!parser.positionalArguments().isEmpty()) {
        QList<QUrl> urls;
        for (const auto &path : parser.positionalArguments()) urls.append(QUrl::fromLocalFile(path));
        backend.openUrls(urls);
    } else if (!restored) {
        QDir bin(app.applicationDirPath());
        auto path = bin.filePath("../share/teleprompter/examples/01-Functions.md");
        if (!QFileInfo::exists(path)) path = bin.filePath("../examples/01-Functions.md");
        backend.open(path);
    }

    QQuickWebEngineProfile::defaultProfile()->setUrlRequestInterceptor(&backend);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                const auto matches = [&](const QVariant &sequence) { return !key.isEmpty() && QKeySequence(sequence.toString()) == key; };
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()) {
                        const auto sequences = shortcut->property("sequences").toList() << shortcut->property("sequence");
                        if (std::none_of(sequences.cbegin(), sequences.cend(), matches)) continue;
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
