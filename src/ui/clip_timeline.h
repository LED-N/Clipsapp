#pragma once
#include <QWidget>
#include "media/clip_edit.h"
#include "media/clip_analysis.h"
#include <algorithm>
class QAbstractButton;
class QSlider;
class QVBoxLayout;
namespace clipsapp {
// Drawn to measure. Waveforms and the frame strip are rendered once into an image;
// during playback only the playhead is painted over it.
class ClipTimeline final : public QWidget {
    Q_OBJECT
public:
    explicit ClipTimeline(QWidget* parent = nullptr);
    void setClip(const ClipInfo& info, const ClipEdit& edit);
    void setEdit(const ClipEdit& edit);
    void setAnalysis(ClipAnalysis analysis);
    void setDetail(qint64 start,qint64 span,QVector<QImage> images);
    void setPosition(qint64 position);
    void setZoom(double factor, qint64 anchorMs = -1, double anchorRatio = 0.5);
    void setViewStart(qint64 startMs);
    // Narrow windows: smaller header, ruler, frame strip and tracks.
    void setCompact(bool compact);
    // The timeline has the whole width of the window. A track is one line: its name, its volume, its mute and the
    // cross that removes it. Its volume is also set on the track itself: held there, the pointer raises it going up and
    // lowers it going down.
    void setWide(bool wide);
    // The width of the names of the tracks, before the pictures.
    int headerWidth() const { return metrics().header; }
    // Ruler, frame strip and up to three tracks; further tracks scroll.
    int preferredHeight() const;
    // The least it can show: the ruler, the pictures and one track.
    int leastHeight() const { const auto m = metrics(); return m.ruler + m.video + (m_edit.tracks.isEmpty() ? 0 : m.track); }
    // What it takes to show this many tracks.
    int heightForTracks(int tracks) const { const auto m = metrics(); return m.ruler + m.video + tracks * m.track; }
    double zoomFactor() const { return m_zoom; }
    qint64 viewStart() const { return m_viewStart; }
    qint64 visibleDuration() const;
    bool hasAnalysis() const { return !m_analysis.thumbnails.isEmpty(); }
    const QList<QSlider*>& volumes() const { return m_volumes; }
    const QList<QAbstractButton*>& mutes() const { return m_mutes; }
    // Bookmarks: moments of the clip worth finding again, flagged on the ruler; a click goes to one.
    void setMarks(const QList<qint64>& marks);
    // Where a removed passage ends settles on the pictures a copy can start on, which are then ticked
    // under the ruler: the copy resumes exactly there, with nothing more than was chosen.
    void setKeySnap(bool on);
signals:
    void cutsChanged(const QList<clipsapp::ClipCut>& cuts);
    void seekRequested(qint64 position);
    void trimChanged(qint64 start, qint64 end);
    void audioChanged();
    void removeTrackRequested(int stream);
    void viewChanged();
protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
private:
    struct Metrics { int header, ruler, video, track; };
    Metrics metrics() const { return m_wide ? (m_compact ? Metrics{236, 22, 44, 36} : Metrics{268, 24, 56, 40}) : m_compact ? Metrics{168, 22, 40, 44} : Metrics{208, 24, 52, 52}; }
    int laneLeft() const { return metrics().header + 12; }
    int laneSpan() const { return std::max(1, width() - 13 - laneLeft()); }
    int scrollLimit() const;
    double xAt(qint64 time) const;
    qint64 timeAt(double x) const;
    void drag(double x);
    void paintContent(QPainter& painter);
    void rebuildRows();
    void placeRows();
    QImage m_background;
    bool m_backgroundDirty = true, m_compact = false;
    QVector<QImage> m_detail;
    qint64 m_detailAt=0,m_detailSpan=0;
    ClipInfo m_info; ClipEdit m_edit; ClipAnalysis m_analysis; qint64 m_position = 0;
    double m_zoom = 1, m_grab = 0; qint64 m_viewStart = 0; int m_scroll = 0;
    QWidget* m_headers; QList<QWidget*> m_rows; QList<QSlider*> m_volumes; QList<QAbstractButton*> m_mutes;
    bool m_wide = false;
    // Held on a track, the pointer has not said yet whether it moves along the clip or sets the volume of the track.
    enum class Drag { None, Playhead, Start, End, CutFrom, CutTo, Track, Level }; Drag m_drag = Drag::None;
    int m_levelTrack = -1, m_levelFrom = 0; QPointF m_pressed;
    int trackAt(double y) const;
    // The removed passage whose end is held, and what the pointer is over there: an end, or the cross that restores it.
    int m_cut = -1; QList<qint64> m_marks; bool m_keySnap = false;
    struct CutHit { int cut = -1; enum Part { None, From, To, Restore } part = None; };
    CutHit cutAt(double x, double y) const;
    QRectF restoreBox(const ClipCut& cut) const;
};
// The whole clip on one line above the timeline: what is kept, the passages removed, the bookmarks, where
// the reading is, and a frame around the part the timeline shows, dragged to move along the clip.
class TimelineOverview final : public QWidget {
    Q_OBJECT
public:
    explicit TimelineOverview(QWidget* parent = nullptr);
    void setClip(qint64 durationMs, const ClipEdit& edit, const QList<qint64>& marks);
    void setView(qint64 startMs, qint64 visibleMs);
    void setPosition(qint64 positionMs);
signals:
    void viewStartRequested(qint64 startMs);
    void seekRequested(qint64 positionMs);
    void fitRequested();
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
private:
    double xAt(qint64 time) const { return m_duration > 0 ? time / double(m_duration) * width() : 0; }
    qint64 timeAt(double x) const { return m_duration > 0 ? std::clamp<qint64>(qRound64(x / std::max(1, width()) * m_duration), 0, m_duration) : 0; }
    bool zoomed() const { return m_duration > 0 && m_visible < m_duration; }
    qint64 m_duration = 0, m_start = 0, m_visible = 0, m_position = 0; ClipEdit m_edit; QList<qint64> m_marks; bool m_panning = false; double m_grab = 0;
};
}
