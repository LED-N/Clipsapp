#pragma once
#include <QImage>
#include <QFutureWatcher>
#include <QQuickPaintedItem>
#include <QTimer>

namespace clipsapp::quick {
// The compositor renders window thumbnails into the host HWND. Only small
// screen previews are read into memory, one outstanding image per visible tile.
class CaptureThumbnail : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QString target READ target WRITE setTarget NOTIFY targetChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)
public:
    explicit CaptureThumbnail(QQuickItem* parent=nullptr);
    ~CaptureThumbnail() override;
    QString target() const { return m_target; }
    void setTarget(const QString& target);
    bool ready() const { return m_ready; }
    void paint(QPainter* painter) override;
signals:
    void targetChanged();
    void readyChanged();
private:
    void refresh();
    void place();
    void reset();
    void showPreview(bool ready);
    QString m_target;
    QTimer m_tick;
    QFutureWatcher<QImage> m_read;
    QMetaObject::Connection m_layout;
    QImage m_image;
    quint64 m_serial=0, m_pending=0;
    void* m_thumbnail=nullptr;
    void* m_source=nullptr;
    QSize m_size;
    QRect m_last,m_clip;
    bool m_ready=false;
};
}
