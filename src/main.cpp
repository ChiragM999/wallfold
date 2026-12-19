// SPDX-License-Identifier: GPL-3.0-or-later
#include "cli.h"
#include <QFutureWatcher>
#include <QtConcurrentRun>
#include <QFile>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QLibraryInfo>
#include <QLoggingCategory>
#include <QTemporaryDir>
#include <QSettings>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QTimer>
#include <cstdio>
#ifdef Q_OS_LINUX
#include <fcntl.h>
#endif

static void setDefault(const char *name, const QByteArray &value)
{
    if (!qEnvironmentVariableIsSet(name))
        qputenv(name, value);
}

static void stage(const char *name)
{
    if (qEnvironmentVariableIntValue("WALLFOLD_BENCH") == 1)
        std::fprintf(stderr, "STAGE %s %lld\n", name, QDateTime::currentMSecsSinceEpoch());
}

using namespace wallfold;

#ifdef Q_OS_LINUX
// Limit eager image-format and theme loading. A concurrent first launch can win the rename.
static void trimPlugins()
{
    if (qEnvironmentVariableIsSet("QT_PLUGIN_PATH") || qEnvironmentVariableIsSet("QT_QPA_PLATFORM_PLUGIN_PATH"))
        return;
    const auto cache = Config::cachePath();
    const auto target = cache + "/qt-plugins-" QT_VERSION_STR;
    const auto source = QLibraryInfo::path(QLibraryInfo::PluginsPath);
    const QStringList names{"platforms", "platforminputcontexts", "xcbglintegrations",
                            "egldeviceintegrations", "wayland-shell-integration",
                            "wayland-graphics-integration-client", "wayland-decoration-client",
                            "imageformats/libqjpeg.so", "imageformats/libqwebp.so"};
    const auto matches = [&] {
        for (const auto &name : names) {
            const auto plugin = source + '/' + name;
            const QFileInfo link(target + '/' + name);
            const bool present = QFileInfo::exists(plugin);
            if (link.exists() != present || (present ? link.symLinkTarget() != plugin : link.isSymLink()))
                return false;
        }
        return QFileInfo(target + "/platforms").isDir();
    };
    if (!matches()) {
        if (!QDir().mkpath(cache))
            return;
        QTemporaryDir temp(cache + "/plugins-XXXXXX");
        if (!temp.isValid() || !QDir().mkdir(temp.filePath("imageformats")))
            return;
        for (const auto &name : names) {
            const auto plugin = source + '/' + name;
            if (QFileInfo::exists(plugin) && !QFile::link(plugin, temp.filePath(name)))
                return;
        }
        if (!QFileInfo(temp.filePath("platforms")).isDir())
            return;
        if (QDir().rename(temp.path(), target))
            temp.setAutoRemove(false);
        else if (!matches()) {
            // Exchange whole directories so another starting process never sees a partial cache.
            if (renameat2(AT_FDCWD, QFile::encodeName(temp.path()).constData(),
                          AT_FDCWD, QFile::encodeName(target).constData(), RENAME_EXCHANGE) != 0)
                return;
            if (QFileInfo(temp.path()).isSymLink())
                temp.setAutoRemove(false);
        }
        if (!matches())
            return;
    }
    QCoreApplication::setLibraryPaths({target});
}
#endif

static bool loadPicker(QGuiApplication &app, QQmlApplicationEngine &engine, const Config *config)
{
    if (config)
        engine.setInitialProperties({{"intervals", config->intervals}});
    engine.load(QUrl(QStringLiteral("qrc:/qt/qml/Wallfold/Picker.qml")));
    if (engine.rootObjects().isEmpty())
        return false;
    if (config) {
        // Quit events can close top-level windows. End only the event loop until apply finishes.
        QObject::disconnect(&engine, &QQmlEngine::quit, &app, nullptr);
        // The fade can ask to quit twice; only the first ends the loop, later ones are ignored.
        QObject::connect(&engine, &QQmlEngine::quit, &app, [&app, done = false]() mutable {
            if (!done) {
                done = true;
                app.exit();
            }
        }, Qt::QueuedConnection);
    }
    stage("loaded");

    if (qEnvironmentVariableIntValue("WALLFOLD_BENCH") == 1) {
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        if (!window)
            return false;
        QObject::connect(window, &QQuickWindow::frameSwapped, &app, [&] {
            // Wall-clock ms, so the bench can time both pickers from the same shell timestamp.
            std::fprintf(stderr, "FIRST_FRAME %lld\n", QDateTime::currentMSecsSinceEpoch());
            QTimer::singleShot(1500, &app, &QCoreApplication::quit);
        }, Qt::SingleShotConnection);
    }
    return true;
}

