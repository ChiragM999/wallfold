// SPDX-License-Identifier: GPL-3.0-or-later
#include "images.h"
#include <QCryptographicHash>
#include <QFileInfo>
#include <QPainter>
#include <QPainterPath>

#include <cstdio>

namespace wallfold {

static QStringList spread(const QStringList &pool, int count, int start)
{
    const auto step = qMax(1, int(pool.size()) / count);
    QStringList picks;
    for (int i = start; i < pool.size() && picks.size() < count; i += step)
        picks.append(pool[i]);
    const auto n = picks.size();
    while (n && picks.size() < count)
        picks.append(picks.at(picks.size() % n));
    return picks;
}

QString Config::formatFor(const QString &album) const
{
    const auto format = formats.value(album, defaultFormat);
    if (format != "auto")
        return format;
    static const QStringList choices{"bento", "slices", "diagonal", "collage", "grid"};
    const auto digest = QCryptographicHash::hash(album.toUtf8(), QCryptographicHash::Sha256);
    return choices.at(static_cast<unsigned char>(digest.front()) % choices.size());
}

QString cover(const Config &config, const QString &name, const QStringList &pool, QSet<QString> &unreadable)
{
    static const QMap<QString, int> counts = {{"bento", 4}, {"slices", 5}, {"diagonal", 3},
                                               {"collage", 3}, {"grid", 6}};
    auto format = config.formatFor(name);
    if (!counts.contains(format)) {
        // A typo in config.ini should cost one album its format, not every prepare.
        qWarning("wallfold: unknown cover format %s for %s, using bento", qPrintable(format), qPrintable(name));
        format = "bento";
    }
    const auto picks = spread(pool, counts[format], name == All ? pool.size() / 8 : 0);
    const auto key = (format + "\n" + picks.join('\n')).toUtf8();
    const auto hash = QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex().left(16);
    const auto path = config.covers.directory + "/" + QString::fromLatin1(hash) + ".jpg";
    if (QFileInfo::exists(path))
        return path;

    const QColor background("#0d0f12");
    QImage card(config.covers.size, QImage::Format_RGB32);
    card.fill(background);
    QPainter painter(&card);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.scale(card.width() / 960., card.height() / 540.);
    const QRect full(0, 0, 960, 540);
    const auto tile = [&](int i, QRect rect) {
        const auto &file = picks.at(i);
        if (unreadable.contains(file))
            return;
        auto image = scaledImage(file, rect.size());
        if (image.isNull()) {
            unreadable.insert(file);
            std::fprintf(stderr, "wallfold: cannot read %s\n", qPrintable(file));
            return;
        }
        painter.drawImage(rect, image);
    };
    if (picks.isEmpty()) {
        // Leave a blank card for an empty album.
    } else if (format == "bento") {
        tile(0, {0, 0, 560, 540});
        tile(1, {564, 0, 396, 268});
        tile(2, {564, 272, 196, 268});
        tile(3, {764, 272, 196, 268});
    } else if (format == "slices") {
        for (int i = 0; i < 5; ++i)
            tile(i, {193 * i, 0, 188, 540});
    } else if (format == "collage") {
        tile(0, {0, 0, 636, 540});
        tile(1, {640, 0, 320, 268});
        tile(2, {640, 272, 320, 268});
    } else if (format == "grid") {
        // The last column absorbs the extra pixel after integer division.
        for (int i = 0; i < 6; ++i)
            tile(i, {321 * (i % 3), 272 * (i / 3), i % 3 == 2 ? 318 : 317, 268});
    } else if (format == "diagonal") {
        tile(0, full);
        for (int i : {1, 2}) {
            const int x = i == 1 ? 330 : 690;
            QPainterPath clip;
            clip.addPolygon(QPolygonF{{qreal(x), 0}, {960, 0}, {960, 540}, {qreal(x - 80), 540}});
            painter.setClipPath(clip);
            tile(i, full);
            painter.setClipping(false);
        }
        painter.setPen(QPen(background, 6));
        painter.drawLine(330, 0, 250, 540);
        painter.drawLine(690, 0, 610, 540);
    }
    painter.end();
    saveJpeg(card, path, config.covers.quality);
    return path;
}

} // namespace wallfold
