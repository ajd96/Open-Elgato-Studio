#include "desktop_controller.h"

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("Open Elgato Studio"));
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);

    gst_init(nullptr, nullptr);
    // Loading this plug-in registers GstGLQt6VideoItem before QML resolves its import.
    GstElement* sink = gst_element_factory_make("qml6glsink", nullptr);
    if (!sink) {
        qCritical("GStreamer qml6glsink is unavailable. Install gstreamer1.0-qt6.");
        return 1;
    }
    gst_object_unref(sink);

    QQmlApplicationEngine engine;
    DesktopController controller;
    engine.rootContext()->setContextProperty(QStringLiteral("studio"), &controller);
    engine.load(QUrl(QStringLiteral("qrc:/studio/src/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;

    const int result = app.exec();
    controller.stopPreview();
    return result;
}
