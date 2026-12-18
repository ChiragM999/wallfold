// SPDX-License-Identifier: GPL-3.0-or-later
#include "cli.h"
#include <QCoreApplication>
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
        copies.setProgram(QCoreApplication::applicationFilePath());
        copies.setArguments({"--copies"});
        copies.setStandardOutputFile(QProcess::nullDevice());
        copies.setStandardErrorFile(QProcess::nullDevice());
        if (!copies.startDetached())
            qWarning("wallfold: could not start background copies");
    }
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
    } else if (command != "prepare" && command != "next" && command != "prev") {
        std::fputs("usage: wallfold next | prev | album [name] | index | prepare | pick\n", stderr);
        return 1;
    }

    // A shortcut pressed twice must not interleave load, apply and save.
    QDir().mkpath(QFileInfo(config.state).path());
    QLockFile locked(config.state + ".lock");
    if (!locked.tryLock(10000)) {
        std::fputs("wallfold: another wallfold command is still running\n", stderr);
        return 1;
    }
    auto state = State::load(config.state);
    const auto collection = scan(config);
    if (command != "prepare") {
        auto setter = makeSetter(config);
        if (choice.isEmpty())
            state.step(collection, command == "next" ? 1 : -1, *setter);
        else
            state.choose(collection, choice, *setter);
        state.save(config.state);
    }
    refresh(config, collection, state);
    return 0;
}

} // namespace wallfold
