// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonObject>
#include <QMap>
#include <QSet>
#include <QSize>
#include <QStringList>
#include <functional>
#include <memory>
#include <stdexcept>

namespace wallfold {

inline const QString All = QStringLiteral("All");

struct Output {
    QString directory;
    QSize size;
    int quality = 0;
};

QString copyName(const QString &relative);

struct Config {
    QString root;
    QString state;
    Output previews, screens, covers, backdrop;
    QString defaultFormat = "auto";
    QString backend, command;
    QMap<QString, QString> formats;

    static Config load();
    static QString configHome();
    static QString cachePath();
    QString formatFor(const QString &album) const;
    QString picker() const { return covers.directory + "/picker.json"; }
    QString lists() const { return covers.directory + "/picker-files.json"; }
    QString result() const { return covers.directory + "/picked.json"; }
};

struct Collection {
    QStringList names;
    QMap<QString, QStringList> albums; // Absolute paths, including All.
};

QString discoverRoot(const Config &config);
Collection scan(const Config &config);

class Setter {
public:
    virtual ~Setter() = default;
    virtual void apply(const QString &path) = 0;
};

struct RunResult {
    int exitCode;
    QString output;
    QString error = {};
};
using Runner = std::function<RunResult(const QStringList &argv)>;

QString fileUri(const QString &path);
QString detectBackend(const Runner &run);
std::unique_ptr<Setter> makeSetter(const Config &config, Runner run = {});

struct State {
    QString album = All;
    QStringList order;
    int pos = -1;
    QJsonValue layout = QJsonValue::Undefined;

    static State load(const QString &path);
    void save(const QString &path) const;
    QString playing() const;
    void step(const Collection &collection, int delta, Setter &setter);
    void choose(const Collection &collection, const QJsonObject &choice, Setter &setter);
};

QJsonObject readJson(const QString &path);
void writeJson(const QString &path, const QJsonObject &data);

struct Counts {
    int previews = 0;
    int screens = 0;
    QSet<QString> unreadable;
};

Counts makeCopies(const Config &config, const QStringList &files);
QString cover(const Config &config, const QString &name, const QStringList &pool, QSet<QString> &unreadable);
QString backdrop(const Config &config, const QString &playing);
Counts prepare(const Config &config, const Collection &collection, const State &state,
               QSet<QString> unreadable = {});

} // namespace wallfold
