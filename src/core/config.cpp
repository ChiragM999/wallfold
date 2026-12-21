// SPDX-License-Identifier: GPL-3.0-or-later
#include "core.h"
#include <QCoreApplication>
#include <QDir>
#include <QSettings>
#include <cstdio>

namespace wallfold {

static QString xdgHome(const char *name, const QString &fallback)
{
    const auto dir = qEnvironmentVariable(name);
    return dir.startsWith('/') ? QDir::cleanPath(dir) : QDir::homePath() + fallback;
}

// An AppImage unmounts its files when it exits, so later runs need the image itself.
// Programs started from another AppImage inherit its APPIMAGE, so check that this one runs from it.
QString programFile()
{
    const auto program = QCoreApplication::applicationFilePath();
    const auto image = qEnvironmentVariable("APPIMAGE");
    const auto mount = QFileInfo(qEnvironmentVariable("APPDIR")).canonicalFilePath();
    return !image.isEmpty() && !mount.isEmpty() && program.startsWith(mount + '/') ? image : program;
}

QString Config::cachePath()
{
#ifdef Q_OS_MACOS
    return QDir::homePath() + "/Library/Caches/wallfold";
#else
    return xdgHome("XDG_CACHE_HOME", "/.cache") + "/wallfold";
#endif
}

QString Config::configHome()
{
    return xdgHome("XDG_CONFIG_HOME", "/.config");
}

Config Config::load(bool discover)
{
    const auto home = QDir::homePath();
    QSettings ini(configHome() + "/wallfold/config.ini", QSettings::IniFormat);
    const auto path = [&](QString key, QString fallback) {
        const auto raw = ini.value("paths/" + key, fallback);
        // An unquoted value with a comma comes back as a list; anything else that is not a
        // plain absolute path would silently resolve against the working directory.
        if (raw.typeId() != QMetaType::QString)
            throw std::runtime_error(("paths/" + key + ": put the path in double quotes").toStdString());
        auto value = raw.toString();
        if (value.startsWith("~/"))
            value.replace(0, 1, home);
        if (value.isEmpty() || QDir::isRelativePath(value))
            throw std::runtime_error(("paths/" + key + ": needs an absolute path").toStdString());
        return QDir::cleanPath(value);
    };
    const auto output = [&](QString group, QString directory, int width, int height, int quality) {
        ini.beginGroup(group);
        QSize size(ini.value("width", width).toInt(), ini.value("height", height).toInt());
        int q = ini.value("quality", quality).toInt();
        ini.endGroup();
        if (size.isEmpty() || q < 0 || q > 100)
            throw std::runtime_error(("invalid size or quality in " + group).toStdString());
        return Output{directory, size, q};
    };
    const auto cache = cachePath();
#ifdef Q_OS_MACOS
    const auto stateHome = home + "/Library/Application Support";
#else
    const auto stateHome = xdgHome("XDG_STATE_HOME", "/.local/state");
#endif
    Config c;
    c.albumSource = ini.value("albums/source", "folders").toString();
    if (c.albumSource != "folders" && c.albumSource != "tags")
        throw std::runtime_error("albums/source: expected folders or tags");
    c.state = path("state", stateHome + "/wallfold/state.json");
    c.previews = output("previews", path("previews", cache + "/previews"), 1024, 576, 85);
    c.screens = output("screens", path("screens", cache + "/screens"), 1920, 1080, 90);
    c.covers = output("covers", path("covers", cache + "/covers"), 960, 540, 88);
    c.backdrop = output("backdrop", c.covers.directory, 480, 270, 92);
    c.defaultFormat = ini.value("covers/format", "auto").toString();
    c.interval = parseInterval(ini.value("slideshow/interval", "30m").toString());
    if (!c.interval)
        throw std::runtime_error("slideshow/interval: expected 10s to 7d, such as 30s, 5m, 2h or 1d");
    if (ini.contains("slideshow/intervals")) {
        // Sorted and without repeats, whether the list is quoted or not.
        QMap<int, QString> steps;
        for (const auto &text : ini.value("slideshow/intervals").toStringList().join(',').split(',')) {
            const int seconds = parseInterval(text.trimmed());
            if (!seconds)
                throw std::runtime_error("slideshow/intervals: expected a list such as 30s, 5m, 1h (10s to 7d)");
            steps[seconds] = intervalText(seconds);
        }
        c.intervals = steps.values();
    }
    const auto backend = ini.value("setter/backend", "");
    c.backend = backend.toString().trimmed().toLower();
#ifdef Q_OS_MACOS
    const QStringList backends{"macos"};
#else
    const QStringList backends{"kde", "portal", "gnome", "cinnamon", "mate", "xfce", "sway",
                               "hyprpaper", "hyprpaper-legacy", "awww", "swww", "lxqt", "lxde", "feh"};
#endif
    if (backend.typeId() != QMetaType::QString || (!c.backend.isEmpty() && !backends.contains(c.backend)))
        throw std::runtime_error(("setter/backend: unknown backend '" + backend.toStringList().join(',')
                                  + "'. Choose " + backends.join(", ") + " or leave it empty").toStdString());
    const auto command = ini.value("setter/command");
    if (command.isValid() && command.typeId() != QMetaType::QString)
        throw std::runtime_error("setter/command: put the command in double quotes");
    c.command = command.toString();
    bool quoted = false;
    for (qsizetype i = 0; i < c.command.size(); ++i) {
        if (c.command[i] == '"') {
            // QProcess::splitCommand treats three consecutive quotes as a literal quote.
            if (QStringView(c.command).sliced(i).startsWith(u"\"\"\""))
                i += 2;
            else
                quoted = !quoted;
        } else if (c.command[i] == '\'' && !quoted) {
            throw std::runtime_error("setter/command: use double quotes around arguments with apostrophes");
        }
    }
    if (quoted)
        throw std::runtime_error("setter/command: unpaired double quote");
    if (ini.contains("paths/root")) {
        c.root = path("root", {});
        if (c.root == "/")
            throw std::runtime_error("paths/root: pick an images folder, not /");
    } else if (discover) {
        c.root = discoverRoot(c);
        if (c.root.isEmpty())
            throw std::runtime_error(("no images found. Set [paths] root=/absolute/folder in "
                                      + ini.fileName()).toStdString());
        ini.setValue("paths/root", c.root);
        ini.sync();
        if (ini.status() != QSettings::NoError)
            throw std::runtime_error(("cannot save root in " + ini.fileName()).toStdString());
        std::fprintf(stderr, "wallfold: using %s\n", qPrintable(c.root));
    }
    if (!c.root.isEmpty() || ini.contains("paths/tags")) {
        const auto fallback = c.root + "/wallfold-tags.json";
        // Folder mode never reads the tag file, so an unused bad path must not stop it (0.2.0 ignored the key).
        c.tags = c.albumSource == "tags" ? path("tags", fallback) : fallback;
    }
    ini.beginGroup("formats");
    for (const auto &album : ini.childKeys())
        c.formats[album] = ini.value(album).toString();
    return c;
}

} // namespace wallfold
