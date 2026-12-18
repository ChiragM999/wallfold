// SPDX-License-Identifier: GPL-3.0-or-later
#include <QQmlEngine>
#include <QOpenGLContext>
#include <QQuickGraphicsDevice>
#include <QtCore>
#include <QGuiApplication>
#include <QOffscreenSurface>
#include <QOpenGLFramebufferObject>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickRenderControl>
#include <QQuickRenderTarget>
#include <QQuickWindow>
#include <stdexcept>

static void require(bool ok, const QString &message)
{
    if (!ok)
        throw std::runtime_error(message.toStdString());
}

class Clock : public QAnimationDriver
{
  public:
    qint64 ms = 0;
    qint64 elapsed() const override { return ms - origin; }
    void advance() override
    {
        if (isRunning())
            advanceAnimation();
    }

  protected:
    // Qt expects elapsed time relative to each restart after an idle interval.
    void start() override
    {
        origin = ms;
        QAnimationDriver::start();
    }

  private:
    qint64 origin = 0;
};

class Recorder : public QObject
{
    Q_OBJECT
  public:
    QQuickItem *content = nullptr;
    QQmlContext *context = nullptr;
    QUrl url;

    Q_INVOKABLE QQuickItem *overlay(QString source)
    {
        QQmlComponent component(context->engine());
        if (!source.trimmed().startsWith("import "))
            source.prepend("import QtQuick\n");
        component.setData(source.toUtf8(), url.resolved(QUrl("Overlay.qml")));
        QObject *object = component.isReady() ? component.beginCreate(context) : nullptr;
        auto *item = qobject_cast<QQuickItem *>(object);
        if (item) {
            item->setParent(content);
            item->setParentItem(content);
            item->setZ(1e9);
        }
        if (object)
            component.completeCreate();
        if (!item || component.isError()) {
            delete object;
            context->engine()->throwError("Invalid overlay: " + component.errorString());
            return nullptr;
        }
        return item;
    }
};

static int loading(QQuickItem *item)
{
    int count = item->inherits("QQuickImage") && item->property("status").toInt() == 2;
    for (auto *child : item->childItems())
        count += loading(child);
    return count;
}

