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
QString programFile();

struct Config {
    QString root;
    QString tags;
    QString albumSource = "folders";
    QString state;
    Output previews, screens, covers, backdrop;
    QString defaultFormat = "auto";
    QString backend, command;
    QMap<QString, QString> formats;
    int interval = 1800; // seconds
    QStringList intervals{"5m", "15m", "30m", "1h", "1d"}; // F5 steps, shortest first

    static Config load(bool discover = true);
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

int parseInterval(const QString &text);
QString intervalText(int seconds);
int periodSeconds(int seconds);
bool slideDue(qint64 changed, qint64 now, int seconds);
QString slideshowService(QString program);
QString slideshowTimer(int seconds);
QString slideshowPlist(const QString &program, int seconds);
bool slideshowOn();
void setSlideshow(const Config &config, int seconds, Runner run = {});

struct State {
    QString album = All;
    QStringList order;
    int pos = -1;
    QJsonValue layout = QJsonValue::Undefined;
    qint64 changed = 0;
    int interval = 0;
    QString cards = "name";

    static State load(const QString &path);
    int slideSeconds(const Config &config) const { return interval ? interval : config.interval; }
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
QString cover(const Config &config, const QString &name, const QStringList &pool, QSet<QString> &unreadable,
              QSet<QString> &shown);
QString backdrop(const Config &config, const QString &playing);
Counts prepare(const Config &config, const Collection &collection, const State &state,
               QSet<QString> unreadable = {});

} // namespace wallfold
