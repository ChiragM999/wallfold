// SPDX-License-Identifier: GPL-3.0-or-later
#include "core.h"
#include <QDir>
#include <QDirListing>
#include <QStandardPaths>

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

Collection scan(const Config &config)
{
    Collection collection;
    auto &all = collection.albums[All];
    visit(config.root, config, all);
    // UTF-8 byte order preserves Unicode code point order.
    auto byPath = [](const QString &a, const QString &b) { return a.toUtf8() < b.toUtf8(); };
    std::sort(all.begin(), all.end(), byPath);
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
