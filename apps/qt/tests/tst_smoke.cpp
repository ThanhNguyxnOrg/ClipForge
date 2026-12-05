#include <QtTest>

#include <QDir>
#include <QGuiApplication>
#include <QFileInfo>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtQml/QQmlExtensionPlugin>

#include "BatchQueueModel.hpp"
#include "EngineBridge.hpp"

#include "clipforge/audio/audio_buffer.hpp"
#include "clipforge/audio/wav_writer.hpp"

using namespace Qt::StringLiterals;

Q_IMPORT_QML_PLUGIN(ClipForgePlugin)

class TstSmoke : public QObject {
    Q_OBJECT

private slots:
    void model_handles_500_rows() {
        BatchQueueModel model;
        QStringList files;
        for (int i = 0; i < 500; ++i) {
            files.append(QStringLiteral("C:/audio/%1.wav").arg(i, 3, 10, QChar(u'0')));
        }
        model.setFiles(files);
        QCOMPARE(model.rowCount(), 500);
        model.setRowStatus(0, u"active"_s);
        model.updateProgress(0, 0.5);
        QCOMPARE(model.statusAt(0), u"active"_s);
        QCOMPARE(model.errorAt(1), QString());
        model.setRowError(1, u"boom"_s);
        QCOMPARE(model.statusAt(1), u"failed"_s);
        QCOMPARE(model.errorAt(1), u"boom"_s);
        model.clear();
        QCOMPARE(model.rowCount(), 0);
    }

    void engine_loads_window_data() {
        QTest::addColumn<QSize>("windowSize");
        QTest::newRow("default") << QSize(1200, 820);
        QTest::newRow("scaled-720p-desktop") << QSize(1024, 540);
        QTest::newRow("minimum") << QSize(760, 520);
    }

    void engine_loads_window() {
        QFETCH(QSize, windowSize);
        BatchQueueModel model;
        QStringList files;
        for (int i = 0; i < 500; ++i) {
            files.append(QStringLiteral("C:/audio/%1.wav").arg(i, 3, 10, QChar(u'0')));
        }
        model.setFiles(files);

        EngineBridge bridge;
        bridge.setQueueModel(&model);
        QQmlApplicationEngine engine;
        QStringList warnings;
        QObject::connect(
            &engine, &QQmlEngine::warnings, &engine,
            [&](const QList<QQmlError> &list) {
                for (const QQmlError &w : list) {
                    warnings.append(w.toString());
                }
            });
        engine.rootContext()->setContextProperty(u"batchModel"_s, &model);
        engine.rootContext()->setContextProperty(u"bridge"_s, &bridge);
        engine.loadFromModule(u"ClipForge"_s, u"Main"_s);
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *win = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(win);
        win->resize(windowSize);
        QTest::qWait(100);
        QCOMPARE(win->size(), windowSize);
        for (const auto *name : {"startButton", "cancelButton", "queueView", "selectedFileDetails"}) {
            auto *item = win->findChild<QQuickItem *>(QString::fromLatin1(name));
            QVERIFY(item);
            const auto bounds = item->mapRectToScene(item->boundingRect());
            QVERIFY2(bounds.top() >= 0 && bounds.bottom() <= win->height(), name);
            QVERIFY2(bounds.left() >= 0 && bounds.right() <= win->width(), name);
            QVERIFY2(bounds.width() > 0 && bounds.height() > 0, name);
        }
        QVERIFY(warnings.isEmpty());
    }

    void missing_folders_do_not_start_batch() {
        BatchQueueModel model;
        EngineBridge bridge;
        bridge.setQueueModel(&model);
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty(u"batchModel"_s, &model);
        engine.rootContext()->setContextProperty(u"bridge"_s, &bridge);
        engine.loadFromModule(u"ClipForge"_s, u"Main"_s);
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *win = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(win);
        auto *button = win->findChild<QQuickItem *>(u"startButton"_s);
        auto *cancel = win->findChild<QObject *>(u"cancelButton"_s);
        auto *input = win->findChild<QObject *>(u"inputDirField"_s);
        QVERIFY(button && cancel && input);
        QTest::qWait(50);
        QSignalSpy changed(&bridge, &EngineBridge::runningChanged);
        QTest::mouseClick(win, Qt::LeftButton, {}, button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint());
        QCOMPARE(changed.count(), 0);
        QVERIFY(!cancel->property("enabled").toBool());
        QVERIFY(input->property("invalid").toBool());
        QVERIFY(input->property("activeFocus").toBool());
        QCOMPARE(model.rowCount(), 0);
    }

