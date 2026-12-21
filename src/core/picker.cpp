// SPDX-License-Identifier: GPL-3.0-or-later
#include "core.h"
#include <QDir>
#include <QJsonArray>
#include <QSet>
#include <QRegularExpression>

namespace wallfold {

static QJsonArray missing(const Config &config, const Output &output, const QStringList &relative)
{
    QDir dir(output.directory);
    const auto entries = dir.entryList({"*.jpg"}, QDir::Files | QDir::CaseSensitive | QDir::NoSymLinks);
    QSet<QString> stale(entries.begin(), entries.end());
    QJsonArray files;
    for (const auto &path : relative)
        if (!stale.remove(copyName(path)))
            files.append(path);

    const auto directory = dir.canonicalPath();
    // Custom output folders may contain unrelated photos. Only prune hashed names there.
    const auto cache = QDir(Config::cachePath());
    const bool dedicated = !QFileInfo(output.directory).isSymLink()
        && (output.directory == cache.filePath("previews") || output.directory == cache.filePath("screens"));
    if (!stale.isEmpty() && !directory.isEmpty() && !dir.isRoot()
        && directory != QDir(config.root).canonicalPath()
        && directory != QDir(config.covers.directory).canonicalPath()) {
        for (const auto &name : stale) {
            if (!dedicated && !name.contains(QRegularExpression("^[0-9a-f]{16}[.]jpg$")))
                continue;
            if (!dir.remove(name))
                qWarning("wallfold: cannot remove %s", qPrintable(dir.filePath(name)));
        }
    }
    return files;
}

Counts prepare(const Config &config, const Collection &collection, const State &state,
               QSet<QString> unreadable)
{
    if (!QDir().mkpath(config.covers.directory))
        throw std::runtime_error(("cannot create " + config.covers.directory).toStdString());

    QJsonObject lists;
    QJsonArray albums;
    QStringList all;
    QSet<QString> shown;
    const QDir root(config.root);
    for (const auto &name : collection.names) {
        const auto pool = collection.albums.value(name);
        QStringList relative;
        for (const auto &file : pool)
            relative.append(root.relativeFilePath(file));
        if (name == All)
            all = relative;
        lists.insert(name, QJsonArray::fromStringList(relative));
        albums.append(QJsonObject{{"name", name}, {"count", pool.size()},
                                  {"cover", cover(config, name, pool, unreadable, shown)},
                                  {"badge", name == state.album ? "playing" : ""}});
    }
    const auto noPreview = missing(config, config.previews, all);
    const auto noScreen = missing(config, config.screens, all);
    const auto playing = state.playing();
    const auto preview = config.previews.directory + "/" + copyName(root.relativeFilePath(playing));
    const auto background = backdrop(config, playing);
    writeJson(config.lists(), {{"root", config.root}, {"previews", config.previews.directory},
                               {"screens", config.screens.directory}, {"noPreview", noPreview},
                               {"noScreen", noScreen}, {"albums", lists}});
    writeJson(config.picker(), {{"albums", albums}, {"current", qMax(0, collection.names.indexOf(state.album))},
                                {"currentFile", playing}, {"cards", state.cards},
                                {"slideshow", slideshowOn() ? intervalText(state.slideSeconds(config)) : ""},
                                {"currentPreview", !playing.isEmpty() && QFileInfo::exists(preview) ? preview : ""},
                                {"backdrop", background}, {"result", config.result()}, {"files", config.lists()},
                                {"layout", state.layout.isUndefined() ? QJsonValue("flow") : state.layout}});
    // Keep missing paths in the picker JSON for fallback, but only schedule readable candidates.
    const auto pending = [&](const QJsonArray &files) {
        int count = 0;
        for (const auto &file : files)
            if (!unreadable.contains(root.filePath(file.toString())))
                ++count;
        return count;
    };
    return {pending(noPreview), pending(noScreen), unreadable};
}

} // namespace wallfold
