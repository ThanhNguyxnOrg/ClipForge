#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QScreen>
#include <QWindow>
#include <QtQml/QQmlExtensionPlugin>

#include "BatchQueueModel.hpp"
#include "EngineBridge.hpp"

using namespace Qt::StringLiterals;

Q_IMPORT_QML_PLUGIN(ClipForgePlugin)

int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    app.setWindowIcon(QIcon(u":/qt/qml/ClipForge/assets/clipforge-logo.svg"_s));
    // Fusion allows full background/contentItem customization;
    // the native Windows style rejects it with runtime warnings.
    QQuickStyle::setStyle(QStringLiteral("Fusion"));
    QQmlApplicationEngine engine;

    BatchQueueModel model;
    EngineBridge bridge;
    bridge.setQueueModel(&model);
    engine.rootContext()->setContextProperty(u"batchModel"_qs, &model);
    engine.rootContext()->setContextProperty(u"bridge"_qs, &bridge);

    engine.loadFromModule(u"ClipForge"_s, u"Main"_s);
    if (engine.rootObjects().isEmpty()) {
        return 1;
    }
    if (auto *window = qobject_cast<QWindow *>(engine.rootObjects().first())) {
        // QML Screen.desktopAvailable* spans virtual siblings. Use the actual
        // launch screen's work area, including the native window decorations.
        const auto area = window->screen()->availableGeometry();
        const auto contentSize = area.marginsRemoved(window->frameMargins()).size();
        window->setMinimumSize(window->minimumSize().boundedTo(contentSize));
        window->resize(window->size().boundedTo(contentSize));
        window->setFramePosition(area.topLeft());
    }
    return app.exec();
}
