// SPDX-License-Identifier: GPL-3.0-or-later
#include "cli.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QDir>
#include <QFileInfo>
#include <QLockFile>
#include <QProcess>
#include <cstdio>

namespace wallfold {

void refresh(const Config &config, const Collection &collection, const State &state)
{
    const auto missing = prepare(config, collection, state);
    if (missing.previews || missing.screens) {
        // Leave the original paths usable until the next refresh.
        QProcess copies;
        copies.setProgram(programFile());
        copies.setArguments({"--copies"});
        copies.setStandardOutputFile(QProcess::nullDevice());
        copies.setStandardErrorFile(QProcess::nullDevice());
        if (!copies.startDetached())
            qWarning("wallfold: could not start background copies");
    }
}

static void changeSlideshow(const Config &config, State &state, const QString &value)
{
    if (value == "off") {
        setSlideshow(config, 0);
        return;
    }
    const auto seconds = value == "on" ? state.slideSeconds(config) : parseInterval(value);
    if (!seconds)
        throw std::runtime_error("invalid slideshow interval");
    setSlideshow(config, seconds);
    state.interval = seconds;
    state.changed = QDateTime::currentMSecsSinceEpoch();
}

static int slide(const Config &config, State &state, QLockFile &locked)
{
    if (!slideDue(state.changed, QDateTime::currentMSecsSinceEpoch(), state.slideSeconds(config)))
        return 0;
    const auto active = config.root.isEmpty() ? Config::load() : config;
    const auto collection = scan(active);
    state.step(collection, 1, *makeSetter(active));
    state.save(active.state);
    const auto missing = prepare(active, collection, state);
    locked.unlock();
    if (missing.previews || missing.screens) {
        // systemd ends child processes when the oneshot service exits.
        QLockFile copying(active.covers.directory + "/copies.lock");
        if (copying.tryLock())
            makeCopies(active, collection.albums.value(All));
    }
    return 0;
}

int runCommand(const Config &config, const QStringList &args, const std::function<void()> &dismissPicker)
{
    const auto command = args.value(0);
    QElapsedTimer elapsed;
    elapsed.start();
    if (command == "--copies" || command == "index") {
        // A refresh starts a copier whenever copies are missing; only one runs at a time.
        QDir().mkpath(config.covers.directory);
        QLockFile copying(config.covers.directory + "/copies.lock");
        if (!copying.tryLock(command == "index" ? 10000 : 0)) {
            if (command == "--copies")
                return 0;
            std::fputs("wallfold: another wallfold is still making copies; try again when it finishes\n", stderr);
            return 1;
        }
        const auto collection = scan(config);
        const auto made = makeCopies(config, collection.albums.value(All));
        if (command == "--copies")
            return 0;
        const auto missing = prepare(config, collection, State::load(config.state), made.unreadable);
        std::printf("%lld images, %lld albums including All, made %d previews and %d screens in %lld ms\n",
                    qlonglong(collection.albums.value(All).size()), qlonglong(collection.names.size()),
                    made.previews, made.screens, elapsed.elapsed());
        return missing.previews || missing.screens ? 1 : 0;
    }

    if (command == "slideshow" && args.size() == 1) {
        if (slideshowOn()) {
            const auto seconds = State::load(config.state).slideSeconds(config);
            std::printf("Slideshow: every %s\n", qPrintable(intervalText(seconds)));
        } else {
            std::puts("Slideshow: off");
        }
        return 0;
    }

    QJsonObject choice;
    if (command == "picked") {
        // The picker leaves the screen at once; the desktop's own transition shows the change.
        if (dismissPicker)
            dismissPicker();
        choice = readJson(config.result());
        if (choice.isEmpty())
            return 0;
    } else if (command == "album") {
        choice.insert("album", args.mid(1).join(' '));
    } else if (command != "slideshow" && command != "--slide" && command != "prepare"
               && command != "next" && command != "prev") {
        std::fputs("usage: wallfold next | prev | album [name] | index | prepare | pick | slideshow\n", stderr);
        return 1;
    }

    // A shortcut pressed twice must not interleave load, apply and save.
    QDir().mkpath(QFileInfo(config.state).path());
    QLockFile locked(config.state + ".lock");
    if (!locked.tryLock(command == "--slide" ? 0 : 10000)) {
        if (command == "--slide" && locked.error() == QLockFile::LockFailedError)
            return 0;
        std::fputs("wallfold: another wallfold command is still running\n", stderr);
        return 1;
    }
    auto state = State::load(config.state);
    if (command == "--slide")
        return slide(config, state, locked);
    if (command == "slideshow") {
        changeSlideshow(config, state, args.last());
        if (args[1] == "on")
            state.save(config.state);
        auto picker = readJson(config.picker());
        if (!picker.isEmpty()) {
            picker["slideshow"] = slideshowOn() ? intervalText(state.slideSeconds(config)) : "";
            writeJson(config.picker(), picker);
        }
        return 0;
    }
    int result = 0;
    const auto collection = scan(config);
    if (command != "prepare") {
        auto setter = makeSetter(config);
        if (choice.isEmpty())
            state.step(collection, command == "next" ? 1 : -1, *setter);
        else
            state.choose(collection, choice, *setter);
        if (choice.contains("slideshow")) {
            try {
                changeSlideshow(config, state, choice["slideshow"].toString());
            } catch (const std::exception &error) {
                std::fprintf(stderr, "wallfold: %s\n", error.what());
                result = 1;
            }
        }
        state.save(config.state);
    }
    refresh(config, collection, state);
    return result;
}

} // namespace wallfold
