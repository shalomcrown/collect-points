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