static int runPicker(int &argc, char **argv, const Config *config)
{
    const auto directory = config ? config->covers.directory : Config::cachePath() + "/covers";
    const auto pipeline = (directory + "/pipeline.bin").toUtf8();
    setDefault("QML_XHR_ALLOW_FILE_READ", "1");
    setDefault("QML_XHR_ALLOW_FILE_WRITE", "1");
    setDefault("QSG_TRANSIENT_IMAGES", "1");
    setDefault("QSG_RHI_PIPELINE_CACHE_LOAD", pipeline);
    setDefault("QSG_RHI_PIPELINE_CACHE_SAVE", pipeline);
    // The picker reads and writes local JSON through XMLHttpRequest, which probes for TLS
    // plugins the trimmed plugin folder leaves out. Nothing here uses the network.
    QLoggingCategory::setFilterRules(QStringLiteral("qt.network.ssl.warning=false"));

    QGuiApplication app(argc, argv);
#ifdef Q_OS_LINUX
    // Without the platform theme Qt uses the fontconfig default, so take Plasma's UI font from
    // its settings file directly. Other desktops get the fontconfig default.
    if (qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(':').contains("KDE", Qt::CaseInsensitive)) {
        const QSettings kde(Config::configHome() + "/kdeglobals", QSettings::IniFormat);
        const QStringList font = kde.value("General/font").toStringList();
        if (!font.isEmpty() && !font.first().isEmpty())
            app.setFont(QFont(font.first()));
    }
#endif
    stage("app");
    QQmlApplicationEngine engine;
    if (!config || (QFileInfo(config->picker()).size() && QFileInfo(config->lists()).size())) {
        if (!loadPicker(app, engine, config))
            return 1;
        const int result = app.exec();
        if (result || !config)
            return result;
    } else {
        // A cold start has no album model yet. Present the window before touching the collection.
        QQmlComponent splash(&engine);
        splash.setData(R"(
            import QtQuick
            Window {
                flags: Qt.FramelessWindowHint
                color: "#0d0f12"
                Text { anchors.centerIn: parent; text: "Preparing wallpaper albums..."; color: "white" }
            }
        )", QUrl());
        QScopedPointer<QQuickWindow> loading(qobject_cast<QQuickWindow *>(splash.create()));
        if (!loading) {
            std::fprintf(stderr, "wallfold: %s\n", qPrintable(splash.errorString()));
            return 1;
        }
        QFutureWatcher<QString> ready;
        QObject::connect(loading.data(), &QQuickWindow::frameSwapped, &ready, [&] {
            ready.setFuture(QtConcurrent::run([c = *config]() -> QString {
                try {
                    refresh(c, scan(c), State::load(c.state));
                    return {};
                } catch (const std::exception &error) {
                    return QString::fromUtf8(error.what());
                }
            }));
        }, Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
        QObject::connect(&ready, &QFutureWatcher<QString>::finished, &app, [&] {
            if (!ready.result().isEmpty()) {
                std::fprintf(stderr, "wallfold: %s\n", qPrintable(ready.result()));
                app.exit(1);
            } else if (!loadPicker(app, engine, config)) {
                app.exit(1);
            } else {
                loading->hide();
            }
        });
        loading->showFullScreen();
        const int result = app.exec();
        ready.waitForFinished();
        if (result)
            return result;
    }
    const auto hide = [] {
        for (QWindow *window : QGuiApplication::topLevelWindows())
            window->hide();
        QCoreApplication::processEvents();
    };
    auto hideOnFailure = qScopeGuard(hide);
    return runCommand(*config, {"picked"}, [&] {
        hide();
        hideOnFailure.dismiss();
    });
}

int main(int argc, char **argv)
{
    const auto command = argc > 1 ? QByteArray(argv[1]) : QByteArray();
    if (command == "--help" || command == "-h") {
        std::fputs(R"(Usage: wallfold <command>

  pick          Browse albums and preview wallpapers
  next          Set the next wallpaper in the shuffled album
  prev          Go back in wallpaper history
  album [name]  Shuffle an album, or open the picker without a name
  index         Create missing image copies and refresh the picker
  prepare       Refresh the picker and start missing copies in the background
  slideshow     Show slideshow status
  slideshow on [interval]  Start or restart (10s to 7d, e.g. 30s, 5m or 1d)
  slideshow off Stop automatic changes
  -h, --help    Show this help
  --version     Show the version
)", stdout);
        return 0;
    }
    if (command == "--version") {
        std::puts("wallfold " WALLFOLD_VERSION);
        return 0;
    }
    stage("main");
#ifdef Q_OS_LINUX
    // Background runs have no window, and must not replace the plugin cache under an open picker.
    if (command != "--slide" && command != "--copies")
        trimPlugins();
#endif
    try {
        if (QFileInfo(QString::fromLocal8Bit(argv[0])).fileName() == "wallfold-picker")
            return runPicker(argc, argv, nullptr);

        bool pick = command == "pick" || (command == "album" && argc == 2);
#ifdef Q_OS_MACOS
        // Finder launches the bundle without a subcommand.
        pick = pick || argc == 1;
#endif
        const bool slideshow = command == "slideshow";
        if (slideshow && argc > 2) {
            const QByteArray action(argv[2]);
            const bool interval = argc == 4 && parseInterval(QString::fromLocal8Bit(argv[3]));
            if (!(action == "off" && argc == 3) && !(action == "on" && (argc == 3 || interval))) {
                std::fputs("Usage: wallfold slideshow [on [interval] | off] (10s to 7d)\n", stderr);
                return 2;
            }
        }
        if ((!pick && !slideshow && command != "--slide" && command != "index" && command != "prepare" && command != "next"
             && command != "prev" && command != "picked" && command != "--copies")
            || (argc > 2 && command != "album" && !slideshow)) {
            std::fputs("Usage: wallfold next | prev | album [name] | index | prepare | pick | slideshow | --help\n", stderr);
            return 2;
        }
        const auto config = Config::load(!slideshow && command != "--slide");
        if (pick) {
            QDir().mkpath(config.covers.directory);
            QFile result(config.result());
            if (!result.open(QIODevice::WriteOnly | QIODevice::Truncate))
                throw std::runtime_error(result.errorString().toStdString());
            result.close();
            auto path = QFile::encodeName(config.picker());
            char *pickerArgs[] = {argv[0], path.data(), nullptr};
            int count = 2;
            return runPicker(count, pickerArgs, &config);
        }
        QCoreApplication app(argc, argv);
        return runCommand(config, app.arguments().mid(1));
    } catch (const std::exception &error) {
        std::fprintf(stderr, "wallfold: %s\n", error.what());
        return 1;
    }
}
