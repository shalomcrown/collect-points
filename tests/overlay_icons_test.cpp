#include "OverlayIcons.h"

#include <QImage>
#include <QPixmap>

#include <gtest/gtest.h>

namespace {

constexpr int kTestSize = 64;

//================================================================================
int opaquePixelCount(const QIcon& icon) {
    const QImage image = icon.pixmap(kTestSize, kTestSize).toImage();
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(image.pixel(x, y)) > 0) {
                ++count;
            }
        }
    }
    return count;
}

}  // namespace

//================================================================================
TEST(OverlayIconsTest, MenuIconDrawsVisiblePixels) {
    const QIcon icon = makeMenuIcon(kTestSize);
    EXPECT_FALSE(icon.isNull());
    EXPECT_GT(opaquePixelCount(icon), 0);
}

//================================================================================
TEST(OverlayIconsTest, GpsIconDrawsVisiblePixels) {
    const QIcon icon = makeGpsIcon(kTestSize);
    EXPECT_FALSE(icon.isNull());
    EXPECT_GT(opaquePixelCount(icon), 0);
}

//================================================================================
TEST(OverlayIconsTest, MapPointIconDrawsRedPlus) {
    const QImage image = makeMapPointIcon(kTestSize).pixmap(kTestSize, kTestSize).toImage();
    int red = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QRgb px = image.pixel(x, y);
            if (qAlpha(px) > 200 && qRed(px) > 180 && qGreen(px) < 80 && qBlue(px) < 80) {
                ++red;
            }
        }
    }
    EXPECT_GT(red, 0);

    // A plus is thin at the corners: the centre row is filled, the corner pixel is not.
    EXPECT_GT(qAlpha(image.pixel(kTestSize / 2, kTestSize / 2)), 0);
    EXPECT_EQ(qAlpha(image.pixel(2, 2)), 0);
}

//================================================================================
TEST(OverlayIconsTest, MenuIconHasThreeBarsAcrossCenterColumn) {
    const QImage image = makeMenuIcon(kTestSize).pixmap(kTestSize, kTestSize).toImage();
    const int centerX = kTestSize / 2;
    int runs = 0;
    bool inRun = false;
    for (int y = 0; y < image.height(); ++y) {
        const bool opaque = qAlpha(image.pixel(centerX, y)) > 0;
        if (opaque && !inRun) {
            ++runs;
        }
        inRun = opaque;
    }
    EXPECT_EQ(runs, 3);
}
