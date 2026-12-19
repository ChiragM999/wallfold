// SPDX-License-Identifier: GPL-3.0-or-later
#include "core.h"
#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QSet>

#include <cstdio>

namespace wallfold {

QJsonObject readJson(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

void writeJson(const QString &path, const QJsonObject &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    const auto bytes = QJsonDocument(data).toJson(QJsonDocument::Compact);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        throw std::runtime_error((path + ": " + file.errorString()).toStdString());
}

State State::load(const QString &path)
{
    const auto obj = readJson(path);
    return {obj["album"].toString(All), obj["order"].toVariant().toStringList(),
            obj["pos"].toInt(-1), obj["layout"], obj["changed"].toInteger(),
            parseInterval(obj["interval"].toString()), obj["cards"] == "random" ? "random" : "name"};
}

void State::save(const QString &path) const
{
    writeJson(path, {{"album", album}, {"order", QJsonArray::fromStringList(order)},
                     {"pos", pos}, {"layout", layout}, {"changed", changed},
                     {"interval", intervalText(interval)}, {"cards", cards}});
}

QString State::playing() const
{
    return order.value(pos);
}

void State::step(const Collection &collection, int delta, Setter &setter)
{
    if (album != All && !collection.albums.contains(album)) {
        std::fprintf(stderr, "wallfold: album '%s' is gone, using All\n", qPrintable(album));
        album = All;
        order.clear();
        pos = -1;
    }
    const auto pool = collection.albums.value(album);
    if (pool.isEmpty())
        throw std::runtime_error(("no images in " + album).toStdString());
    QSet<QString> available(pool.begin(), pool.end());
    order.removeIf([&](const auto &file) { return !available.contains(file); });
    pos = qBound(-1, pos, int(order.size()) - 1);
    if (QSet<QString>(order.begin(), order.end()) != available || pos + delta >= order.size()) {
        // Keep history through the cursor. A completed cycle appends another whole shuffle.
        order = order.first(pos + 1);
        for (const auto &file : std::as_const(order))
            available.remove(file);
        QStringList rest;
        for (const auto &file : pool)
            if (available.isEmpty() || available.contains(file))
                rest.append(file);
        std::shuffle(rest.begin(), rest.end(), *QRandomGenerator::global());
        order.append(rest);
    }
    pos = qMax(0, pos + delta);
    // Keep the whole upcoming shuffle and up to 1000 previous images.
    const auto limit = pool.size() + 1000;
    if (order.size() > limit) {
        const auto drop = qMin(qsizetype(pos), order.size() - limit);
        order.remove(0, drop);
        pos -= drop;
    }
    const auto file = playing();
    if (file.isEmpty())
        throw std::runtime_error("shuffle position out of range");
    setter.apply(file);
    changed = QDateTime::currentMSecsSinceEpoch();
}

void State::choose(const Collection &collection, const QJsonObject &choice, Setter &setter)
{
    if (choice.contains("layout"))
        layout = choice["layout"];
    if (choice["cards"] == "name" || choice["cards"] == "random")
        cards = choice["cards"].toString();
    if (!choice.contains("album"))
        return;
    const auto name = choice["album"].toString();
    if (!collection.albums.contains(name))
        throw std::runtime_error(("no album '" + name + "'").toStdString());
    album = name;
    order.clear();
    pos = -1;
    const auto chosen = choice["file"].toString();
    if (chosen.isEmpty()) {
        step(collection, 1, setter);
        return;
    }
    order = collection.albums.value(album);
    if (!order.contains(chosen))
        throw std::runtime_error(("'" + chosen + "' is not in album '" + name + "'").toStdString());
    order.removeAll(chosen);
    std::shuffle(order.begin(), order.end(), *QRandomGenerator::global());
    order.prepend(chosen);
    pos = 0;
    setter.apply(chosen);
    changed = QDateTime::currentMSecsSinceEpoch();
}

} // namespace wallfold