static void record(QStringList args)
{
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOptions({{"qml", "Local QML file", "file"},
                       {"script", "Timeline JSON", "file"},
                       {"out", "MP4 or PNG directory", "path"},
                       {"size", "Logical dimensions", "WxH", "1920x1080"},
                       {"fps", "Frames per second", "fps", "60"},
                       {"dpr", "Pixel ratio", "ratio", "1"}});
    parser.process(args);
    const auto size = parser.value("size").split('x');
    const QSize logical(size.value(0).toInt(), size.value(1).toInt());
    const int fps = parser.value("fps").toInt();
    const double dpr = parser.value("dpr").toDouble();
    const QString out = parser.value("out");
    const bool video = out.endsWith(".mp4", Qt::CaseInsensitive);
    require(!out.isEmpty() && parser.isSet("qml") && parser.isSet("script"), parser.helpText());
    require(size.size() == 2 && !logical.isEmpty() && fps > 0 && fps <= 1000 && dpr > 0 &&
                std::isfinite(dpr) && dpr * qMax(logical.width(), logical.height()) <= 32768,
            "Invalid dimensions, fps or pixel ratio");
    const QSize pixels = logical * dpr;
    require(!pixels.isEmpty() && (!video || !(logical.width() % 2 || logical.height() % 2)),
            "Empty target or odd MP4 dimensions");
    QFile file(parser.value("script"));
    require(file.open(QIODevice::ReadOnly), "Cannot open timeline");
    QJsonParseError error;
    auto script = QJsonDocument::fromJson(file.readAll(), &error).object();
    require(!error.error, error.errorString());
    const double duration = script["duration"].toDouble();
    require(duration > 0 && duration * fps <= INT_MAX && script["steps"].isArray(),
            "Expected positive duration and steps array");
    QList<QJsonValue> steps;
    for (QJsonValue step : script["steps"].toArray()) {
        require(step["t"].toDouble(-1) >= 0 && step["js"].isString(), "Invalid step");
        steps.append(step);
    }
    std::stable_sort(steps.begin(), steps.end(),
                     [](auto a, auto b) { return a["t"].toDouble() < b["t"].toDouble(); });

    Clock clock;
    clock.install();
    QQuickWindow::setSceneGraphBackend("rhi");
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
    QOpenGLContext gl;
    require(gl.create(), "OpenGL unavailable");
    QOffscreenSurface surface;
    surface.setFormat(gl.format());
    surface.create();
    require(gl.makeCurrent(&surface), "Cannot activate OpenGL");
    QOpenGLFramebufferObject fbo(pixels, QOpenGLFramebufferObject::CombinedDepthStencil);
    require(fbo.isValid(), "Cannot allocate framebuffer");
    QQuickRenderControl control;
    QQuickWindow window(&control);
    window.resize(logical);
    window.contentItem()->setSize(logical);
    window.setGraphicsDevice(QQuickGraphicsDevice::fromOpenGLContext(&gl));
    require(control.initialize(), "Render control initialization failed");
    auto target = QQuickRenderTarget::fromOpenGLTexture(fbo.texture(), pixels);
    target.setDevicePixelRatio(dpr);
    window.setRenderTarget(target);

    Recorder rec;
    QQmlEngine engine;
    rec.url = QUrl::fromLocalFile(QFileInfo(parser.value("qml")).absoluteFilePath());
    rec.content = window.contentItem();
    engine.rootContext()->setContextProperty("rec", &rec);
    QQmlComponent component(&engine, rec.url);
    require(component.isReady(), component.errorString());
    std::unique_ptr<QObject> root(component.beginCreate(engine.rootContext()));
    require(bool(root), component.errorString());
    rec.context = qmlContext(root.get());
    auto *source = qobject_cast<QQuickWindow *>(root.get());
    auto *item = qobject_cast<QQuickItem *>(root.get());
    if (source) {
        source->setProperty("visibility", QWindow::Hidden);
        source->resize(logical);
        source->contentItem()->setSize(logical);
    } else if (item) {
        item->setParentItem(rec.content);
        item->setSize(logical);
    }
    component.completeCreate();
    require(source || item, "Expected Window or Item root");
    require(!component.isError(), component.errorString());
    if (source) {
        source->hide();
        source->resize(logical);
        source->contentItem()->setSize(logical);
        // Move only visual ownership, keeping the original ids and bindings alive.
        const auto children = source->contentItem()->childItems();
        for (auto *child : children)
            child->setParentItem(rec.content);
    }

    QProcess encoder;
    if (video) {
        auto dimensions = [](QSize s) { return QString("%1x%2").arg(s.width()).arg(s.height()); };
        QStringList options{"-loglevel",
                            "error",
                            "-y",
                            "-f",
                            "rawvideo",
                            "-pix_fmt",
                            "rgba",
                            "-s",
                            dimensions(pixels),
                            "-r",
                            QString::number(fps),
                            "-i",
                            "-"};
        if (logical != pixels)
            options << "-vf" << "scale=" + dimensions(logical) + ":flags=lanczos";
        options << "-c:v" << "libx264" << "-preset" << "slow" << "-crf" << "16"
                << "-pix_fmt" << "yuv420p" << "-movflags" << "+faststart" << out;
        encoder.setProcessChannelMode(QProcess::ForwardedChannels);
        encoder.start("ffmpeg", options);
        require(encoder.waitForStarted(), "Cannot start ffmpeg");
    } else {
        require(QDir().mkpath(out), "Cannot create PNG directory");
    }

    QElapsedTimer total;
    total.start();
    const int frames = std::ceil(duration * fps);
    for (int i = 0; i < frames; ++i) {
        QElapsedTimer frame;
        frame.start();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCoreApplication::processEvents();
        clock.ms = qRound64(1000.0 * i / fps);
        clock.advance();
        while (!steps.empty() && steps.first()["t"].toDouble() <= double(i) / fps) {
            QQmlExpression expression(rec.context, root.get(), steps.takeFirst()["js"].toString());
            expression.evaluate();
            require(!expression.hasError(), expression.error().toString());
        }
        // Recording time is frozen while images decode, so a slow load never shows as a blank card.
        QElapsedTimer waited;
        waited.start();
        while (loading(rec.content) && waited.elapsed() < 4000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            QThread::msleep(1);
        }
        if (source)
            window.setColor(source->color());
        control.polishItems();
        require(gl.makeCurrent(&surface), "OpenGL context lost");
        control.beginFrame();
        control.sync();
        control.render();
        control.endFrame();
        const auto image = fbo.toImage().convertToFormat(QImage::Format_RGBA8888);
        require(!image.isNull(), "Readback failed");
        if (int n = loading(rec.content))
            qInfo() << "frame" << i << "loading images" << n;
        if (source)
            emit source->frameSwapped();
        if (video) {
            const auto bytes = image.sizeInBytes();
            require(encoder.write(reinterpret_cast<const char *>(image.constBits()), bytes) ==
                        bytes,
                    "ffmpeg write failed");
            while (encoder.bytesToWrite())
                require(encoder.waitForBytesWritten(-1), "ffmpeg pipe closed");
        } else {
            require(image.save(QDir(out).filePath(QString("%1.png").arg(i, 6, 10, QChar('0')))),
                    "Cannot save PNG");
        }
        QCoreApplication::processEvents();
        if (i == 0 && root->property("settled").isValid())
            qInfo() << "settled after first swap:" << root->property("settled").toBool();
        const auto remaining = 1000000000LL / fps - frame.nsecsElapsed();
        if (remaining > 0)
            QThread::sleep(std::chrono::nanoseconds(remaining));
    }
    qInfo() << frames << "frames at" << frames * 1e9 / total.nsecsElapsed() << "fps";
    if (video) {
        encoder.closeWriteChannel();
        require(encoder.waitForFinished(-1) && encoder.exitStatus() == QProcess::NormalExit &&
                    encoder.exitCode() == 0,
                "ffmpeg failed");
        qInfo() << "Including final encode:" << frames * 1e9 / total.nsecsElapsed() << "fps";
    }
    control.invalidate();
    clock.uninstall();
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QSG_RENDER_LOOP", "basic");
    qputenv("QT_FORCE_STDERR_LOGGING", "1");
    for (auto name :
         {"QML_XHR_ALLOW_FILE_READ", "QML_XHR_ALLOW_FILE_WRITE", "QSG_TRANSIENT_IMAGES"})
        if (!qEnvironmentVariableIsSet(name))
            qputenv(name, "1");
    int split = 1;
    QStringList args{QString::fromLocal8Bit(argv[0])};
    while (split < argc && QByteArrayView(argv[split]) != "--")
        args << QString::fromLocal8Bit(argv[split++]);
    int count = 1;
    for (int i = split + 1; i < argc; ++i)
        argv[count++] = argv[i];
    argv[count] = nullptr;
    QGuiApplication app(count, argv);
    try {
        record(args);
        return 0;
    } catch (const std::exception &error) {
        qCritical().noquote() << error.what();
        return 1;
    }
}

#include "main.moc"
