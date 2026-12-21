// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/core.h"
#include <QImage>
#include <QJsonArray>
#include <QProcess>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

using namespace wallfold;

class FakeSetter : public Setter {
public:
    QStringList applied;
    void apply(const QString &path) override { applied.append(path); }
};

class CoreTests : public QObject {
    Q_OBJECT
    const QDir home{QDir::homePath()};

    QString iniPath() const { return qEnvironmentVariable("XDG_CONFIG_HOME") + "/wallfold/config.ini"; }

    void write(const QString &path, const QByteArray &data = {})
    {
        QVERIFY(QDir().mkpath(QFileInfo(path).path()));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write(data), data.size());
    }
    const Collection collection{{All, "Sky"}, {{All, {"a", "b", "c"}}, {"Sky", {"a", "b"}}}};

private slots:
    void init()
    {
        const auto dir = home.filePath(QString("config/") + QTest::currentTestFunction());
        QVERIFY(qputenv("XDG_CONFIG_HOME", dir.toUtf8()));
    }

    void cliInfo_data()
    {
        QTest::addColumn<QString>("option");
        QTest::newRow("help") << QString("--help");
        QTest::newRow("short help") << QString("-h");
        QTest::newRow("version") << QString("--version");
    }

    void cliInfo()
    {
        QFETCH(QString, option);
        write(iniPath(), "[paths]\nroot=/\n");
        QProcess process;
        process.start(WALLFOLD_BINARY, {option});
        QVERIFY2(process.waitForFinished(5000), qPrintable(process.errorString()));
        QCOMPARE(process.exitStatus(), QProcess::NormalExit);
        QCOMPARE(process.exitCode(), 0);
        const auto output = process.readAllStandardOutput();
        if (option == "--version") {
            QCOMPARE(output, QByteArray("wallfold " WALLFOLD_VERSION "\n"));
        } else {
            for (const auto *word : {"Usage: wallfold", "next", "prev", "album [name]", "pick", "index", "prepare", "slideshow"})
                QVERIFY(output.contains(word));
            QVERIFY(!output.contains("picked"));
            QVERIFY(!output.contains("--copies"));
            QVERIFY(!output.contains("--slide"));
        }
    }

    void invalidCommand()
    {
        for (const QStringList &args : QList<QStringList>{{"unknown"}, {"-V"}, {"index", "--bad"},
                                                         {"slideshow", "bad"}, {"slideshow", "on", "8d"},
                                                         {"slideshow", "off", "5m"}, {"--slide", "extra"}
#ifndef Q_OS_MACOS
                                                         , {}
#endif
             }) {
            QProcess process;
            process.start(WALLFOLD_BINARY, args);
            QVERIFY(process.waitForFinished(5000));
            QCOMPARE(process.exitCode(), 2);
            QVERIFY(process.readAllStandardError().startsWith("Usage: wallfold"));
            QVERIFY(!QFileInfo::exists(iniPath()));
        }
    }

    void relativeXdgHomes()
    {
        const auto config = qgetenv("XDG_CONFIG_HOME");
        const auto cache = qgetenv("XDG_CACHE_HOME");
        const auto state = qgetenv("XDG_STATE_HOME");
        const auto restore = qScopeGuard([&] {
            qputenv("XDG_CONFIG_HOME", config);
            qputenv("XDG_CACHE_HOME", cache);
            qputenv("XDG_STATE_HOME", state);
        });
        for (const auto *name : {"XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME"})
            QVERIFY(qputenv(name, "relative"));
        QCOMPARE(Config::configHome(), home.filePath(".config"));
        write(home.filePath(".config/wallfold/config.ini"), "[paths]\nroot=~/images\n");
        const auto c = Config::load();
        QCOMPARE(c.root, home.filePath("images"));
#ifndef Q_OS_MACOS
        QCOMPARE(c.state, home.filePath(".local/state/wallfold/state.json"));
        QCOMPARE(c.covers.directory, home.filePath(".cache/wallfold/covers"));
#endif
    }

    void unknownBackend()
    {
        write(iniPath(), "[paths]\nroot=~/images\n[setter]\nbackend=typo\n");
        try {
            Config::load();
            QFAIL("expected config failure");
        } catch (const std::runtime_error &error) {
            QVERIFY(QString::fromUtf8(error.what()).contains("setter/backend: unknown backend 'typo'"));
        }
    }

    void configDefaults()
    {
        write(iniPath(), "[paths]\nroot=\"~/Forest, Fog\"\n");
        const auto c = Config::load();
        QCOMPARE(c.root, home.filePath("Forest, Fog"));
        QCOMPARE(c.albumSource, "folders");
        QCOMPARE(c.tags, c.root + "/wallfold-tags.json");
#ifdef Q_OS_MACOS
        const auto cache = home.filePath("Library/Caches/wallfold");
        QCOMPARE(c.state, home.filePath("Library/Application Support/wallfold/state.json"));
#else
        const auto cache = home.filePath("cache/wallfold");
        QCOMPARE(c.state, home.filePath("state/wallfold/state.json"));
#endif
        QCOMPARE(c.previews.directory, cache + "/previews");
        QCOMPARE(c.screens.directory, cache + "/screens");
        QCOMPARE(c.covers.directory, cache + "/covers");
        QCOMPARE(c.defaultFormat, "auto");
        QVERIFY(c.formats.isEmpty());
        QVERIFY(c.backend.isEmpty());
        QVERIFY(c.command.isEmpty());
        for (const auto *value : {"relative", "", "/Forest, Fog"}) {
            write(iniPath(), QByteArray("[paths]\nroot=") + value + "\n");
            QVERIFY_EXCEPTION_THROWN(Config::load(), std::runtime_error);
        }
    }