    void queue_selection_shows_error_details() {
        BatchQueueModel model;
        model.setFiles({u"/recordings/interview <b>.wav"_s, u"/recordings/room.wav"_s});
        model.setRowError(0, u"Invalid WAV header"_s);
        EngineBridge bridge;
        bridge.setQueueModel(&model);
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty(u"batchModel"_s, &model);
        engine.rootContext()->setContextProperty(u"bridge"_s, &bridge);
        engine.loadFromModule(u"ClipForge"_s, u"Main"_s);
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *win = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(win);
        auto *queue = win->findChild<QQuickItem *>(u"queueView"_s);
        auto *name = win->findChild<QObject *>(u"selectedFileName"_s);
        auto *details = win->findChild<QObject *>(u"selectedFileDetails"_s);
        QVERIFY(queue && name && details);
        QTest::qWait(50);
        queue->setProperty("currentIndex", 0);
        QTRY_VERIFY(queue->property("currentItem").value<QQuickItem *>());
        auto *row = queue->property("currentItem").value<QQuickItem *>();
        QTest::mouseClick(win, Qt::LeftButton, {}, row->mapToScene(QPointF(row->width() / 2, row->height() / 2)).toPoint());
        QVERIFY(queue->hasActiveFocus());
        QCOMPARE(name->property("text").toString(), u"interview <b>.wav"_s);
        QCOMPARE(name->property("textFormat").toInt(), int(Qt::PlainText));
        auto *tip = row->findChild<QObject *>(u"fileTooltip"_s);
        QVERIFY(tip);
        auto *tipText = tip->property("contentItem").value<QQuickItem *>();
        QVERIFY(tipText);
        QVERIFY(tipText->property("text").toString().startsWith(u"/recordings/interview <b>.wav"_s));
        QCOMPARE(tipText->property("textFormat").toInt(), int(Qt::PlainText));
        QCOMPARE(details->property("text").toString(), u"Invalid WAV header"_s);
        QTest::keyClick(win, Qt::Key_Down);
        QTRY_COMPARE(name->property("text").toString(), u"room.wav"_s);
        QCOMPARE(details->property("text").toString(), u"/recordings/room.wav"_s);
    }

    void cancelled_batch_does_not_claim_unwritten_outputs() {
        BatchQueueModel model;
        model.setFiles({u"/audio/first.wav"_s});
        model.setRowStatus(0, u"cancelled"_s);
        EngineBridge bridge;
        bridge.setQueueModel(&model);
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty(u"batchModel"_s, &model);
        engine.rootContext()->setContextProperty(u"bridge"_s, &bridge);
        engine.loadFromModule(u"ClipForge"_s, u"Main"_s);
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *root = engine.rootObjects().first();
        QVERIFY(root->setProperty("cancellationRequested", true));
        emit bridge.batchFinished(false, u"Cancelled by user"_s);
        QVERIFY(!root->property("hasError").toBool());
        QVERIFY(root->property("statusMessage").toString().contains(u"completed files are kept"_s));
        auto *count = root->findChild<QObject *>(u"batchCount"_s);
        auto *queue = root->findChild<QQuickItem *>(u"queueView"_s);
        auto *details = root->findChild<QObject *>(u"selectedFileDetails"_s);
        QVERIFY(count && queue && details);
        QCOMPARE(count->property("text").toString(), u"Stopped"_s);
        QVERIFY(queue->setProperty("currentIndex", 0));
        QTRY_VERIFY(details->property("text").toString().contains(u"may already have been written"_s));
    }

    void start_button_drives_batch_data() {
        QTest::addColumn<int>("operationIndex");
        QTest::addColumn<bool>("dryRun");
        QTest::addColumn<QString>("pathSuffix");
        QTest::newRow("normalize") << 0 << false << QString();
        QTest::newRow("trim") << 1 << false << QString();
        QTest::newRow("normalize-and-trim") << 2 << false << QString();
        QTest::newRow("dry-run") << 0 << true << QString();
#ifndef Q_OS_WIN
        QTest::newRow("preserve-trailing-spaces") << 0 << false << u" "_s;
#endif
    }

