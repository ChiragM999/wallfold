// SPDX-License-Identifier: GPL-3.0-or-later
#include "core.h"
#include <QCoreApplication>
#include <QDir>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#ifdef Q_OS_MACOS
#include <QThread>
#include <unistd.h>
#endif

namespace wallfold {

int parseInterval(const QString &text)
{
    if (text.size() < 2)
        return 0;
    const auto unit = text.back();
    const int scale = unit == 's' ? 1 : unit == 'm' ? 60 : unit == 'h' ? 3600 : unit == 'd' ? 86400 : 0;
    const int longest = 7 * 86400;
    qint64 value = 0;
    for (auto ch : QStringView(text).chopped(1)) {
        if (ch < '0' || ch > '9')
            return 0;
        value = value * 10 + ch.digitValue();
        if (value > longest)
            return 0;
    }
    value *= scale;
    return value >= 10 && value <= longest ? int(value) : 0;
}

QString intervalText(int seconds)
{
    if (!seconds)
        return {};
    if (seconds % 86400 == 0)
        return QString::number(seconds / 86400) + 'd';
    if (seconds % 3600 == 0)
        return QString::number(seconds / 3600) + 'h';
    if (seconds % 60 == 0)
        return QString::number(seconds / 60) + 'm';
    return QString::number(seconds) + 's';
}

int periodSeconds(int seconds)
{
    // Short intervals get a whole number of checks, so changes keep an even rhythm.
    return qMin(600, seconds / qBound(1, seconds / 60, 6));
}

bool slideDue(qint64 changed, qint64 now, int seconds)
{
    return changed > now || changed <= now - seconds * 1000 + periodSeconds(seconds) * 500;
}

QString slideshowService(QString program)
{
    // systemd rejects quotes and backslashes in the executable even when escaped.
    // Pass such paths as an argument, with environment expansion disabled.
    const bool indirect = program.contains('"') || program.contains('\'')
        || program.contains('\\') || program.contains('$');
    if (indirect && program.contains('='))
        throw std::runtime_error("the slideshow cannot run from a path with '=' and quotes, \\ or $");
    program.replace("\\", "\\\\").replace("\"", "\\\"").replace("%", "%%").replace("$", "\\x24");
    return "[Unit]\nDescription=Wallfold slideshow\n[Service]\nType=oneshot\nExecStart="
        + QString(indirect ? ":/usr/bin/env -- " : "") + '"' + program + "\" --slide\n";
}

QString slideshowTimer(int seconds)
{
    const int period = periodSeconds(seconds);
    return "[Unit]\nDescription=Wallfold slideshow\n[Timer]\nOnActiveSec=" + QString::number(qMin(60, period))
        + "s\nOnUnitActiveSec=" + QString::number(period) + "s\nAccuracySec=" + QString::number(qMin(30, period / 6))
        + "s\n[Install]\nWantedBy=timers.target\n";
}

static const QString label = "io.github.ChiragM999.wallfold.slideshow";

QString slideshowPlist(const QString &program, int seconds)
{
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\n"
        "<key>Label</key><string>" + label + "</string>\n"
        "<key>ProgramArguments</key><array><string>" + program.toHtmlEscaped() + "</string>"
        "<string>--slide</string></array>\n<key>StartInterval</key><integer>"
        + QString::number(periodSeconds(seconds)) + "</integer>\n"
        "<key>RunAtLoad</key><true/>\n</dict></plist>\n";
}

static QString programPath()
{
    auto path = programFile();
    if (path == QCoreApplication::applicationFilePath()) {
        if (path.contains("/AppTranslocation/"))
            throw std::runtime_error("move Wallfold to Applications before enabling the slideshow");
        const auto found = QStandardPaths::findExecutable("wallfold");
        if (!found.isEmpty() && QFileInfo(found) == QFileInfo(path))
            path = found;
    }
    if (!QDir::isAbsolutePath(path) || path.contains('\n') || path.contains('\r'))
        throw std::runtime_error("invalid slideshow program path");
    return path;
}

static void writeFile(const QString &path, const QString &text)
{
    QDir().mkpath(QFileInfo(path).path());
    QSaveFile file(path);
    const auto bytes = text.toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        throw std::runtime_error((path + ": " + file.errorString()).toStdString());
}

static void removeFile(const QString &path)
{
    if (QFile::exists(path) && !QFile::remove(path))
        throw std::runtime_error(("cannot remove " + path).toStdString());
}

#ifdef Q_OS_MACOS
static QString agentPath()
{
    return QDir::homePath() + "/Library/LaunchAgents/" + label + ".plist";
}

bool slideshowOn()
{
    return QFileInfo::exists(agentPath());
}
#else
static const QString timer = "wallfold-slideshow.timer";

static QString unitDir()
{
    return Config::configHome() + "/systemd/user/";
}

bool slideshowOn()
{
    return QFileInfo(unitDir() + "timers.target.wants/" + timer).isSymLink();
}

static void checkEnvironment(const Config &config, const Runner &run, const QString &environment)
{
    if (!config.command.isEmpty())
        return;
    const auto backend = config.backend.isEmpty() ? detectBackend(run) : config.backend;
    const bool x11 = backend == "feh" || backend == "lxde" || backend == "lxqt" || backend == "xfce";
    QStringList required;
    // The timer detects the desktop again, from systemd's environment.
    const bool named = backend == "kde" || backend == "gnome" || backend == "cinnamon" || backend == "mate"
        || (x11 && backend != "feh");
    if (config.backend.isEmpty() && named)
        required << "XDG_CURRENT_DESKTOP";
    if (backend == "sway")
        required << "SWAYSOCK";
    else if (backend.startsWith("hyprpaper"))
        required << "HYPRLAND_INSTANCE_SIGNATURE";
    else if (backend == "awww" || backend == "swww")
        required << "WAYLAND_DISPLAY";
    else if (x11)
        required << "DISPLAY";
    if (x11 && !qEnvironmentVariableIsEmpty("XAUTHORITY"))
        required << "XAUTHORITY";
    for (const auto &line : environment.split('\n')) {
        const auto separator = line.indexOf('=');
        if (separator > 0 && separator + 1 < line.size())
            required.removeAll(line.left(separator));
    }
    if (!required.isEmpty())
        qWarning("wallfold: the slideshow may not reach your desktop. Run this now, and add it to your session's startup:\n"
                 "dbus-update-activation-environment --systemd %s", qPrintable(required.join(' ')));
}
#endif

void setSlideshow(const Config &config, int seconds, Runner run)
{
    if (!run)
        run = [](const QStringList &args) {
            QProcess process;
            process.start(args.first(), args.mid(1), QIODevice::ReadOnly);
            if (!process.waitForFinished(10000))
                return RunResult{-1, {}, process.errorString()};
            return RunResult{process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1,
                             QString::fromUtf8(process.readAllStandardOutput()),
                             QString::fromUtf8(process.readAllStandardError())};
        };
    const auto checked = [&](const QStringList &args) {
        const auto result = run(args);
        if (result.exitCode)
            throw std::runtime_error((args.join(' ') + " failed: " + result.error.trimmed()).toStdString());
    };
#ifdef Q_OS_MACOS
    Q_UNUSED(config)
    const auto domain = "gui/" + QString::number(getuid());
    const auto path = agentPath();
    const auto plist = seconds ? slideshowPlist(programPath(), seconds) : QString();
    if (slideshowOn()) {
        if (!run({"launchctl", "print", domain + '/' + label}).exitCode)
            checked({"launchctl", "bootout", domain, path});
        removeFile(path);
    }
    if (seconds) {
        writeFile(path, plist);
        try {
            // launchd can still be unloading the old agent just after bootout.
            const QStringList bootstrap{"launchctl", "bootstrap", domain, path};
            int failures = 0;
            while (run(bootstrap).exitCode && ++failures < 5)
                QThread::msleep(200);
            if (failures == 5)
                checked(bootstrap);
        } catch (...) {
            removeFile(path);
            throw;
        }
    }
#else
    const auto servicePath = unitDir() + "wallfold-slideshow.service";
    const auto timerPath = unitDir() + timer;
    if (!seconds) {
        if (slideshowOn())
            checked({"systemctl", "--user", "disable", "--now", timer});
        if (QFile::exists(timerPath) || QFile::exists(servicePath)) {
            removeFile(timerPath);
            removeFile(servicePath);
            checked({"systemctl", "--user", "daemon-reload"});
        }
        return;
    }
    const auto env = run({"systemctl", "--user", "show-environment"});
    if (env.exitCode)
        throw std::runtime_error(("slideshow needs a running systemd user manager: " + env.error.trimmed()).toStdString());
    checkEnvironment(config, run, env.output);
    writeFile(servicePath, slideshowService(programPath()));
    writeFile(timerPath, slideshowTimer(seconds));
    checked({"systemctl", "--user", "daemon-reload"});
    const bool enabled = slideshowOn();
    checked({"systemctl", "--user", "enable", timer});
    try {
        checked({"systemctl", "--user", "restart", timer});
    } catch (...) {
        if (!enabled)
            run({"systemctl", "--user", "disable", "--now", timer});
        throw;
    }
#endif
}

} // namespace wallfold