#ifndef Q_OS_MACOS
    void discoveryBounds()
    {
        QTemporaryDir parent;
        QVERIFY(parent.isValid());
        const auto user = parent.filePath("user");
        write(user + "/project/icon.png");
        write(parent.filePath("outside.jpg"));
        QVERIFY(qputenv("HOME", user.toUtf8()));
        const auto restoreHome = qScopeGuard([&] { qputenv("HOME", home.path().toUtf8()); });
        QCOMPARE(QDir::homePath(), user);
        const auto dirs = Config::configHome() + "/user-dirs.dirs";
        write(dirs, "XDG_PICTURES_DIR=\"$HOME/\"\n");
        QVERIFY(discoverRoot({}).isEmpty());
        QVERIFY(QFile::link(parent.path(), user + "/ancestor"));
        write(dirs, "XDG_PICTURES_DIR=\"$HOME/ancestor\"\n");
        QVERIFY(discoverRoot({}).isEmpty());
        QVERIFY(QFile::link(user, user + "/Wallpapers"));
        write(dirs, "XDG_PICTURES_DIR=\"$HOME/Photos\"\n");
        const auto pictures = user + "/Photos";
        write(pictures + "/a/b/c/d/deep.jpg");
        for (int i = 0; i < 1999; ++i)
            write(pictures + "/a/b/c/" + QString::number(i) + ".png");
        write(pictures + "/.hidden.webp");
        QCOMPARE(discoverRoot({}), pictures);
        write(pictures + "/a/b/c/d/e/extra.webp");
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, discoverRoot({}));
        QVERIFY_EXCEPTION_THROWN(Config::load(), std::runtime_error);
        QVERIFY(!QFileInfo::exists(iniPath()));
        write(pictures + "/Wallpapers/image.jpg");
        QCOMPARE(discoverRoot({}), pictures + "/Wallpapers");
    }

    void discovery()
    {
        const auto pictures = home.filePath("Photos");
        write(home.filePath("config/discovery/user-dirs.dirs"), "XDG_PICTURES_DIR=\"$HOME/Photos\"\n");
        QCOMPARE(QStandardPaths::writableLocation(QStandardPaths::PicturesLocation), pictures);
        QVERIFY_EXCEPTION_THROWN(Config::load(), std::runtime_error);
        QVERIFY(!QFileInfo::exists(iniPath()));
        write(pictures + "/Wallpapers/.hidden/a.jpg");
        write(pictures + "/Wallpapers/.deep.png");
        write(pictures + "/loose.jpeg");
        QCOMPARE(Config::load().root, pictures);
        QVERIFY(QFileInfo::exists(iniPath()));
        write(home.filePath("Wallpapers/a.jpg"));
        QCOMPARE(discoverRoot({}), home.filePath("Wallpapers"));
        write(home.filePath("Pictures/Wallpapers/a.png"));
        QCOMPARE(discoverRoot({}), home.filePath("Pictures/Wallpapers"));
        write(pictures + "/Wallpapers/a/b/c/d/image.WEBP");
        QCOMPARE(Config::load().root, pictures);
        write(iniPath(), "[covers]\nquality=71\n[setter]\nbackend=mate\ncommand=tool --file={path}\n");
        const auto c = Config::load();
        QCOMPARE(c.root, pictures + "/Wallpapers");
        QSettings saved(iniPath(), QSettings::IniFormat);
        QCOMPARE(saved.value("paths/root").toString(), c.root);
        QCOMPARE(saved.value("covers/quality").toInt(), 71);
        QCOMPARE(c.backend, "mate");
        QCOMPARE(c.command, "tool --file={path}");
    }
