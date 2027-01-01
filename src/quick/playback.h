#pragma once
#include "shelf.h"
#include "core/config.h"
#include "media/clip_player.h"
#include "media/clip_analysis.h"
#include "media/track_denoise.h"
#include "media/clip_exporter.h"
#include <QElapsedTimer>
#include <QCache>
#include <QQuickItem>
#include <QQuickPaintedItem>
#include <QQuickWindow>
#include <QPointer>
#include <QThreadPool>
#include <optional>
#include <variant>

namespace clipsapp::quick {
class Playback final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString path READ path NOTIFY sourceChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY statusChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY statusChanged)
    Q_PROPERTY(bool preview READ preview NOTIFY statusChanged)
    Q_PROPERTY(bool hasFrame READ hasFrame NOTIFY statusChanged)
    Q_PROPERTY(QString error READ error NOTIFY statusChanged)
    Q_PROPERTY(qint64 duration READ duration NOTIFY rangeChanged)
    Q_PROPERTY(qint64 position READ position NOTIFY positionChanged)
    Q_PROPERTY(qint64 begin READ begin NOTIFY rangeChanged)
    Q_PROPERTY(qint64 end READ end NOTIFY rangeChanged)
    Q_PROPERTY(qint64 length READ length NOTIFY rangeChanged)
    Q_PROPERTY(bool omit READ omit NOTIFY rangeChanged)
    Q_PROPERTY(double speed READ speed WRITE setSpeed NOTIFY speedChanged)
    Q_PROPERTY(int volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(QVariantMap info READ info NOTIFY statusChanged)
    Q_PROPERTY(QVariantList marks READ marks NOTIFY marksChanged)
    Q_PROPERTY(QVariantMap editing READ editing NOTIFY editChanged)
public:
    Playback(Index& catalog, AppConfig& config,QQuickWindow* window,bool audio=true);
    ~Playback() override;
    QString path() const { return m_path; }
    bool ready() const { return m_ready; }
    bool playing() const { return m_playing; }
    bool idleForCleanup() const;
    bool preview() const { return m_result; }
    bool hasFrame() const { return !m_frame.isNull(); }
    QString error() const { return m_error; }
    qint64 duration() const { return m_duration; }
    qint64 position() const { return m_position; }
    qint64 begin() const { return m_from; }
    qint64 end() const { return m_to; }
    qint64 length() const;
    bool omit() const { return m_omit; }
    int volume() const { return m_volume; }
    void setVolume(int value);
    double speed() const { return m_speed; }
    void setSpeed(double value);
    QVariantMap info() const;
    QVariantList marks() const { return m_index.bookmarks(m_path); }
    QVariantMap editing() const;
    QImage frame() const { return m_scrub.isNull()?m_frame:m_scrub; }
    bool showingSample() const { return !m_scrub.isNull(); }
    bool seeking() const { return m_deferred || (m_player && m_player->snapshot().loading); }
    ClipEdit edit() const;
    const ClipInfo& source() const { return m_info; }
    Q_INVOKABLE void select(MediaItem* media);
    void stop(bool wait = false);
    Q_INVOKABLE void flush();
    Q_INVOKABLE void page(int page);
    Q_INVOKABLE void present() { if (m_playing) sync(); }
    Q_INVOKABLE bool prepareResume();
    Q_INVOKABLE void toggle(bool result = false);
    Q_INVOKABLE void pause(bool keepPreview = false);
    Q_INVOKABLE void seek(qint64 ms);
    Q_INVOKABLE void finishSeek();
    Q_INVOKABLE void step(int n);
    Q_INVOKABLE void collapse(bool hide) { m_collapsed=hide; if (hide && m_page==0) select(nullptr); }
    Q_INVOKABLE void endShareRange();
    Q_INVOKABLE void shareRange(qint64 from,qint64 to);
    Q_INVOKABLE void range(qint64 from, qint64 to);
    Q_INVOKABLE void around(qint64 at, qint64 span = 12000);
    Q_INVOKABLE void mark(qint64 at, const QString& label = {});
    Q_INVOKABLE void label(qint64 at, const QString& name);
    Q_INVOKABLE void removeMark(qint64 at);
    Q_INVOKABLE void setOmit(bool omit);
    Q_INVOKABLE void commitCut();
    Q_INVOKABLE void removeCut(int index);
    Q_INVOKABLE void viewRange(qint64 start,qint64 span);
    Q_INVOKABLE void setTrack(int track, const QString& key, const QVariant& value);
    Q_INVOKABLE void setCrop(double x,double y,double width,double height);
    Q_INVOKABLE void separate(bool separate);
    Q_INVOKABLE void reset();
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void settle();
    Q_INVOKABLE void fit(int width,int height);
signals:
    void sourceChanged();
    void resourcesReleased();
    void statusChanged();
    void rangeChanged();
    void positionChanged();
    void volumeChanged();
    void speedChanged();
    void editChanged();
    void frameChanged();
    void marksChanged();
    void samplesChanged();
    void failed(const QString& detail);
    void metadataChanged(const QString& path);
private:
    Index& m_index;
    AppConfig& m_config;
    QQuickWindow* m_window;
    const bool m_audio;
    ClipPlayer* m_player = nullptr;
    QList<ClipPlayer*> m_retired;
    QTimer m_cleanup, m_release, m_draftTimer, m_group, m_seekTimer;
    bool m_deferred=false;
    QPointer<MediaItem> m_media;
    QString m_path, m_key, m_identity, m_game, m_error;
    ClipInfo m_info;
    ClipEdit m_edit, m_default;
    QSize m_box{640,360};
    QImage m_frame,m_scrub;
    // Small visual history for reverse drags. Never stores original video buffers.
    QList<std::pair<qint64,QImage>> m_recent;
    QImage scrubPreview(qint64 at) const;
    QElapsedTimer m_jump;
    double m_speed=1.;
    int m_volume = 100, m_page = 0;
    bool m_ready=false, m_playing=false, m_result=false, m_playOnLoad=false, m_wanted=false;
    qint64 m_duration=0, m_position=0, m_from=0, m_to=0;
    bool m_collapsed=false, m_omit=false, m_dirty=false, m_changed=false, m_customRange=false;
    struct Snapshot { ClipEdit edit; qint64 from=0,to=0; bool omit=false; };
    struct ShareRange { qint64 from,to,position; };
    std::optional<ShareRange> m_shareRange;
    struct Bookmark { qint64 at; std::optional<QString> label; };
    using Operation=std::variant<Snapshot,Bookmark>;
    QList<Operation> m_undo,m_redo;
    void remember(Operation state);
    void restore(QList<Operation>& from,QList<Operation>& to);
    bool exchangeMark(Bookmark& state);
    void changeMark(Bookmark desired);
    void notifyMarks();
    Snapshot current() const { return {m_edit,m_from,m_to,m_omit}; }
    void apply(const Snapshot& snapshot);
    void note();
    void modified();
    void load();
    void retire();
    void releaseRetired(bool wait);
    void sync();
    void configurePlayer();
    void syncNoise();
    void analyze();
    void stopAnalysis(bool wait=false);
    friend class ReelLayer;
    TrackDenoiser m_noise;
    ClipAnalysis m_strip,m_detail;
    // A few hundred KiB at most. Only peaks, never frames or PCM.
    QCache<QString,ClipAnalysis> m_peaks{512};
    qint64 m_detailAt=0,m_detailLength=0;
    QThreadPool m_analysis;
    std::shared_ptr<std::atomic_bool> m_stopStrip,m_stopDetail;
};

