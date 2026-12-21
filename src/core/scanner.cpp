// SPDX-License-Identifier: GPL-3.0-or-later
#include "core.h"
#include <QDir>
#include <QDirListing>
#include <QJsonArray>
#include <QStandardPaths>
#include <algorithm>
#include <cstdio>

namespace wallfold {

// Discovery can stop early, but must count the same files as a full scan.
static bool visit(const QString &dir, const Config &config, QStringList &result, int limit = 0)
{
    using Flag = QDirListing::IteratorFlag;
    for (const auto &entry : QDirListing(dir, Flag::ResolveSymlinks)) {
        if (entry.isDir()) {
            if (entry.isSymLink())
                continue;
            const auto path = entry.filePath();
            if (path == config.previews.directory || path == config.screens.directory
                || path == config.covers.directory)
                continue;
            if (visit(path, config, result, limit))
                return true;
        } else if (entry.isFile()) {
            const auto ext = entry.suffix().toLower();
            if ((ext == "jpg" || ext == "jpeg" || ext == "png" || ext == "webp")
                && !entry.completeBaseName().isEmpty()) {
                result.append(entry.filePath());
                if (limit && result.size() >= limit)
                    return true;
            }
        }
    }
    return false;
}

QString discoverRoot(const Config &config)
{
    const auto pictures = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    const auto home = QFileInfo(QDir::homePath()).canonicalFilePath();
    if (home.isEmpty())
        return {};
    QStringList candidates{QDir::homePath() + "/Pictures/Wallpapers", QDir::homePath() + "/Wallpapers"};
    if (!pictures.isEmpty()) {
        candidates.prepend(QDir(pictures).filePath("Wallpapers"));
        candidates.append(pictures);
    }
    candidates.removeDuplicates();
    constexpr int picturesCap = 2000;
    for (const auto &candidate : std::as_const(candidates)) {
        if (candidate.isEmpty() || !QDir::isAbsolutePath(candidate))
            continue;
        const auto dir = QDir::cleanPath(candidate);
        const auto canonical = QFileInfo(dir).canonicalFilePath();
        if (canonical.isEmpty() || canonical == "/" || canonical == home || home.startsWith(canonical + '/'))
            continue;
        QStringList matches;
        visit(dir, config, matches, candidate == pictures ? picturesCap + 1 : 1);
        if (matches.size() > picturesCap)
            throw std::runtime_error(("Pictures contains more than " + QString::number(picturesCap)
                                      + " images. Set [paths] root in " + Config::configHome()
                                      + "/wallfold/config.ini").toStdString());
        if (!matches.isEmpty())
            return dir;
    }
    return {};
}

static bool tagList(const QJsonValue &value)
{
    if (!value.isArray())
        return false;
    const auto tags = value.toArray();
    return std::all_of(tags.begin(), tags.end(), [](const QJsonValue &tag) { return tag.isString(); });
}

static bool tagAlbums(const QString &path, Collection &collection)
{
    const auto data = readJson(path);
    if (data["version"].toInt() != 1 || !data["collections"].isArray() || !data["images"].isObject())
        return false;
    const auto images = data["images"].toObject();
    const auto rules = data["collections"].toArray();
    // Validate the whole file before adding albums or warning about skipped names.
    for (const auto &tags : images)
        if (!tagList(tags))
            return false;
    for (const auto &value : rules) {
        const auto rule = value.toObject();
        if (rule["name"].toString().isEmpty())
            return false;
        for (const auto *key : {"all", "any", "none"})
            if (rule.contains(key) && !tagList(rule[key]))
                return false;
    }

    collection.names.append(All);
    QSet<QString> seen{All};
    const auto files = collection.albums.value(All);
    for (const auto &value : rules) {
        const auto rule = value.toObject();
        const auto name = rule["name"].toString();
        if (seen.contains(name)) {
            std::fprintf(stderr, "wallfold: skipping duplicate album '%s'\n", qPrintable(name));
            continue;
        }
        seen.insert(name);
        const auto all = rule["all"].toArray();
        const auto any = rule["any"].toArray();
        const auto none = rule["none"].toArray();
        QStringList matches;
        for (const auto &file : files) {
            // Untagged pictures have an empty list, so they still match rules that only exclude tags.
            const auto tags = images.value(QFileInfo(file).fileName()).toArray();
            const auto has = [&](const QJsonValue &tag) { return tags.contains(tag); };
            if (std::all_of(all.begin(), all.end(), has)
                && (!rule.contains("any") || std::any_of(any.begin(), any.end(), has))
                && std::none_of(none.begin(), none.end(), has))
                matches.append(file);
        }
        if (!matches.isEmpty()) {
            collection.names.append(name);
            collection.albums.insert(name, matches);
        }
    }
    return true;
}

Collection scan(const Config &config)
{
    Collection collection;
    auto &all = collection.albums[All];
    visit(config.root, config, all);
    // UTF-8 byte order preserves Unicode code point order.
    auto byPath = [](const QString &a, const QString &b) { return a.toUtf8() < b.toUtf8(); };
    std::sort(all.begin(), all.end(), byPath);
    if (config.albumSource == "tags") {
        if (tagAlbums(config.tags, collection))
            return collection;
        std::fprintf(stderr, "wallfold: missing, unreadable or invalid tag file %s, using folders\n",
                     qPrintable(config.tags));
    }
    const auto start = config.root.size() + (config.root.endsWith('/') ? 0 : 1);
    for (const auto &file : std::as_const(all)) {
        auto slash = file.indexOf('/', start);
        if (slash < 0)
            continue;
        auto album = file.mid(start, slash - start);
        if (album != All)
            collection.albums[album].append(file);
    }
    collection.names = collection.albums.keys();
    collection.names.removeAll(All);
    std::sort(collection.names.begin(), collection.names.end(), byPath);
    collection.names.prepend(All);
    return collection;
}

} // namespace wallfold