#endif

    void commandQuotes()
    {
        write(iniPath(), "[paths]\nroot=~/images\n[setter]\ncommand=tool -i '{path}'\n");
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, Config::load());
        write(iniPath(), R"([paths]
root=~/images
[setter]
command=tool -i \"{path}\"
)");
        QCOMPARE(Config::load().command, R"(tool -i "{path}")");
    }

    void apostropheInCommand()
    {
        write(iniPath(), R"([paths]
root=~/images
[setter]
command=\"/opt/It's here/set\" {path}
)");
        QCOMPARE(QProcess::splitCommand(Config::load().command), QStringList({"/opt/It's here/set", "{path}"}));
        write(iniPath(), "[paths]\nroot=~/images\n[setter]\ncommand=tool \\\"{path}\n");
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, Config::load());
    }

    void autoFormat()
    {
        write(iniPath(), "[paths]\nroot=~/images\n[formats]\nSun=slices\n");
        auto c = Config::load();
        QCOMPARE(c.formatFor("Sky"), "collage");
        QCOMPARE(c.formatFor("山"), "diagonal");
        QCOMPARE(c.formatFor("All"), "bento");
        QCOMPARE(c.formatFor("Sun"), "slices");
        c.formats.clear();
        QCOMPARE(c.formatFor("Sun"), "grid");
        QCOMPARE(Config::load().formatFor("Sky"), c.formatFor("Sky"));
    }

    void scanner()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QDir dir(temp.path());
        QVERIFY(dir.mkpath("Zoo/sub"));
        QVERIFY(dir.mkpath("alpha"));
        QVERIFY(dir.mkpath("Empty"));
        for (const auto &file : {"Zoo/sub/a.JPG", "Zoo/B.jpeg", "alpha/.a.png", "Zoo/b.WebP",
                                 "root.jpg", "alpha/skip.gif", "alpha/.jpg", "skip.bmp"}) {
            QFile f(dir.filePath(file));
            QVERIFY(f.open(QIODevice::WriteOnly));
        }
        Config c;
        c.root = temp.path();
        c.covers.directory = dir.filePath("covers");
        c.screens.directory = dir.filePath("Zoo/screens");
        c.previews.directory = dir.filePath("previews");
        for (const auto &skip : {".hidden", "Zoo/.hidden", "covers", "Zoo/screens", "previews"})
            write(dir.filePath(skip) + "/ignore.jpg");
        write(dir.filePath("Deep/a/b/c/d/image.jpg"));
        const auto data = scan(c);
        QCOMPARE(data.names, QStringList({"All", "Deep", "Zoo"}));
        const QStringList zoo{dir.filePath("Zoo/B.jpeg"), dir.filePath("Zoo/b.WebP"),
                              dir.filePath("Zoo/sub/a.JPG")};
        QCOMPARE(data.albums.value("Zoo"), zoo);
        const QStringList deep{dir.filePath("Deep/a/b/c/d/image.jpg")};
        QCOMPARE(data.albums.value("Deep"), deep);
        QCOMPARE(data.albums.value(All), deep + zoo + QStringList({dir.filePath("root.jpg")}));
        QVERIFY(!data.albums.contains("Empty"));
    }

    void tagConfig()
    {
        write(iniPath(), "[paths]\nroot=~/images\ntags=\"~/Tags, 1/../list.json\"\n[albums]\nsource=tags\n");
        const auto c = Config::load();
        QCOMPARE(c.albumSource, "tags");
        QCOMPARE(c.tags, home.filePath("list.json"));
        write(iniPath(), "[paths]\nroot=~/images\ntags=relative.json\n[albums]\nsource=tags\n");
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, Config::load());
        // Folder mode never reads the tag file, so a bad unused path must not break it.
        write(iniPath(), "[paths]\nroot=~/images\ntags=relative.json\n[albums]\nsource=folders\n");
        QCOMPARE(Config::load().tags, home.filePath("images/wallfold-tags.json"));
        write(iniPath(), "[paths]\nroot=~/images\n[albums]\nsource=typo\n");
        try {
            Config::load();
            QFAIL("expected config failure");
        } catch (const std::runtime_error &error) {
            QVERIFY(QString::fromUtf8(error.what()).contains("albums/source: expected folders or tags"));
        }
    }

    void tagAlbums()
    {
        write(iniPath(), "[paths]\nroot=~/tagged\ntags=~/tags.json\n[albums]\nsource=tags\n");
        const auto c = Config::load();
        const QStringList sky{c.root + "/A/sky.jpg", c.root + "/B/deep/sky.jpg"};
        const auto moon = c.root + "/moon.png";
        const auto city = c.root + "/A/city.jpg";
        const auto lake = c.root + "/lake.png";
        const QStringList files{city, sky[0], sky[1], c.root + "/empty.png", lake, moon, c.root + "/unknown.jpg"};
        for (const auto &file : files)
            write(file);
        write(c.tags, R"({
            "version": 1,
            "collections": [
                {"name":"Stars", "all":["night","blue"]},
                {"name":"Empty", "all":["Night"]},
                {"name":"Blue", "any":["blue","purple"]},
                {"name":"Rural", "all":["night"], "any":["blue","purple"], "none":["town","city"]},
                {"name":"Outside", "none":["city"]},
                {"name":"Nothing", "any":[]},
                {"name":"All", "all":["blue"]},
                {"name":"Stars", "all":["city"]}
            ],
            "images": {
                "sky.jpg":["night","blue"],
                "lake.png":["night"],
                "moon.png":["purple"],
                "city.jpg":["night","purple","city"],
                "empty.png":[]
            }
        })");
        const auto data = scan(c);
        QCOMPARE(data.names, QStringList({All, "Stars", "Blue", "Rural", "Outside"}));
        QCOMPARE(data.albums.size(), data.names.size());
        QCOMPARE(data.albums.value(All), files);
        QCOMPARE(data.albums.value("Stars"), sky);
        QCOMPARE(data.albums.value("Blue"), QStringList{city} + sky + QStringList{moon});
        QCOMPARE(data.albums.value("Rural"), sky);
        // Untagged and unknown pictures have no "city" tag, so an exclude-only rule keeps them.
        QCOMPARE(data.albums.value("Outside"),
                 sky + QStringList({c.root + "/empty.png", lake, moon, c.root + "/unknown.jpg"}));

        write(iniPath(), "[paths]\nroot=~/tagged\ntags=~/tags.json\n[albums]\nsource=folders\n");
        const auto folders = scan(Config::load());
        QCOMPARE(folders.names, QStringList({All, "A", "B"}));
        QCOMPARE(folders.albums.value(All), files);
        QCOMPARE(folders.albums.value("A"), QStringList({city, sky[0]}));
        QCOMPARE(folders.albums.value("B"), QStringList{sky[1]});

        FakeSetter setter;
        State state{"Stars", sky, 0};
        state.step(folders, 1, setter);
        QCOMPARE(state.album, All);
        QVERIFY(files.contains(state.playing()));
    }

    void tagFallback()
    {
        write(iniPath(), "[paths]\nroot=~/fallback\n[albums]\nsource=tags\n");
        const auto c = Config::load();
        QVERIFY(QDir().mkpath(c.root + "/Sky"));
        QImage image(80, 60, QImage::Format_RGB32);
        image.fill(Qt::blue);
        QVERIFY(image.save(c.root + "/Sky/a.png"));
        for (const auto *json : {"", "{", R"({"version":2,"collections":[],"images":{}})",
                                 R"({"version":1,"collections":[{"name":"A","all":"bad"}],"images":{}})"}) {
            if (*json)
                write(c.tags, json);
            QProcess process;
            process.start(WALLFOLD_BINARY, {"index"});
            QVERIFY(process.waitForFinished(10000));
            QCOMPARE(process.exitCode(), 0);
            const auto warning = process.readAllStandardError();
            QCOMPARE(warning.count('\n'), 1);
            QVERIFY(warning.contains("using folders"));
            const auto albums = readJson(c.lists())["albums"].toObject();
            QCOMPARE(albums.keys(), QStringList({All, "Sky"}));
            QCOMPARE(albums["Sky"].toArray(), QJsonArray{"Sky/a.png"});
            QCOMPARE(albums[All], albums["Sky"]);
        }
    }

    void uri()
    {
        QCOMPARE(fileUri("/a/Sample, One & Two/it's \"山\" (1)%#?.jpg"),
                 "file:///a/Sample%2C%20One%20%26%20Two/it%27s%20%22%E5%B1%B1%22%20%281%29%25%23%3F.jpg");
    }

