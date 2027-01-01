#pragma once
#include <QWidget>
#include <QImage>
#include <functional>
namespace clipsapp {
namespace motion {
inline int mode = 0;
int duration(int ms);
void highlight(QPainter& painter, QRectF bounds, qreal radius=18);
void reveal(QWidget* host, bool radial = false);
void glide(QWidget* from, QWidget* to);
}
class PadDiagram final : public QWidget {
public:
    PadDiagram();
    void setState(QString model, int mask);
    std::function<void(int)> toggle;
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
private:
    struct Key { int bit; QRect hit; QPoint origin; QImage pixels; };
    QRectF target() const;
    QString m_model;
    QList<Key> keys;
    QImage base;
    int m_active = 0;
    QColor accent;
};
class Routing final : public QWidget {
public:
    Routing(QList<int> destinations, QStringList names);
    std::function<void(int,int)> route;
    static constexpr int pitch = 128;
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void resizeEvent(QResizeEvent*) override;
private:
    QPoint output(int source) const;
    int hit(QPoint point) const;
    QList<int> dest;
    QList<QWidget*> controls;
    QStringList tracks;
    int dragging = -1;
    QPoint end;
};
}
