// The Origami app. Phase 1: the window, the Prism and the module rail.
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("origami"));
    app.setApplicationDisplayName(QStringLiteral("Origami"));
    app.setDesktopFileName(QStringLiteral("origami"));
    app.setWindowIcon(QIcon(QStringLiteral(":/qt/qml/Origami/icons/origami.svg")));

    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("Origami", "Main");
    return app.exec();
}