#ifndef Q_OS_MACOS
    void detection()
    {
        qunsetenv("SWAYSOCK");
        qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
        qputenv("XDG_SESSION_TYPE", "wayland");
        const QMap<QByteArray, QString> desktops{{"ubuntu:GNOME", "gnome"}, {"X-Cinnamon", "cinnamon"},
                                               {"kDe", "kde"}, {"XFCE", "xfce"}, {"MATE", "mate"},
                                               {"sway", "sway"}, {"Pantheon", "gnome"}, {"Unity", "gnome"}};
        for (auto it = desktops.begin(); it != desktops.end(); ++it) {
            qputenv("XDG_CURRENT_DESKTOP", it.key());
            QCOMPARE(detectBackend({}), it.value());
        }
        QList<QStringList> calls;
        QString available;
        const Runner run = [&](const QStringList &args) {
            calls << args;
            return RunResult{args.first() == available ? 0 : 1, {}};
        };
        qputenv("XDG_CURRENT_DESKTOP", "niri");
        QCOMPARE(detectBackend(run), "portal");
        QCOMPARE(calls, QList<QStringList>({{"awww", "query"}, {"swww", "query"}}));
        for (const auto *tool : {"awww", "swww"}) {
            available = tool;
            calls.clear();
            QCOMPARE(detectBackend(run), available);
            QCOMPARE(calls.last(), QStringList({available, "query"}));
        }
        qputenv("XDG_SESSION_TYPE", "x11");
        qputenv("XDG_CURRENT_DESKTOP", "LXQt");
        QCOMPARE(detectBackend({}), "lxqt");
        qputenv("XDG_CURRENT_DESKTOP", "LXDE");
        QCOMPARE(detectBackend({}), "lxde");
        qunsetenv("XDG_CURRENT_DESKTOP");
        QCOMPARE(detectBackend({}), "feh");
        qputenv("SWAYSOCK", "socket");
        QCOMPARE(detectBackend({}), "sway");
        qunsetenv("SWAYSOCK");
        qputenv("HYPRLAND_INSTANCE_SIGNATURE", "signature");
        calls.clear();
        available.clear();
        QCOMPARE(detectBackend(run), "portal");
        QCOMPARE(calls, QList<QStringList>({{"hyprctl", "hyprpaper", "listloaded"},
                                            {"hyprctl", "hyprpaper", "listactive"},
                                            {"awww", "query"}, {"swww", "query"}}));
        qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
        qputenv("XDG_CURRENT_DESKTOP", "Hyprland");
        QCOMPARE(detectBackend([](const QStringList &args) {
            return RunResult{0, args.last() == "listloaded" ? "unknown request" : "DP-1"};
        }), "hyprpaper");
        QCOMPARE(detectBackend([](const QStringList &args) {
            return RunResult{0, args.last() == "listloaded" ? "  \n" : "DP-1"};
        }), "hyprpaper");
        QCOMPARE(detectBackend([](const QStringList &) {
            return RunResult{0, "/images/loaded.jpg"};
        }), "hyprpaper-legacy");
        for (const auto *tool : {"awww", "swww"}) {
            available = tool;
            calls.clear();
            QCOMPARE(detectBackend(run), available);
            QCOMPARE(calls.last().first(), available);
        }
    }

    void setterStartFailure()
    {
        Config c;
        c.command = "\"" + home.filePath("missing-program") + "\" {path}";
        try {
            makeSetter(c)->apply("/unused.jpg");
            QFAIL("expected process failure");
        } catch (const std::runtime_error &error) {
            const auto message = QString::fromUtf8(error.what());
            const auto prefix = "command: " + home.filePath("missing-program") + " failed: ";
            QVERIFY2(message.startsWith(prefix) && message.size() > prefix.size(), error.what());
        }
    }

    void processSetters()
    {
        const QString path = "/a/blue sky.jpg";
        const QString uri = "file:///a/blue%20sky.jpg";
        const QString schema = "org.gnome.desktop.background";
        const QStringList keys{"gsettings", "list-keys", schema};
        const QStringList light{"gsettings", "set", schema, "picture-uri", uri};
        const QStringList dark{"gsettings", "set", schema, "picture-uri-dark", uri};
        const QStringList zoom{"gsettings", "set", schema, "picture-options", "zoom"};
        using Calls = QList<QStringList>;
        const auto apply = [&](QString backend, QString output = {}, QString command = {}) {
            Config c;
            c.backend = backend;
            c.command = command;
            Calls calls;
            auto setter = makeSetter(c, [&](const QStringList &args) {
                calls << args;
                return RunResult{0, calls.size() == 1 ? output : QString()};
            });
            setter->apply(path);
            return calls;
        };
        QCOMPARE(apply("gnome", "picture-uri\npicture-uri-dark\n"), Calls({keys, light, dark, zoom}));
        QCOMPARE(apply("gnome", "picture-uri\n"), Calls({keys, light, zoom}));
        QCOMPARE(apply("cinnamon"), Calls({{"gsettings", "set", "org.cinnamon.desktop.background",
                                           "picture-uri", uri}}));
        QCOMPARE(apply("mate"), Calls({{"gsettings", "set", "org.mate.background", "picture-filename", path}}));
        QCOMPARE(apply("xfce", "/a/last-image\n/b/style\n/c/last-image\n"),
                 Calls({{"xfconf-query", "-c", "xfce4-desktop", "-l"},
                        {"xfconf-query", "-c", "xfce4-desktop", "-p", "/a/last-image", "-s", path},
                        {"xfconf-query", "-c", "xfce4-desktop", "-p", "/c/last-image", "-s", path}}));
        QCOMPARE(apply("sway"), Calls({{"swaymsg", "output", "*", "bg", "\"/a/blue sky.jpg\"", "fill"}}));
        QCOMPARE(apply("hyprpaper", R"([{"name":"DP-1"},{"name":"eDP-1"}])"),
                 Calls({{"hyprctl", "-j", "monitors"},
                        {"hyprctl", "hyprpaper", "wallpaper", "DP-1," + path + ",cover"},
                        {"hyprctl", "hyprpaper", "wallpaper", "eDP-1," + path + ",cover"}}));
        QCOMPARE(apply("hyprpaper-legacy", R"([{"name":"DP-1"},{"name":"eDP-1"}])"),
                 Calls({{"hyprctl", "-j", "monitors"},
                        {"hyprctl", "hyprpaper", "preload", path},
                        {"hyprctl", "hyprpaper", "wallpaper", "DP-1," + path},
                        {"hyprctl", "hyprpaper", "wallpaper", "eDP-1," + path},
                        {"hyprctl", "hyprpaper", "unload", "unused"}}));
        QCOMPARE(apply("lxqt"), Calls({{"pcmanfm-qt", "--set-wallpaper", path, "--wallpaper-mode=zoom"}}));
        QCOMPARE(apply("lxde"), Calls({{"pcmanfm", "--set-wallpaper", path, "--wallpaper-mode=crop"}}));
        QCOMPARE(apply("awww"), Calls({{"awww", "img", path}}));
        QCOMPARE(apply("swww"), Calls({{"swww", "img", path}}));
        QCOMPARE(apply("feh"), Calls({{"feh", "--no-fehbg", "--bg-fill", path}}));
        QCOMPARE(apply("kde", {}, R"(tool "two words" --image={path} ; {path})"),
                 Calls({{"tool", "two words", "--image=" + path, ";", path}}));
    }

    void setterEdges()
    {
        Config c;
        QStringList args;
        const Runner run = [&](const QStringList &argv) {
            args = argv;
            return RunResult{0, {}};
        };
        c.backend = "sway";
        makeSetter(c, run)->apply("/a/\"x\", $y; (1).jpg");
        QCOMPARE(args.at(4), "\"/a/\\\"x\\\", \\$y\\; \\(1\\).jpg\"");
        c.backend = "hyprpaper";
        args.clear();
        QVERIFY_EXCEPTION_THROWN(makeSetter(c, run)->apply("/a,b.jpg"), std::runtime_error);
        QVERIFY(args.isEmpty());
        c.backend = "hyprpaper-legacy";
        for (const auto *action : {"preload", "wallpaper", "unload"}) {
            const Runner error = [&](const QStringList &argv) {
                if (argv.last() == "monitors")
                    return RunResult{0, R"([{"name":"DP-1"}])"};
                return RunResult{0, argv.at(2) == action ? "error" : "ok\n"};
            };
            QVERIFY_EXCEPTION_THROWN(makeSetter(c, error)->apply("/x.jpg"), std::runtime_error);
        }
        c.backend = "xfce";
        QVERIFY_EXCEPTION_THROWN(makeSetter(c, run)->apply("/x.jpg"), std::runtime_error);
        c.backend = "feh";
        const Runner failure = [](const QStringList &) { return RunResult{1, {}, "  missing file\n"}; };
        try {
            makeSetter(c, failure)->apply("/x.jpg");
            QFAIL("expected setter failure");
        } catch (const std::runtime_error &error) {
            QCOMPARE(QString::fromUtf8(error.what()), "feh: feh failed: missing file");
        }
        c.command = "tool --flag";
        QVERIFY_EXCEPTION_THROWN(makeSetter(c, run), std::runtime_error);
    }
