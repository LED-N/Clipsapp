#pragma once
#include <QQuickImageProvider>
#include <QImage>
#include <QQuickPaintedItem>
#include <functional>
namespace clipsapp::quick {
struct Index;
// CPU equivalent of round.frag for the software scene graph and video textures.
QImage rounded(const QImage& source, qreal aspect, qreal relativeRadius, qreal zoom = 1);
// Created only for the duration of a theme change on the software backend.
class SoftwareReveal : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QImage image MEMBER m_image NOTIFY revealChanged)
    Q_PROPERTY(QPointF centre MEMBER m_centre NOTIFY revealChanged)
    Q_PROPERTY(qreal radius MEMBER m_radius NOTIFY revealChanged)
    Q_PROPERTY(QColor tint MEMBER m_tint NOTIFY revealChanged)
public:
    explicit SoftwareReveal(QQuickItem* parent=nullptr);
    void paint(QPainter*) override;
signals:
    void revealChanged();
private:
    QImage m_image;
    QPointF m_centre;
    qreal m_radius=0;
    QColor m_tint;
};
class Art final : public QQuickImageProvider {
public:
    Art() : QQuickImageProvider(Image) {}
    explicit Art(Index& index);
    QImage requestImage(const QString& id, QSize* size, const QSize& requested) override;
    QHash<QString,QImage> badges;
    std::function<QImage(const QString&)> frame;
private:
    Index* m_index=nullptr;
};
}
