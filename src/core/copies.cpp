// SPDX-License-Identifier: GPL-3.0-or-later
#include "images.h"
#include <QCryptographicHash>
#include <QDir>
#include <QMutex>
#include <QImageIOHandler>
#include <QImageReader>
#include <QSaveFile>
#include <QSet>
#include <QThreadPool>
#include <QtConcurrentMap>
#include <atomic>

#include <cstdio>

namespace wallfold {

QString copyName(const QString &relative)
{
    const auto digest = QCryptographicHash::hash(relative.toUtf8(), QCryptographicHash::Md5);
    return QString::fromLatin1(digest.toHex().left(16)) + ".jpg";
}

QImage scaledImage(const QString &source, QSize size, bool crop)
{
    QImageReader reader(source);
    reader.setAutoTransform(true);
    auto original = reader.size();
    const bool rotated = reader.transformation().testFlag(QImageIOHandler::TransformationRotate90);
    if (rotated)
        original.transpose();
    if (!original.isValid())
        return {};
    const double scale = qMax(double(size.width()) / original.width(),
                              double(size.height()) / original.height());
    const QSize fill(qRound(original.width() * scale), qRound(original.height() * scale));
    if (reader.supportsOption(QImageIOHandler::ScaledSize))
        reader.setScaledSize(rotated ? fill.transposed() : fill);
    QImage image = reader.read();
    if (image.isNull())
        return {};
    if (image.size() != fill)
        image = image.scaled(fill, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    if (crop && fill != size)
        image = image.copy((fill.width() - size.width()) / 2, (fill.height() - size.height()) / 2,
                           size.width(), size.height());
    return image;
}

void saveJpeg(const QImage &image, const QString &path, int quality)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || !image.save(&file, "JPEG", quality) || !file.commit())
        throw std::runtime_error(("cannot save " + path + ": " + file.errorString()).toStdString());
}

Counts makeCopies(const Config &config, const QStringList &files)
{
    struct Job {
        QString source, destination;
        const Output *output;
    };
    const QDir root(config.root);
    QList<Job> jobs;
    QSet<QString> scheduled;
    for (const Output *output : {&config.previews, &config.screens}) {
        QDir().mkpath(output->directory);
        for (const auto &file : files) {
            const auto path = output->directory + "/" + copyName(root.relativeFilePath(file));
            if (!QFileInfo::exists(path) && !scheduled.contains(path)) {
                scheduled.insert(path);
                jobs.append({file, path, output});
            }
        }
    }
    QThreadPool pool;
    pool.setMaxThreadCount(4);
    std::atomic_int previews = 0, screens = 0;
    QMutex mutex;
    QSet<QString> unreadable;
    QtConcurrent::blockingMap(&pool, jobs, [&](const Job &job) {
        const bool preview = job.output == &config.previews;
        auto image = scaledImage(job.source, job.output->size, preview);
        if (image.isNull()) {
            QMutexLocker lock(&mutex);
            if (!unreadable.contains(job.source)) {
                unreadable.insert(job.source);
                std::fprintf(stderr, "wallfold: cannot read %s\n", qPrintable(job.source));
            }
            return;
        }
        try {
            saveJpeg(image, job.destination, job.output->quality);
            ++(preview ? previews : screens);
        } catch (const std::exception &error) {
            qWarning("wallfold: %s", error.what());
        }
    });
    return {previews.load(), screens.load(), unreadable};
}

} // namespace wallfold