// Paint only when the samples, zoom or level change. The moving playhead
// and the trim handles are separate scene graph nodes.
class ReelLayer : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(clipsapp::quick::Playback* player READ player WRITE setPlayer NOTIFY playerChanged)
    Q_PROPERTY(int stream MEMBER m_stream NOTIFY geometryEdited)
    Q_PROPERTY(qreal start MEMBER m_start NOTIFY geometryEdited)
    Q_PROPERTY(qreal span MEMBER m_span NOTIFY geometryEdited)
    Q_PROPERTY(QColor tint MEMBER m_tint NOTIFY geometryEdited)
    Q_PROPERTY(qreal level MEMBER m_level NOTIFY geometryEdited)
public:
    explicit ReelLayer(QQuickItem* parent=nullptr);
    Playback* player() const { return m_player; }
    void setPlayer(Playback* player);
    void paint(QPainter*) override;
signals:
    void playerChanged();
    void geometryEdited();
private:
    QPointer<Playback> m_player;
    int m_stream=-1;
    qreal m_start=0,m_span=0,m_level=1;
    QColor m_tint;
};

// A video frame is a scene graph texture. Geometry changes and cursor ticks
// leave it alone until the decoder has actually returned a new picture.
class FrameItem : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(qreal radius MEMBER m_corner NOTIFY radiusChanged)
    Q_PROPERTY(clipsapp::quick::Playback* player READ player WRITE setPlayer NOTIFY playerChanged)
public:
    explicit FrameItem(QQuickItem* parent=nullptr);
    Playback* player() const { return m_player; }
    void setPlayer(Playback* player);
signals:
    void playerChanged();
    void radiusChanged();
protected:
    QSGNode* updatePaintNode(QSGNode* node, UpdatePaintNodeData*) override;
private:
    QPointer<Playback> m_player;
    qint64 m_uploaded=0;
    qreal m_corner=0,m_uploadedRadius=0;
};
}
