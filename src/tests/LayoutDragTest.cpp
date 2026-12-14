#include "GraphicsSceneAdjustment.h"

#include <QGraphicsRectItem>
#include <QGraphicsView>
#include <QtTest>

class LayoutDragTest : public QObject {
  Q_OBJECT

 private slots:
  void dragAcrossPageEdge() {
    GraphicsSceneAdjustment scene(true, false, nullptr);
    auto* mark = scene.addRect(-100, -100, 200, 200);
    mark->setFlag(QGraphicsItem::ItemIsMovable);
    mark->setPos(-14000, 7000);
    scene.setPageLayout({});

    QGraphicsView view(&scene);
    view.scale(0.05, 0.05);
    view.resize(985, 1410);
    view.show();
    QApplication::processEvents();

    const auto bounds = scene.sceneRect();
    const auto start = view.mapFromScene(mark->pos());
    const auto end = start + QPoint(-385, 179);
    const auto target = view.mapToScene(end);
    auto* viewport = view.viewport();
    QTest::mousePress(viewport, Qt::LeftButton, Qt::NoModifier, start);
    QCOMPARE(scene.mouseGrabberItem(), mark);

    QMouseEvent move(QEvent::MouseMove, end, viewport->mapToGlobal(end),
                     Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(viewport, &move);
    QVERIFY(!bounds.contains(mark->sceneBoundingRect()));
    // LayoutWindow refreshes the page geometry after positioning the glyphs.
    scene.setPageLayout({});
    QApplication::processEvents();
    QCOMPARE(scene.sceneRect(), bounds);
    QCOMPARE(view.mapToScene(end), target);
    QCOMPARE(mark->pos(), target);

    QTest::mouseRelease(viewport, Qt::LeftButton, Qt::NoModifier, end);
    QVERIFY(!scene.mouseGrabberItem());
    QVERIFY(scene.sceneRect().contains(mark->sceneBoundingRect()));
    QCOMPARE(mark->pos(), target);
  }
};

QTEST_MAIN(LayoutDragTest)
#include "LayoutDragTest.moc"