#endif

    void intervals()
    {
        for (const auto *text : {"", "m", "0m", "0d", "-1h", "1", "+1m", "1M", " 1h", "1m ",
                                 "1.5h", "9s", "1h30m", "8d", "169h", "10081m", "9999999999999m"})
            QCOMPARE(parseInterval(text), 0);
        QCOMPARE(parseInterval("10s"), 10);
        QCOMPARE(parseInterval("1m"), 60);
        QCOMPARE(parseInterval("45m"), 2700);
        QCOMPARE(parseInterval("2h"), 7200);
        QCOMPARE(parseInterval("7d"), 604800);
        QCOMPARE(intervalText(90), "90s");
        QCOMPARE(intervalText(3600), "1h");
        QCOMPARE(intervalText(86400), "1d");
        for (int i = 10; i <= 10080; ++i)
            QCOMPARE(parseInterval(intervalText(i)), i);

        write(iniPath(), "[paths]\nroot=~/images\n");
        State state;
        QCOMPARE(state.slideSeconds(Config::load()), 1800);
        QCOMPARE(Config::load().intervals, QStringList({"5m", "15m", "30m", "1h", "1d"}));
        write(iniPath(), "[paths]\nroot=~/images\n[slideshow]\ninterval=2h\n");
        QCOMPARE(state.slideSeconds(Config::load()), 7200);
        state.interval = 15;
        QCOMPARE(state.slideSeconds(Config::load()), 15);
        write(iniPath(), "[paths]\nroot=~/images\n[slideshow]\ninterval=169h\n");
        try {
            Config::load();
            QFAIL("expected invalid slideshow interval");
        } catch (const std::runtime_error &error) {
            QVERIFY(QString::fromUtf8(error.what()).contains("slideshow/interval"));
        }
        for (const QByteArray list : {"10m, 30s,60s,1m", "\"10m, 30s,60s,1m\""}) {
            write(iniPath(), "[paths]\nroot=~/images\n[slideshow]\nintervals=" + list + "\n");
            QCOMPARE(Config::load().intervals, QStringList({"30s", "1m", "10m"}));
        }
        for (const QByteArray list : {"", "5m,", "5m, 5s"}) {
            write(iniPath(), "[paths]\nroot=~/images\n[slideshow]\nintervals=" + list + "\n");
            QVERIFY_THROWS_EXCEPTION(std::runtime_error, Config::load());
        }
    }

    void due()
    {
        for (int seconds : {10, 30, 45, 60, 90})
            QCOMPARE(periodSeconds(seconds), seconds);
        QCOMPARE(periodSeconds(120), 60);
        QCOMPARE(periodSeconds(300), 60);
        QCOMPARE(periodSeconds(1800), 300);
        QCOMPARE(periodSeconds(7 * 86400), 600);
        const qint64 now = 1700000000000;
        QVERIFY(!slideDue(now, now, 1800));
        QVERIFY(!slideDue(now - 1649999, now, 1800));
        QVERIFY(slideDue(now - 1650000, now, 1800));
        QVERIFY(slideDue(now - 1800000, now, 1800));
        QVERIFY(slideDue(now - 86400000, now, 1800));
        QVERIFY(slideDue(now + 1, now, 1800));
        QVERIFY(!slideDue(now - 14999, now, 30));
        QVERIFY(slideDue(now - 15000, now, 30));
    }

    void schedulerText()
    {
        const QString path = "/a b/10% \"x\" \\$HOME & <file>";
        const auto service = slideshowService(path);
        QVERIFY(service.contains("ExecStart=:/usr/bin/env -- \"/a b/10%% \\\"x\\\" \\\\\\x24HOME & <file>\" --slide"));
        QVERIFY(slideshowService("/path 10%/wallfold").contains("ExecStart=\"/path 10%%/wallfold\" --slide"));
        QVERIFY(slideshowService("/a=b/wallfold").contains("ExecStart=\"/a=b/wallfold\" --slide"));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, slideshowService("/a=b/it's/wallfold"));
        const auto timer = slideshowTimer(1800);
        QVERIFY(timer.contains("OnActiveSec=60s\n"));
        QVERIFY(timer.contains("OnUnitActiveSec=300s\n"));
        QVERIFY(timer.contains("AccuracySec=30s\n"));
        QVERIFY(timer.contains("WantedBy=timers.target\n"));
        const auto quick = slideshowTimer(30);
        QVERIFY(quick.contains("OnActiveSec=30s\nOnUnitActiveSec=30s\nAccuracySec=5s\n"));
        const auto plist = slideshowPlist(path, 1800);
        QVERIFY(plist.contains("<string>/a b/10% &quot;x&quot; \\$HOME &amp; &lt;file&gt;</string>"));
        QVERIFY(plist.contains("<string>--slide</string>"));
        QVERIFY(plist.contains("<key>StartInterval</key><integer>300</integer>"));
        QVERIFY(plist.contains("<key>RunAtLoad</key><true/>"));
    }

    void programFile_data()
    {
        QTest::addColumn<QString>("mount");
        QTest::addColumn<bool>("image");
        const auto dir = QCoreApplication::applicationDirPath();
        QTest::newRow("own AppImage") << dir << true;
        QTest::newRow("another AppImage") << home.path() << false;
        QTest::newRow("unmounted") << home.filePath("gone") << false;
        QTest::newRow("no mount") << QString() << false;
    }

    void programFile()
    {
        QFETCH(QString, mount);
        QFETCH(bool, image);
        const auto reset = qScopeGuard([] { qunsetenv("APPIMAGE"); qunsetenv("APPDIR"); });
        qputenv("APPIMAGE", "/opt/some.AppImage");
        qputenv("APPDIR", mount.toUtf8());
        QCOMPARE(wallfold::programFile(), image ? "/opt/some.AppImage" : QCoreApplication::applicationFilePath());
    }

    void scheduler()
    {
        Config config;
        config.backend = "sway";
        QList<QStringList> calls;
#ifdef Q_OS_MACOS
        const auto path = home.filePath("Library/LaunchAgents/io.github.ChiragM999.wallfold.slideshow.plist");
        const Runner run = [&](const QStringList &args) {
            calls << args;
            return RunResult{0, {}};
        };
        setSlideshow(config, 1800, run);
        QVERIFY(slideshowOn());
        QCOMPARE(calls.first().mid(0, 2), QStringList({"launchctl", "bootstrap"}));
        QCOMPARE(calls.first().last(), path);
        QCOMPARE(QProcess::execute("plutil", {"-lint", path}), 0);
        setSlideshow(config, 0, run);
        QCOMPARE(calls.last().mid(0, 2), QStringList({"launchctl", "bootout"}));
        QVERIFY(!QFile::exists(path));
#else
        const auto dir = Config::configHome() + "/systemd/user/";
        const QString timer = "wallfold-slideshow.timer";
        const auto link = dir + "timers.target.wants/" + timer;
        const auto service = dir + "wallfold-slideshow.service";
        const Runner unavailable = [](const QStringList &) { return RunResult{-1, {}, "not found"}; };
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, setSlideshow(config, 1800, unavailable));
        QVERIFY(!QFile::exists(dir));
        const Runner run = [&](const QStringList &args) {
            calls << args;
            if (args[2] == "enable" && !QFileInfo(link).isSymLink()) {
                if (!QDir().mkpath(QFileInfo(link).path()) || !QFile::link(dir + timer, link))
                    return RunResult{1, {}, "could not create test link"};
            } else if (args[2] == "disable" && !QFile::remove(link)) {
                return RunResult{1, {}, "could not remove test link"};
            }
            return RunResult{0, "SWAYSOCK=/socket\n"};
        };
        const QList<QStringList> start{{"systemctl", "--user", "show-environment"},
                                       {"systemctl", "--user", "daemon-reload"},
                                       {"systemctl", "--user", "enable", timer},
                                       {"systemctl", "--user", "restart", timer}};
        for (int seconds : {1800, 30}) {
            calls.clear();
            setSlideshow(config, seconds, run);
            QCOMPARE(calls, start);
            QVERIFY(slideshowOn());
            QVERIFY(QFile::exists(service));
            QFile unit(dir + timer);
            QVERIFY(unit.open(QIODevice::ReadOnly));
            QCOMPARE(unit.readAll(), slideshowTimer(seconds).toUtf8());
        }
        calls.clear();
        setSlideshow(config, 0, run);
        QCOMPARE(calls, QList<QStringList>({{"systemctl", "--user", "disable", "--now", timer},
                                           {"systemctl", "--user", "daemon-reload"}}));
        QVERIFY(!QFile::exists(service));
        QVERIFY(!QFile::exists(dir + timer));
        const Runner failedRestart = [&](const QStringList &args) {
            if (args[2] == "restart")
                return RunResult{1, {}, "timer failed"};
            return run(args);
        };
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, setSlideshow(config, 300, failedRestart));
        QVERIFY(!slideshowOn());
        setSlideshow(config, 0, run);

        const auto restore = qScopeGuard([old = qgetenv("XDG_CURRENT_DESKTOP"), auth = qgetenv("XAUTHORITY")] {
            qputenv("XDG_CURRENT_DESKTOP", old);
            qputenv("XAUTHORITY", auth);
        });
        qputenv("XDG_CURRENT_DESKTOP", "XFCE");
        qputenv("XAUTHORITY", "/auth");
        config.backend.clear();
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("--systemd XDG_CURRENT_DESKTOP DISPLAY XAUTHORITY$"));
        setSlideshow(config, 300, run);
        setSlideshow(config, 0, run);
