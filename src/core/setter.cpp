// SPDX-License-Identifier: GPL-3.0-or-later
#include "core.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QUrl>

namespace wallfold {

std::unique_ptr<Setter> platformSetter(const QString &backend);

QString fileUri(const QString &path)
{
    // Encode punctuation, including commas and apostrophes, but keep path separators.
    return "file://" + QString::fromLatin1(QUrl::toPercentEncoding(path, "/"));
}

[[maybe_unused]] static RunResult runProcess(const QStringList &argv)
{
    QProcess process;
    process.start(argv.first(), argv.mid(1), QIODevice::ReadOnly);
    if (!process.waitForStarted(5000))
        return {-1, {}, process.errorString()};
    const bool finished = process.waitForFinished(5000);
    if (!finished) {
        process.kill();
        process.waitForFinished();
        return {-1, {}, "timed out after 5 seconds"};
    }
    return {process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1,
            QString::fromUtf8(process.readAllStandardOutput()), QString::fromUtf8(process.readAllStandardError())};
}

QString detectBackend(const Runner &run)
{
#ifdef Q_OS_MACOS
    Q_UNUSED(run)
    return "macos";
#else
    const auto desktops = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toLower().split(':');
    for (const auto &desktop : desktops) {
        if (desktop == "x-cinnamon")
            return "cinnamon";
        if (desktop == "pantheon" || desktop == "unity")
            return "gnome";
        if (desktop == "kde" || desktop == "gnome" || desktop == "cinnamon"
            || desktop == "mate" || desktop == "xfce" || desktop == "sway")
            return desktop;
    }
    const bool hyprland = desktops.contains("hyprland") || !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE");
    if (hyprland) {
        // Newer hyprpaper releases advertise listactive instead of listloaded.
        for (const QString &probe : QStringList{"listloaded", "listactive"}) {
            const auto reply = run({"hyprctl", "hyprpaper", probe});
            const auto output = reply.output.trimmed();
            if (reply.exitCode == 0 && !output.isEmpty() && !output.startsWith("unknown", Qt::CaseInsensitive))
                return probe == "listloaded" ? "hyprpaper-legacy" : "hyprpaper";
        }
    } else if (!qEnvironmentVariableIsEmpty("SWAYSOCK")) {
        return "sway";
    }
    const auto session = qEnvironmentVariable("XDG_SESSION_TYPE").toLower();
    if (hyprland || session == "wayland" || (session.isEmpty() && !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY"))) {
        for (const auto *tool : {"awww", "swww"})
            if (run({tool, "query"}).exitCode == 0)
                return tool;
    } else if (session == "x11" || (session.isEmpty() && !qEnvironmentVariableIsEmpty("DISPLAY"))) {
        if (desktops.contains("lxqt"))
            return "lxqt";
        if (desktops.contains("lxde"))
            return "lxde";
        return "feh";
    }
    return "portal";
#endif
}

static QString swayPath(const QString &path)
{
    // Sway parses IPC separators first, strips quotes, then applies wordexp to the path.
    QString quoted = "\"";
    for (const auto ch : path) {
        if (ch == '\n' || ch == '\r')
            throw std::runtime_error("sway: newline in image path");
        if (QStringLiteral("\\\"'$`*?[]{}()|&;<>").contains(ch))
            quoted += '\\';
        quoted += ch;
    }
    return quoted + '"';
}

class ProcessSetter final : public Setter {
    QString backend;
    QStringList command;
    Runner run;

    QString checked(const QStringList &argv) const
    {
        const auto result = run(argv);
        if (result.exitCode != 0) {
            const auto error = result.error.trimmed();
            auto message = backend + ": " + argv.first() + " failed";
            if (!error.isEmpty())
                message += ": " + error;
            throw std::runtime_error(message.toStdString());
        }
        return result.output;
    }

public:
    ProcessSetter(QString name, QStringList args, Runner runner)
        : backend(std::move(name)), command(std::move(args)), run(std::move(runner)) {}

    void apply(const QString &path) override
    {
        if (!command.isEmpty()) {
            auto args = command;
            for (auto &arg : args)
                arg.replace("{path}", path);
            checked(args);
        } else if (backend == "gnome") {
            const QString schema = "org.gnome.desktop.background";
            const auto keys = checked({"gsettings", "list-keys", schema}).split('\n');
            checked({"gsettings", "set", schema, "picture-uri", fileUri(path)});
            if (keys.contains("picture-uri-dark"))
                checked({"gsettings", "set", schema, "picture-uri-dark", fileUri(path)});
            checked({"gsettings", "set", schema, "picture-options", "zoom"});
        } else if (backend == "cinnamon") {
            checked({"gsettings", "set", "org.cinnamon.desktop.background", "picture-uri", fileUri(path)});
        } else if (backend == "mate") {
            checked({"gsettings", "set", "org.mate.background", "picture-filename", path});
        } else if (backend == "xfce") {
            const QStringList base{"xfconf-query", "-c", "xfce4-desktop"};
            const auto properties = checked(base + QStringList{"-l"}).split('\n');
            bool found = false;
            for (const auto &property : properties) {
                if (property.endsWith("/last-image")) {
                    checked(base + QStringList{"-p", property, "-s", path});
                    found = true;
                }
            }
            if (!found)
                throw std::runtime_error("xfce: no last-image properties");
        } else if (backend == "sway") {
            checked({"swaymsg", "output", "*", "bg", swayPath(path), "fill"});
        } else if (backend == "hyprpaper" || backend == "hyprpaper-legacy") {
            if (path.contains(','))
                throw std::runtime_error("hyprpaper: commas in image paths are unsupported");
            const auto json = checked({"hyprctl", "-j", "monitors"});
            const auto monitors = QJsonDocument::fromJson(json.toUtf8()).array();
            if (monitors.isEmpty())
                throw std::runtime_error("hyprpaper: no active monitors");
            const bool legacy = backend == "hyprpaper-legacy";
            const auto send = [&](const QString &action, const QString &argument) {
                const auto reply = checked({"hyprctl", "hyprpaper", action, argument}).trimmed();
                if (!reply.isEmpty() && reply != "ok")
                    throw std::runtime_error((backend + ": " + reply).toStdString());
            };
            if (legacy)
                send("preload", path);
            for (const auto &monitor : monitors) {
                const auto name = monitor.toObject().value("name").toString();
                if (name.isEmpty())
                    throw std::runtime_error("hyprpaper: missing monitor name");
                send("wallpaper", name + "," + path + (legacy ? "" : ",cover"));
            }
            if (legacy)
                send("unload", "unused");
        } else if (backend == "awww" || backend == "swww") {
            checked({backend, "img", path});
        } else if (backend == "lxqt") {
            checked({"pcmanfm-qt", "--set-wallpaper", path, "--wallpaper-mode=zoom"});
        } else if (backend == "lxde") {
            checked({"pcmanfm", "--set-wallpaper", path, "--wallpaper-mode=crop"});
        } else if (backend == "feh") {
            checked({"feh", "--no-fehbg", "--bg-fill", path});
        } else {
            throw std::runtime_error(("unknown setter backend: " + backend).toStdString());
        }
    }
};

std::unique_ptr<Setter> makeSetter(const Config &config, Runner run)
{
#ifdef Q_OS_MACOS
    Q_UNUSED(config)
    Q_UNUSED(run)
    return platformSetter("macos");
#else
    if (!run)
        run = runProcess;
    if (!config.command.isEmpty()) {
        const auto args = QProcess::splitCommand(config.command);
        if (args.isEmpty() || args.first().contains("{path}") || !config.command.contains("{path}"))
            throw std::runtime_error("command: expected a program and an argument containing {path}");
        return std::make_unique<ProcessSetter>("command", args, run);
    }
    const auto backend = config.backend.isEmpty() ? detectBackend(run) : config.backend;
    if (backend == "kde" || backend == "portal")
        return platformSetter(backend);
    return std::make_unique<ProcessSetter>(backend, QStringList{}, run);
#endif
}

} // namespace wallfold
