#pragma once
#include "media/clip_player.h"
#include <QFrame>
#include <QTimer>
#include <QCache>
#include <optional>

class QDoubleSpinBox;
class QLabel;
namespace clipsapp {
class ElideLabel;
class Button;
class RangeBar;
class ReviewPane final : public QFrame {
    Q_OBJECT
public:
    explicit ReviewPane(bool images);
    ~ReviewPane() override;
    void select(QString path, QString fingerprint, QString name, QString detail, QImage still = {});
    void suspend();
    void pause();
    QString path() const { return m_path; }
    bool ready() const { return m_info.durationMs > 0 && !m_path.isEmpty(); }
    const ClipInfo& info() const { return m_info; }
    const ClipEdit& edit() const { return m_edit; }
    bool trimmed() const { return ready() && (m_edit.startMs > 0 || m_edit.endMs < m_info.durationMs); }
    qint64 position() const { return m_at; }
    void follow(qint64 at);
    void setSharing(bool busy);
    std::function<TrackMix(const QString&)> mix;
    std::function<QList<qint64>(const QString&)> marks;
    std::function<int()> volume;
    static ClipSpan around(qint64 duration, qint64 at, qint64 length);
signals:
    void expandRequested();
    void closeRequested();
    void classifyRequested();
    void compressRequested();
    void trashRequested();
    void favoriteRequested();
    void protectionRequested();
    void bookmarksRequested();
    void menuRequested();

    void viewRequested(QString path);
    void editRequested(QString path);
    void shareRequested(QString path);
private:
    struct Place { qint64 at, start, end; };
    void resizeEvent(QResizeEvent*) override;
    QWidget* m_fields;
    void remember();
    void syncPlayer();
    void setRange(qint64 from, qint64 to);
    void refreshRange();
    bool m_images, m_sharing=false;
    QString m_path, m_key;
    QCache<QString,Place> m_places{128};
    ClipInfo m_info;
    ClipEdit m_edit;
    qint64 m_at=0;
    ClipPlayer m_player;
    QTimer m_wait;
    class ReviewFrame* m_frame;
    ElideLabel* m_title;
    ElideLabel* m_detail;
    QWidget* m_controls;
    Button* m_play;
    Button* m_share;
    Button* m_reset;
    Button* m_around;
    QLabel* m_time;
    QLabel* m_length;
    RangeBar* m_bar;
    QDoubleSpinBox *m_from,*m_to;
};
}
