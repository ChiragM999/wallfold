// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core.h"
#include <QImage>

namespace wallfold {

QImage scaledImage(const QString &source, QSize size, bool crop = true);
void saveJpeg(const QImage &image, const QString &path, int quality);

} // namespace wallfold
