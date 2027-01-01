#include "image_tools.h"
#include <QPainter>
#include <cmath>

namespace clipsapp {
QRect selectionPixels(const QRectF& rect, QSize logical, QSize native) {
    if (logical.isEmpty() || native.isEmpty()) return {};
    const auto r = rect.normalized().intersected(QRectF(QPointF(),logical));
    if (r.isEmpty()) return {};
    const auto x = [&](qreal v){ return qRound(v * native.width()/logical.width()); };
    const auto y = [&](qreal v){ return qRound(v * native.height()/logical.height()); };
    return {x(r.left()),y(r.top()),x(r.right())-x(r.left()),y(r.bottom())-y(r.top())};
}

void paintMarks(QPainter& painter, const QList<Mark>& marks) {
    painter.save(); painter.setRenderHint(QPainter::Antialiasing);
    for (const auto& mark : marks) {
        if (mark.points.isEmpty()) continue;
        QPen pen(mark.color, mark.width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin); painter.setPen(pen); painter.setBrush(Qt::NoBrush);
        const auto first = mark.points.first(), last = mark.points.last();
        switch (mark.kind) {
        case Mark::Pen:
            if (mark.points.size() == 1) { painter.drawPoint(first); break; }
            painter.drawPolyline(mark.points.data(), int(mark.points.size())); break;
        case Mark::Rectangle: painter.drawRect(QRectF(first, last).normalized()); break;
        case Mark::Ellipse: painter.drawEllipse(QRectF(first, last).normalized()); break;
        case Mark::Arrow: {
            // A head that grows with the line, filled, so that it reads at any thickness.
            const double angle = std::atan2(last.y() - first.y(), last.x() - first.x()), head = mark.width * 3.5 + 10;
            const QPointF left = last - QPointF(std::cos(angle - 0.45), std::sin(angle - 0.45)) * head, right = last - QPointF(std::cos(angle + 0.45), std::sin(angle + 0.45)) * head;
            painter.drawLine(first, (left + right) / 2);
            painter.setBrush(mark.color); QPolygonF tip{last, left, right}; painter.drawPolygon(tip); break;
        }
        }
    }
    painter.restore();
}
}
