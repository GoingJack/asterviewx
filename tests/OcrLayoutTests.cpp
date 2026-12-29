#include "ocr/OcrLayout.h"

#include <QTest>

using Ocr::Layout;
using Ocr::Line;

class OcrLayoutTests final : public QObject {
  Q_OBJECT

 private slots:
  void emptyAndInvalidWords() {
    const Layout layout({Line{}, Line{{" ", {0, 0, 2, 2}}, {"invalid", {}}}});
    QVERIFY(layout.text().isEmpty());
    QCOMPARE(layout.positionAt({1, 1}, true), -1);
    QCOMPARE(layout.lineAt({1, 1}), qMakePair(-1, 0));
    QVERIFY(layout.rectangles(0, 2).isEmpty());
  }

  void mixedScriptsAndPunctuation() {
    const Layout layout({
        Line{{"你", {0, 0, 9, 10}}, {"好", {10, 0, 9, 10}}, {"，", {20, 5, 3, 4}},
             {"世界", {25, 0, 19, 10}}, {"！", {45, 0, 3, 10}}},
        Line{},
        Line{{" OCR ", {0, 20, 18, 10}}, {"识别", {19, 20, 20, 10}},
             {"Qt", {43, 20, 12, 10}}, {"6", {59, 20, 6, 10}}},
        Line{{"Hello", {0, 40, 25, 10}}, {",", {26, 46, 2, 4}},
             {"world", {33, 40, 28, 10}}, {"!", {61, 40, 3, 10}}},
        Line{{"3", {0, 60, 6, 10}}, {".", {6, 68, 2, 2}}, {"14", {9, 60, 12, 10}},
             {"%", {22, 60, 6, 10}}}});
    QCOMPARE(layout.text(), QStringLiteral("你好，世界！\nOCR识别 Qt 6\nHello, world!\n3.14%"));
  }

  void fragmentsFromChineseRecognizer() {
    const Layout layout({
        Line{{"Aste", {316, 48, 86, 33}}, {"rViewX", {408, 47, 136, 34}},
             {"2026", {558, 48, 96, 33}}},
        Line{{"Hello", {44, 126, 99, 35}}, {"World", {157, 126, 119, 35}},
             {"！", {283, 128, 6, 33}}, {"1", {779, 127, 12, 33}},
             {"88", {802, 128, 46, 33}}, {".", {852, 155, 6, 6}}, {"00", {862, 128, 46, 33}}}});
    QCOMPARE(layout.text(), QStringLiteral("AsterViewX 2026\nHello World！ 188.00"));
  }

  void selectAcrossWordsAndLines() {
    const Layout layout({Line{{"abc", {10, 10, 30, 10}}, {"def", {50, 10, 30, 10}}},
                         Line{{"中文", {12, 30, 20, 10}}}});
    QCOMPARE(layout.positionAt({8, 15}), -1);
    QCOMPARE(layout.positionAt({8, 15}, true), 0);
    QCOMPARE(layout.positionAt({41, 15}), 3);
    QCOMPARE(layout.positionAt({49, 15}), 4);
    QCOMPARE(layout.positionAt({25, 25}), -1);
    QCOMPARE(layout.positionAt({33, 45}, true), 10);
    QCOMPARE(layout.lineAt({46, 15}), qMakePair(0, 7));
    QCOMPARE(layout.lineAt({15, 35}), qMakePair(8, 2));
    QCOMPARE(layout.lineAt({40, 35}), qMakePair(-1, 0));

    const int first = layout.positionAt({21, 16});
    const int end = layout.positionAt({23, 34});
    QCOMPARE(layout.text().mid(first, end - first), QStringLiteral("bc def\n中"));
    const auto boxes = layout.rectangles(first, end - first);
    QCOMPARE(boxes.size(), 3);
    QCOMPARE(boxes.at(0), QRectF(20, 10, 20, 10));
    QCOMPARE(boxes.at(1), QRectF(50, 10, 30, 10));
    QCOMPARE(boxes.at(2), QRectF(12, 30, 10, 10));
    QVERIFY(layout.rectangles(3, 1).isEmpty());
    QVERIFY(layout.rectangles(7, 1).isEmpty());
    QVERIFY(layout.rectangles(10, 2).isEmpty());
    QVERIFY(layout.rectangles(-1, 1).isEmpty());
    QVERIFY(layout.rectangles(1, 0).isEmpty());
    QCOMPARE(layout.rectangles(9, 99).value(0), QRectF(22, 30, 10, 10));
  }

  void dragBeyondShortLine() {
    const Layout layout({Line{{"short", {0, 0, 40, 14}}},
                         Line{{"a much longer second line", {0, 22, 200, 14}}},
                         Line{{"end", {0, 44, 24, 14}}}});
    QCOMPARE(layout.positionAt({75, 7}), -1);
    QCOMPARE(layout.positionAt({75, 7}, true), 5);
    QCOMPARE(layout.positionAt({75, 51}, true), int(layout.text().size()));
  }

  void wholeGraphemesOnly() {
    const Layout layout({Line{{QStringLiteral("A\u0301\U0001F680文"), {10, 10, 50, 15}}}});
    QCOMPARE(layout.text().size(), 5);
    QCOMPARE(layout.positionAt({11, 12}), 0);
    QCOMPARE(layout.positionAt({19, 12}), 2);
    QCOMPARE(layout.positionAt({39, 12}), 4);
    QCOMPARE(layout.positionAt({59, 12}), 5);
    QCOMPARE(layout.rectangles(1, 2).value(0), QRectF(10, 10, 30, 15));
  }

  void overlappingLineBounds() {
    const Layout layout({Line{{"A", {0, 0, 10, 10}}, {"B", {110, 12, 10, 10}}},
                         Line{{"C", {0, 15, 10, 10}}, {"D", {110, 27, 10, 10}}}});
    QCOMPARE(layout.lineAt({2, 17}), qMakePair(4, 3));
    QCOMPARE(layout.lineAt({112, 17}), qMakePair(0, 3));
    QCOMPARE(layout.positionAt({60, 17}), -1);
    QCOMPARE(layout.positionAt({59, 17}, true), 5);
  }

  void rightToLeftWord() {
    const Layout layout({Line{{"שלום", {0, 0, 40, 10}}}});
    QCOMPARE(layout.positionAt({1, 2}), 4);
    QCOMPARE(layout.positionAt({39, 2}), 0);
    QCOMPARE(layout.rectangles(0, 1).value(0), QRectF(30, 0, 10, 10));
  }
};

QTEST_GUILESS_MAIN(OcrLayoutTests)
#include "OcrLayoutTests.moc"