    void start_button_drives_batch() {
        QFETCH(int, operationIndex);
        QFETCH(bool, dryRun);
        QFETCH(QString, pathSuffix);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto inputPath = dir.path() + u"/source"_s + pathSuffix;
        const auto outputPath = dir.path() + u"/out"_s + pathSuffix;
        QVERIFY(QDir().mkpath(inputPath));
        {
            clipforge::audio::WavFormatInfo fmt{};
            fmt.sample_format = clipforge::audio::SampleFormat::Float32;
            fmt.num_channels = 1;
            fmt.sample_rate = 1000;
            fmt.bits_per_sample = 32;
            fmt.block_align = 4;
            fmt.byte_rate = 4000;
            const auto st = clipforge::audio::WavWriter::write_file(
                std::filesystem::path((inputPath + u"/a.wav"_s).toStdWString()),
                clipforge::audio::AudioBuffer(fmt, std::vector<float>(100, 0.25f)));
            QVERIFY(st.has_value());
        }

        BatchQueueModel model;
        EngineBridge bridge;
        bridge.setQueueModel(&model);
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty(u"batchModel"_s, &model);
        engine.rootContext()->setContextProperty(u"bridge"_s, &bridge);
        engine.loadFromModule(u"ClipForge"_s, u"Main"_s);
        QVERIFY(!engine.rootObjects().isEmpty());

        auto *win = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(win != nullptr);
        auto *inputField = win->findChild<QObject *>(u"inputDirField"_s);
        auto *outputField = win->findChild<QObject *>(u"outputDirField"_s);
        auto *startButton = qobject_cast<QQuickItem *>(win->findChild<QObject *>(u"startButton"_s));
        QVERIFY(inputField != nullptr);
        QVERIFY(outputField != nullptr);
        QVERIFY(startButton != nullptr);
        QVERIFY(inputField->setProperty("text", inputPath));
        QVERIFY(outputField->setProperty("text", outputPath));
        auto *operation = win->findChild<QObject *>(u"operationBox"_s);
        auto *dryRunControl = win->findChild<QObject *>(u"dryRunBox"_s);
        auto *cancel = win->findChild<QObject *>(u"cancelButton"_s);
        QVERIFY(operation && dryRunControl && cancel);
        QVERIFY(operation->setProperty("currentIndex", operationIndex));
        QVERIFY(dryRunControl->setProperty("checked", dryRun));
        // Assert while the worker is running, not after a fast batch finishes.
        bool controlsLocked = false;
        connect(&bridge, &EngineBridge::runningChanged, win, [&] {
            if (bridge.running()) {
                controlsLocked = !startButton->isEnabled() && cancel->property("enabled").toBool()
                    && !inputField->property("enabled").toBool();
            }
        });
        QTest::qWait(50);

        QSignalSpy finished(&bridge, &EngineBridge::batchFinished);
        const QPoint pt = startButton
                              ->mapToScene(QPointF(startButton->width() / 2.0,
                                                   startButton->height() / 2.0))
                              .toPoint();
        QTest::mouseClick(win, Qt::LeftButton, {}, pt);
        for (int waited = 0; waited < 60000 && finished.isEmpty(); waited += 100) {
            QTest::qWait(100);
        }
        QVERIFY(!finished.isEmpty());
        QCOMPARE(finished.at(0).at(0).toBool(), true);
        QCOMPARE(model.rowCount(), 1);
        QCOMPARE(model.statusAt(0), u"done"_s);
        QVERIFY(controlsLocked);
        QVERIFY(startButton->isEnabled());
        QVERIFY(!cancel->property("enabled").toBool());
        QCOMPARE(QFileInfo::exists(outputPath + u"/a.wav"_s), !dryRun);
        if (!pathSuffix.isEmpty()) {
            QVERIFY(!QFileInfo::exists(outputPath.trimmed() + u"/a.wav"_s));
        }
    }
};

int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    QQuickStyle::setStyle(QStringLiteral("Fusion"));
    TstSmoke tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "tst_smoke.moc"
