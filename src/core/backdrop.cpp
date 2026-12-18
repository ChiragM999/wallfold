// SPDX-License-Identifier: GPL-3.0-or-later
#include "images.h"
#include <QDir>

namespace wallfold {

// Sliding box filter with clamped edges. Transpose on output so each pass reads rows.
static QImage blurRows(const QImage &src, int radius)
{
    QImage dest(src.height(), src.width(), QImage::Format_RGB32);
    const int count = radius * 2 + 1;
    for (int y = 0; y < src.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        int red = 0, green = 0, blue = 0;
        const auto add = [&](int x, int sign) {
            const auto pixel = row[qBound(0, x, src.width() - 1)];
            red += sign * qRed(pixel);
            green += sign * qGreen(pixel);
            blue += sign * qBlue(pixel);
        };
        for (int x = -radius; x <= radius; ++x)
            add(x, 1);
        for (int x = 0; x < src.width(); ++x) {
            dest.setPixel(y, x, qRgb((red + radius) / count, (green + radius) / count,
                                      (blue + radius) / count));
            add(x - radius, -1);
            add(x + radius + 1, 1);
        }
    }
    return dest;
}

QString backdrop(const Config &config, const QString &playing)
{
    if (playing.isEmpty())
        return {};
    const auto &output = config.backdrop;
    const auto name = copyName(QDir(config.root).relativeFilePath(playing));
    const auto path = output.directory + "/backdrop-" + name;
    if (QFileInfo::exists(path))
        return path;
    const auto preview = config.previews.directory + "/" + name;
    auto image = scaledImage(QFileInfo::exists(preview) ? preview : playing, output.size);
    if (image.isNull())
        return {};
    image = image.convertToFormat(QImage::Format_RGB32);
    // Widths 15, 15, 17 approximate a Gaussian with sigma 8.
    for (int radius : {7, 7, 8})
        image = blurRows(blurRows(image, radius), radius);
    for (int y = 0; y < image.height(); ++y) {
        auto *row = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const auto color = QColor::fromRgb(row[x]).toHsl();
            row[x] = QColor::fromHslF(color.hslHueF(), qMin(1.f, color.hslSaturationF() * 1.1f),
                                      color.lightnessF() * .8f).rgb();
        }
    }
    saveJpeg(image, path, output.quality);
    QDir directory(output.directory);
    for (const auto &old : directory.entryList({"backdrop-*.jpg"}, QDir::Files))
        if (directory.filePath(old) != path)
            directory.remove(old);
    return path;
}

} // namespace wallfold
