#pragma once
#include <QDialog>
#include <QImage>

namespace clipsapp {
// The frozen image is captured before creating the window. Never copy pixels
// from the shaded overlay or a later frame of the game.
class RegionCapture final : public QDialog {
    Q_OBJECT
public:
    RegionCapture(QImage frozen, QScreen* screen);
    static QRect nativeRect(const QRectF& rect, QSize logical, QSize native);
signals:
    void selected(const QImage& image);
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    bool event(QEvent*) override;
private:
    QImage m_frame;
    QPointF m_anchor, m_end;
    bool m_drag = false;
};
}