#endif
        QVERIFY(!slideshowOn());
        calls.clear();
        setSlideshow(config, 0, run);
        QVERIFY(calls.isEmpty());
    }

    void slideshowState()
    {
        const auto path = home.filePath("state/old.json");
        write(path, R"({"album":"Sky","order":["a","b"],"pos":0,"layout":"deck"})");
        auto state = State::load(path);
        QCOMPARE(state.changed, 0);
        QCOMPARE(state.interval, 0);
        QCOMPARE(state.cards, "name");
        FakeSetter setter;
        state.step(collection, 1, setter);
        QCOMPARE(state.playing(), "b");
        QVERIFY(state.changed > 0);
        state.changed = 1;
        state.interval = 45;
        state.choose(collection, {{"cards", "random"}, {"layout", "strip"}}, setter);
        QCOMPARE(state.changed, 1);
        state.save(path);
        state = State::load(path);
        QCOMPARE(state.interval, 45);
        QCOMPARE(state.cards, "random");
        QCOMPARE(state.changed, 1);
        const QJsonObject choice{{"album", "Sky"}, {"file", "a"}};
        struct Failure : Setter {
            void apply(const QString &) override { throw std::runtime_error("failed"); }
        } failure;
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, state.step(collection, 1, failure));
        QCOMPARE(state.changed, 1);
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, state.choose(collection, choice, failure));
        QCOMPARE(state.changed, 1);
        state.choose(collection, choice, setter);
        QVERIFY(state.changed > 1);
        state.save(path);
        QCOMPARE(State::load(path).changed, state.changed);
    }

    void steps()
    {
        FakeSetter setter;
        State state{All, {"a", "b", "c"}, 0};
        state.step(collection, 1, setter);
        state.step(collection, -1, setter);
        state.step(collection, -1, setter);
        QCOMPARE(setter.applied, QStringList({"b", "a", "a"}));
        state.pos = 2;
        state.step(collection, 1, setter);
        QCOMPARE(state.pos, 3);
        QCOMPARE(state.order.size(), 6);
        QCOMPARE(setter.applied.last(), state.playing());
        state.step(collection, -1, setter);
        QCOMPARE(state.playing(), "c");
    }

    void changedPool()
    {
        FakeSetter setter;
        State state{All, {"a", "deleted", "b"}, 0};
        state.step(collection, 1, setter);
        QCOMPARE(state.pos, 1);
        QCOMPARE(state.order.first(), "a");
        auto rest = state.order.mid(1);
        rest.sort();
        QCOMPARE(rest, QStringList({"b", "c"}));
        QCOMPARE(setter.applied, QStringList({state.playing()}));
    }

    void historyCap()
    {
        FakeSetter setter;
        State state{"Sky", {}, 1001};
        for (int i = 0; i < 501; ++i)
            state.order.append({"a", "b"});
        state.step(collection, 1, setter);
        QCOMPARE(state.order.size(), 1002);
        QCOMPARE(state.pos, 1000);
        QCOMPARE(setter.applied.last(), state.playing());
        state.step(collection, -1, setter);
        QCOMPARE(state.playing(), "b");
    }

    void largeInitialPool()
    {
        FakeSetter setter;
        Collection large;
        auto &pool = large.albums[All];
        for (int i = 0; i < 1500; ++i)
            pool.append(QString::number(i));
        State state;
        state.step(large, 1, setter);
        QCOMPARE(state.order.size(), 1500);
        QCOMPARE(state.pos, 0);
        const auto first = state.playing();
        QVERIFY(!first.isEmpty());
        QCOMPARE(setter.applied.last(), first);
        state.step(large, 1, setter);
        QVERIFY(state.playing() != first);
        state.step(large, -1, setter);
        QCOMPARE(state.playing(), first);
        QCOMPARE(setter.applied.last(), first);
    }

    void removedAlbum()
    {
        FakeSetter setter;
        State state{"Gone", {"deleted"}, 0};
        state.step(collection, 1, setter);
        QCOMPARE(state.album, All);
        QVERIFY(collection.albums.value(All).contains(state.playing()));
        QCOMPARE(setter.applied.last(), state.playing());
    }

    void fileChoice()
    {
        FakeSetter setter;
        State state;
        state.choose(collection, {{"album", "Sky"}, {"file", "b"}, {"layout", "deck"}}, setter);
        QCOMPARE(state.order, QStringList({"b", "a"}));
        QCOMPARE(state.pos, 0);
        QCOMPARE(setter.applied, QStringList({"b"}));
        const auto path = home.filePath("state/wallfold/state.json");
        state.save(path);
        QCOMPARE(readJson(path).keys(), QStringList({"album", "cards", "changed", "interval", "layout", "order", "pos"}));
        const auto loaded = State::load(path);
        QCOMPARE(loaded.order, state.order);
        QCOMPARE(loaded.album, "Sky");
        QCOMPARE(loaded.layout.toString(), "deck");
        QCOMPARE(loaded.pos, 0);
    }

    void albumChoice()
    {
        FakeSetter setter;
        State state{All, {"c"}, 0, "strip"};
        state.choose(collection, {{"album", "Sky"}}, setter);
        QCOMPARE(state.album, "Sky");
        QCOMPARE(state.layout.toString(), "strip");
        QCOMPARE(state.pos, 0);
        QCOMPARE(state.order.size(), 2);
        QCOMPARE(setter.applied, QStringList({state.playing()}));
        QVERIFY_EXCEPTION_THROWN(state.choose(collection, {{"album", "missing"}}, setter), std::runtime_error);
        QCOMPARE(setter.applied.size(), 1);
    }

    void layoutOnly()
    {
        FakeSetter setter;
        State state{All, {"c", "a"}, 1};
        state.choose(collection, {{"layout", "flow"}}, setter);
        QCOMPARE(state.album, All);
        QCOMPARE(state.order, QStringList({"c", "a"}));
        QCOMPARE(state.pos, 1);
        QCOMPARE(state.layout.toString(), "flow");
        QVERIFY(setter.applied.isEmpty());
    }

    void copyNames()
    {
        write(iniPath(), "[paths]\nroot=~/copies\n");
        const auto config = Config::load();
        QImage image(80, 60, QImage::Format_RGB32);
        image.fill(Qt::blue);
        for (const auto *name : {"A/1.jpg", "B/1.jpg", "B/1.png"}) {
            const auto path = config.root + "/" + name;
            QVERIFY(QDir().mkpath(QFileInfo(path).path()));
            QVERIFY(image.save(path));
        }
        QCOMPARE(copyName("A/1.jpg"), "c91987f47441a66d.jpg");
        const auto data = scan(config);
        const auto made = makeCopies(config, data.albums.value(All));
        QCOMPARE(made.previews, 3);
        QCOMPARE(made.screens, 3);
        for (const auto &dir : {config.previews.directory, config.screens.directory}) {
            write(dir + "/legacy.jpg");
            write(dir + "/keep.png");
        }
        QVERIFY(QFile::remove(config.root + "/B/1.jpg"));
        const auto missing = prepare(config, scan(config), {});
        QCOMPARE(missing.previews, 0);
        QCOMPARE(missing.screens, 0);
        for (const auto &dir : {config.previews.directory, config.screens.directory}) {
            QVERIFY(QFile::exists(dir + "/" + copyName("A/1.jpg")));
            QVERIFY(QFile::exists(dir + "/" + copyName("B/1.png")));
            QVERIFY(!QFile::exists(dir + "/" + copyName("B/1.jpg")));
            QVERIFY(!QFile::exists(dir + "/legacy.jpg"));
            QVERIFY(QFile::exists(dir + "/keep.png"));
        }
    }

    void distinctCovers()
    {
        write(iniPath(), "[paths]\nroot=~/covers\n[covers]\nformat=collage\n");
        const auto config = Config::load();
        QVERIFY(QDir().mkpath(config.root));
        QVERIFY(QDir().mkpath(config.covers.directory));
        const QList<QColor> colors{Qt::red, Qt::green, Qt::blue, Qt::cyan, Qt::magenta, Qt::yellow};
        QStringList pool;
        for (int i = 0; i < colors.size(); ++i) {
            QImage image(64, 36, QImage::Format_RGB32);
            image.fill(colors[i]);
            pool.append(config.root + "/" + QString::number(i) + ".png");
            QVERIFY(image.save(pool.last()));
        }
        // Collage tiles: one large on the left, two stacked on the right.
        const auto tiles = [&](const QString &path) {
            const QImage card(path);
            const auto sx = card.width() / 960., sy = card.height() / 540.;
            QList<QColor> out;
            for (const QPoint p : {QPoint(318, 270), QPoint(800, 134), QPoint(800, 406)})
                out.append(card.pixelColor(int(p.x() * sx), int(p.y() * sy)));
            return out;
        };
        const auto index = [&](const QColor &c) {
            for (int i = 0; i < colors.size(); ++i)
                if (qAbs(c.red() - colors[i].red()) < 40 && qAbs(c.green() - colors[i].green()) < 40
                    && qAbs(c.blue() - colors[i].blue()) < 40)
                    return i;
            return -1;
        };

        QSet<QString> unreadable, shown;
        QSet<int> first, second;
        for (const auto &c : tiles(cover(config, "One", pool, unreadable, shown)))
            first.insert(index(c));
        for (const auto &c : tiles(cover(config, "Two", pool, unreadable, shown)))
            second.insert(index(c));
        QCOMPARE(first.size(), 3);
        QCOMPARE(second.size(), 3);
        QVERIFY(!first.contains(-1) && !second.contains(-1));
        QVERIFY(!first.intersects(second));
        // Out of fresh pictures: the third cover reuses earlier ones instead of leaving tiles blank.
        for (const auto &c : tiles(cover(config, "Three", pool, unreadable, shown)))
            QVERIFY(index(c) >= 0);

        // A broken file is skipped and replaced, not cached as a blank tile.
        const auto broken = config.root + "/broken.jpg";
        write(broken);
        QSet<QString> fresh;
        const auto path = cover(config, "Broken", QStringList{broken} + pool.mid(0, 3), unreadable = {}, fresh);
        QVERIFY(unreadable.contains(broken));
        QVERIFY(!fresh.contains(broken));
        for (const auto &c : tiles(path))
            QVERIFY(index(c) >= 0);
    }

    void unreadableTile()
    {
        write(iniPath(), "[paths]\nroot=~/broken\n");
        write(home.filePath("broken/Sky/empty.jpg"));
        const auto cold = Config::load();
        const auto pending = prepare(cold, scan(cold), {});
        QCOMPARE(pending.unreadable.size(), 1);
        QCOMPARE(pending.previews, 0);
        QCOMPARE(pending.screens, 0);
        QProcess process;
        process.start(WALLFOLD_BINARY, {"index"});
        QVERIFY(process.waitForFinished(10000));
        QCOMPARE(process.exitCode(), 0);
        QCOMPARE(process.readAllStandardError().count("cannot read"), 1);
        const auto config = Config::load();
        const auto albums = readJson(config.picker())["albums"].toArray();
        QCOMPARE(albums.size(), 2);
        for (const auto &album : albums)
            QVERIFY(!QImage(album.toObject()["cover"].toString()).isNull());
    }

    void pickerData()
    {
        write(iniPath(), "[paths]\nroot=~/picker\n");
        const auto config = Config::load();
        QVERIFY(QDir().mkpath(config.root + "/Sky"));
        const auto path = config.root + "/Sky/a.png";
        QImage image(80, 60, QImage::Format_RGB32);
        image.fill(Qt::blue);
        QVERIFY(image.save(path));
        const auto data = scan(config);
        prepare(config, data, {});
        auto picker = readJson(config.picker());
        QCOMPARE(picker.keys(), QStringList({"albums", "backdrop", "cards", "current", "currentFile",
                                            "currentPreview", "files", "layout", "result", "slideshow"}));
        QCOMPARE(picker["slideshow"].toString(), "");
        QCOMPARE(picker["cards"].toString(), "name");
        QCOMPARE(picker["layout"].toString(), "flow");
        QCOMPARE(picker["files"].toString(), config.lists());
        QCOMPARE(picker["result"].toString(), config.result());
        const auto lists = readJson(config.lists());
        QCOMPARE(lists.keys(), QStringList({"albums", "noPreview", "noScreen", "previews", "root", "screens"}));
        const QJsonArray files{"Sky/a.png"};
        QCOMPARE(lists["albums"].toObject()["All"].toArray(), files);
        QCOMPARE(lists["albums"].toObject()["Sky"].toArray(), files);
        QCOMPARE(lists["noPreview"].toArray(), files);
        QCOMPARE(lists["noScreen"].toArray(), files);

        makeCopies(config, data.albums.value(All));
#ifdef Q_OS_MACOS
        write(home.filePath("Library/LaunchAgents/io.github.ChiragM999.wallfold.slideshow.plist"));
#else
        const auto dir = Config::configHome() + "/systemd/user/";
        QVERIFY(QDir().mkpath(dir + "timers.target.wants"));
        write(dir + "wallfold-slideshow.timer");
        QVERIFY(QFile::link(dir + "wallfold-slideshow.timer", dir + "timers.target.wants/wallfold-slideshow.timer"));
#endif
        prepare(config, data, {"Sky", {path}, 0, "deck", 0, 2700, "random"});
        picker = readJson(config.picker());
        const auto sky = picker["albums"].toArray().at(1).toObject();
        QCOMPARE(sky.keys(), QStringList({"badge", "count", "cover", "name"}));
        QCOMPARE(sky["badge"].toString(), "playing");
        QCOMPARE(sky["count"].toInt(), 1);
        QCOMPARE(picker["current"].toInt(), 1);
        QCOMPARE(picker["layout"].toString(), "deck");
        QCOMPARE(picker["cards"].toString(), "random");
        QCOMPARE(picker["slideshow"].toString(), "45m");
        QCOMPARE(picker["currentFile"].toString(), path);
        QCOMPARE(picker["currentPreview"].toString(), config.previews.directory + "/" + copyName("Sky/a.png"));
        QCOMPARE(QImage(picker["backdrop"].toString()).size(), QSize(480, 270));
        QCOMPARE(QImage(sky["cover"].toString()).size(), QSize(960, 540));
        QCOMPARE(QImage(config.previews.directory + "/" + copyName("Sky/a.png")).size(), QSize(1024, 576));
        QCOMPARE(QImage(config.screens.directory + "/" + copyName("Sky/a.png")).size(), QSize(1920, 1440));
        QVERIFY(readJson(config.lists())["noScreen"].toArray().isEmpty());
    }
};

int main(int argc, char **argv)
{
    QTemporaryDir home;
    if (!home.isValid() || !qputenv("HOME", home.path().toUtf8())
        || !qputenv("XDG_CONFIG_HOME", home.filePath("config").toUtf8())
        || !qputenv("XDG_CACHE_HOME", home.filePath("cache").toUtf8())
        || !qputenv("XDG_STATE_HOME", home.filePath("state").toUtf8())
        || !qputenv("XDG_DATA_HOME", home.filePath("data").toUtf8())
        || !qputenv("XDG_RUNTIME_DIR", home.path().toUtf8())
        || !qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/dev/null")
        || QDir::homePath() != home.path())
        return 1;
    QCoreApplication app(argc, argv);
    CoreTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "core.moc"
