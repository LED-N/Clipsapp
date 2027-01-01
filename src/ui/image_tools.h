#pragma once
#include <QColor>
#include <QList>
#include <QRectF>
class QPainter;
namespace clipsapp {
QRect selectionPixels(const QRectF& rect, QSize logical, QSize native);
// A stroke or a shape drawn on a picture, in the pixels of that picture: it lands the same on the
// full picture as on the view it was drawn in.
struct Mark {
    enum Kind { Pen, Arrow, Rectangle, Ellipse };
    Kind kind = Pen; QColor color = Qt::red; double width = 6;
    // The points of a stroke; for a shape, where the drag began and where it ended.
    QList<QPointF> points;
};
void paintMarks(QPainter& painter, const QList<Mark>& marks);
}
