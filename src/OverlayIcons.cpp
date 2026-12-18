#include "OverlayIcons.h"

#include <QLineF>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QPointF>
#include <QRectF>

namespace {

const QColor kIconColor(32, 32, 32);
const QColor kMapPointColor(220, 20, 20);
constexpr double kStrokeRatio = 0.09;

//================================================================================
QPixmap newPixmap(int size) {
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    return pixmap;
}

}  // namespace

//================================================================================
QIcon makeMenuIcon(int size) {
    QPixmap pixmap = newPixmap(size);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(Qt::NoPen);
    painter.setBrush(kIconColor);

    const double barWidth = size * 0.56;
    const double barHeight = size * kStrokeRatio * 1.4;
    const double left = (size - barWidth) / 2.0;
    for (int i = 0; i < 3; ++i) {
        const double top = size * (0.28 + 0.22 * i);
        painter.drawRoundedRect(QRectF(left, top, barWidth, barHeight), barHeight / 2, barHeight / 2);
    }
    return QIcon(pixmap);
}

//================================================================================
QIcon makeGpsIcon(int size) {
    QPixmap pixmap = newPixmap(size);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QPointF center(size / 2.0, size / 2.0);
    const double stroke = size * kStrokeRatio;
    const double radius = size * 0.30;

    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(kIconColor, stroke));
    painter.drawEllipse(center, radius, radius);

    painter.setPen(Qt::NoPen);
    painter.setBrush(kIconColor);
    painter.drawEllipse(center, stroke * 1.2, stroke * 1.2);

    painter.setPen(QPen(kIconColor, stroke));
    const double tick = size * 0.44;
    const double gap = size * 0.12;
    painter.drawLine(QPointF(center.x(), center.y() - tick), QPointF(center.x(), center.y() - gap));
    painter.drawLine(QPointF(center.x(), center.y() + gap), QPointF(center.x(), center.y() + tick));
    painter.drawLine(QPointF(center.x() - tick, center.y()), QPointF(center.x() - gap, center.y()));
    painter.drawLine(QPointF(center.x() + gap, center.y()), QPointF(center.x() + tick, center.y()));
    return QIcon(pixmap);
}

//================================================================================
QIcon makeMapPointIcon(int size) {
    QPixmap pixmap = newPixmap(size);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QPointF center(size / 2.0, size / 2.0);
    const double arm = size * 0.36;
    const double red = size * 0.16;  // stroke width
    const QLineF horizontal(center.x() - arm, center.y(), center.x() + arm, center.y());
    const QLineF vertical(center.x(), center.y() - arm, center.x(), center.y() + arm);

    // White outline first so the red stays readable on any map colour.
    painter.setPen(QPen(Qt::white, red + size * 0.08, Qt::SolidLine, Qt::RoundCap));
    painter.drawLine(horizontal);
    painter.drawLine(vertical);

    painter.setPen(QPen(kMapPointColor, red, Qt::SolidLine, Qt::RoundCap));
    painter.drawLine(horizontal);
    painter.drawLine(vertical);
    return QIcon(pixmap);
}
