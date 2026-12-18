// SPDX-License-Identifier: GPL-3.0-or-later
#include "core.h"
#include <QDBusConnection>
#include <QDBusMessage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QDBusReply>
#include <QEventLoop>
#include <QTimer>
#include <QUuid>

namespace wallfold {

class KdeSetter final : public Setter {
public:
    void apply(const QString &path) override;
};

void KdeSetter::apply(const QString &path)
{
    const auto uri = fileUri(path);
    const auto array = QJsonDocument(QJsonArray{uri}).toJson(QJsonDocument::Compact);
    const auto quoted = QString::fromUtf8(array.sliced(1, array.size() - 2));
    auto message = QDBusMessage::createMethodCall("org.kde.plasmashell", "/PlasmaShell",
                                                   "org.kde.PlasmaShell", "evaluateScript");
    message << QStringLiteral("desktops().forEach(d => { d.wallpaperPlugin = 'org.kde.image';"
                              " d.currentConfigGroup = ['Wallpaper', 'org.kde.image', 'General'];"
                              " d.writeConfig('Image', %1); d.writeConfig('FillMode', 2); });").arg(quoted);
    auto reply = QDBusConnection::sessionBus().call(message, QDBus::Block, 5000);
    if (reply.type() == QDBusMessage::ErrorMessage)
        throw std::runtime_error(("kde: " + reply.errorMessage()).toStdString());
}

class PortalResponse final : public QObject {
    Q_OBJECT
public:
    QEventLoop loop;
    int code = -1;

public slots:
    void received(uint response, const QVariantMap &)
    {
        code = int(response);
        loop.quit();
    }
};

class PortalSetter final : public Setter {
public:
    void apply(const QString &path) override
    {
        auto bus = QDBusConnection::sessionBus();
        const QString service = "org.freedesktop.portal.Desktop";
        const QString request = "org.freedesktop.portal.Request";
        const auto token = "wallfold_" + QUuid::createUuid().toString(QUuid::Id128);
        const auto sender = bus.baseService().mid(1).replace('.', '_');
        const auto expected = "/org/freedesktop/portal/desktop/request/" + sender + "/" + token;
        PortalResponse response;
        const auto subscribe = [&](const QString &handle) {
            if (!bus.connect(service, handle, request, "Response", &response,
                             SLOT(received(uint,QVariantMap))))
                throw std::runtime_error("portal: cannot subscribe to response");
        };
        // A fast portal can reply before SetWallpaperURI returns its request handle.
        subscribe(expected);
        auto message = QDBusMessage::createMethodCall(service, "/org/freedesktop/portal/desktop",
                                                       "org.freedesktop.portal.Wallpaper", "SetWallpaperURI");
        message << QString() << fileUri(path)
                << QVariantMap{{"handle_token", token}, {"set-on", "background"}, {"show-preview", false}};
        const QDBusReply<QDBusObjectPath> reply = bus.call(message, QDBus::Block, 5000);
        if (!reply.isValid())
            throw std::runtime_error(("portal: " + reply.error().message()).toStdString());
        const auto handle = reply.value().path();
        if (handle != expected)
            subscribe(handle);
        QTimer::singleShot(30000, &response.loop, &QEventLoop::quit);
        if (response.code < 0)
            response.loop.exec();
        if (response.code < 0) {
            bus.send(QDBusMessage::createMethodCall(service, handle, request, "Close"));
            throw std::runtime_error("portal: request timed out");
        }
        if (response.code != 0)
            throw std::runtime_error(response.code == 1 ? "portal: cancelled" : "portal: request failed");
    }
};

std::unique_ptr<Setter> platformSetter(const QString &backend)
{
    if (backend == "kde")
        return std::make_unique<KdeSetter>();
    return std::make_unique<PortalSetter>();
}

} // namespace wallfold

#include "setter_dbus.moc"
