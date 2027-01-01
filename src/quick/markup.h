#pragma once
#include "ui/image_tools.h"
#include "core/clip_library.h"
#include <QQuickPaintedItem>
#include <QImage>
#include <QPointer>
#include <QFutureWatcher>
namespace clipsapp::quick {
struct ShotBackup {
    QString path, backup;
    QByteArray original, edited;
};
struct AnnotationResult {
    QString error;
    QImage pixels{};
    ShotBackup saved{};
};
QStringList finishShotEdits(const QList<ShotBackup>& backups,bool undo,QStringList& restored);

class PenLayer : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QSize original READ original WRITE setOriginal NOTIFY changed)
    Q_PROPERTY(QRect crop READ crop NOTIFY changed)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY changed)
    Q_PROPERTY(bool changedImage READ changedImage NOTIFY changed)
    Q_PROPERTY(bool saving READ saving NOTIFY changed)
public:
    explicit PenLayer(QQuickItem* parent=nullptr);
    void paint(QPainter* painter) override;
    QSize original() const { return m_size; }
    void setOriginal(QSize size);
    QRect crop() const { return m_state.crop; }
    bool canUndo() const { return !m_past.isEmpty(); }
    bool canRedo() const { return !m_future.isEmpty(); }
    bool changedImage() const { return !m_state.marks.isEmpty() || m_state.crop!=QRect(QPoint(),m_size); }
    bool saving() const { return m_saving; }
    Q_INVOKABLE void start(QPointF position,int kind,QColor color,double width);
    Q_INVOKABLE void draw(QPointF position);
    Q_INVOKABLE void setCrop(QRectF crop);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void clear();
    QFuture<AnnotationResult> save(const QString& path,const QString& expectedKey,bool clipboard,
                                   bool permanent,const ClipTrashOperation& trash);
    void finishSave(bool saved);
signals:
    void changed();
    void saved();
private:
    struct State { QList<Mark> marks; QRect crop; };
    bool m_saving=false;
    State m_state;
    QList<State> m_past,m_future;
    QSize m_size;
    QPointF point(QPointF at) const;
    void record();
};
}
