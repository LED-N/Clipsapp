#pragma once
#include "media/clip_player.h"
#include "media/clip_exporter.h"
#include "media/clip_analysis.h"
#include "media/track_denoise.h"
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QThreadPool>
#include <QTimer>
#include <QWidget>
class QAbstractButton;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QHBoxLayout;
class QSpinBox;
class QScrollBar;
class QVBoxLayout;
namespace clipsapp {
class Banner;
class Bar;
class Button;
class ClipTimeline;
class TimelineOverview;
class ElideLabel;
class IconBox;
class ModalDialog;
class Segmented;
class Tag;
class Tile;
class VideoCanvas;
class ClipEditor final : public QWidget {
    Q_OBJECT
public:
    explicit ClipEditor(QWidget* parent = nullptr);
    ~ClipEditor() override;
    void openClip(const QString& path);
    bool hasDraft(const QString& path) const { return m_keptDrafts.contains(path); }
    void startFromLibrary(qint64 position, qint64 from, qint64 to);
    void suspend();
    void release();
    QString clipPath() const { return m_path; }
    ClipEdit currentEdit() const { return m_edit; }
    ClipInfo clipInfo() const { return m_info; }
    bool ready() const { return m_initialized; }
    // The height this page asks of the window for its usual layout.
    int roomyHeight() const;
    void setGame(const QString& game);
    void forgetClip(const QString& path);
    // Keeps the session's work on a clip when its file is renamed.
    void moveClip(const QString& from, const QString& to);
    QList<QFuture<ClipAnalysis>> pendingAnalyses() const;
    bool exportTo(const QString& path, QString& error);
    void noteHighQualityExport(const QString& original, const ClipEdit& edit);
    void setSharingBusy(bool busy);
    bool exporting() const { return m_exporter.running(); }
    // Changed by the user, beyond the usual levels it opened with.
    bool touched() const;
    // Whether the export lightens the video, as chosen the last time: kept from one clip and one launch to the next.
    void setLighten(bool on);
    // The usual level of each track: where a clip starts, and what "Garder ces volumes" replaces.
    void setDefaultMix(const TrackMix& mix);
    // The edit of the last export, for the mix to learn from.
    ClipEdit exportedEdit() const { return m_exportEdit; }
    // For the full-screen viewer: it shows the current result from where the editor is, then hands the position back.
    qint64 position() const { return m_player.snapshot().positionMs; }
    void pausePlayback() { if (m_player.snapshot().playing) m_player.setPlaying(false); }
    void showPosition(qint64 milliseconds) { if (m_initialized) m_player.seek(milliseconds); }
    // The edits not yet exported are kept in this file from one launch to the next; given before a clip is opened.
    void setDraftsFile(const QString& path);
    // The bookmarks of the clip being opened, in ms: flagged on its timeline.
    void setMarks(const QList<qint64>& marks);
    void setMarkLabels(const QHash<qint64,QString>& names);
    QHash<qint64,QString> markLabels() const { return m_names; }
    // The picture of the current edit as an animated GIF, or its sound alone, written beside the clips without being one.
    bool exportOtherTo(ClipExportOptions::Kind kind, const QString& path, QString& error);
    void undo();
    void redo();
signals:
    // A bookmark was set or removed in the editor.
    void marksChanged(const QString& path, const QList<qint64>& marks);
    // Show this file in its folder.
    void revealRequested(const QString& path);
    void fullScreenRequested();
    void backRequested();
    void exported(const QString& path, const QString& original);
    void deleteRequested(const QString& path, bool confirmed);
    void directDiscord();
    void discordRequested(const ClipInfo& info, const ClipEdit& edit);
    void renameRequested(const QString& path, const QString& name);
    void openRequested(const QString& path);
    void failed(const QString& title, const QString& detail);
    // The export lightens the video from now on, or no longer does.
    void lightenChosen(bool on);
    // The levels of this clip are to become the usual ones.
    void mixChosen(const TrackMix& mix);
    // The image at this moment of the clip, framed as the crop says, to keep among the screenshots.
    void screenshotRequested(const QString& path, qint64 positionMs, const QRect& crop);
protected:
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
private:
    QWidget* buildHeader();
    QWidget* buildInspector();
    void updatePlayer();
    void applyEdits();
    void updateCrop(QRect crop);
    void chooseRatio(int index);
    void exportClip();
    void beginAnalysis();
    void stopAnalysis();
    void updateActions();
    void updateSummary();
    void removeTrack(int stream);
    void restoreTracks();
    void stepFrames(int frames);
    void finishRename(bool commit);
    void showExportDialog(const QString& name);
    void showExportResult(const QString& path);
    void closeExportDialog();
    bool hasExportChanges() const;
    // A passage removed from where the clip is; the interface set from an edit; the steps that can be undone.
    void removePassage();
    void showEdit(const ClipEdit& edit);
    void noteChange();
    void settleChange();
    void updateHistory();
    void toggleMark();
    void exportOther(ClipExportOptions::Kind kind);
    void showOtherResult(const QString& path);
    void saveDrafts();
    void stopReading();
    QTimer m_zoomSettle;
    QThreadPool m_detailPool;
    std::shared_ptr<std::atomic_bool> m_detailStop;
    QHash<qint64,QString> m_names;
    QVBoxLayout* m_signets;
    QLineEdit* m_labelInput;
    QLabel* m_keptTime;
    QLabel* m_draftStatus;
    Button* m_invert;
    QHash<QString,qint64> m_resume;
    QHash<QString,QString> m_identity;
    void refillMarks();
    void addNamedMark();
    QTimer m_surfaceRelease;
    // What exports the clip stands at the foot of the side when it has the height for it, in the bar of the title otherwise.
    void placeExportTools();
    QHBoxLayout* m_titleTools = nullptr; QHBoxLayout* m_footRow = nullptr; QVBoxLayout* m_footTools = nullptr; bool m_toolsBelow = false;
    // « Compressé » is chosen among the weights: the export of the clip opens the compression instead.
    bool compressChosen() const;
    // The noise of each track, reduced at the level chosen for it, heard at once and undone as easily.
    void chooseDenoise(int stream, TrackDenoise mode);
    void keepDenoised();
    void showDenoise();
    struct DenoiseRow { int stream = -1; QWidget* host = nullptr; Segmented* level = nullptr; QLabel* state = nullptr; Button* stop = nullptr; };
    TrackDenoiser m_denoiser; QWidget* m_denoise = nullptr; QVBoxLayout* m_denoiseRows = nullptr; QList<DenoiseRow> m_denoiseList; QHash<int, QString> m_denoiseErrors;
    Button* m_cutHere; Button* m_undo; Button* m_redo; Button* m_reset; QLabel* m_cutsSummary; Button* m_restoreCuts; Button* m_markHere;
    // What was done, a step for each pause in the changes, and what was undone; the edit as last settled.
    QList<ClipEdit> m_undone, m_redone; ClipEdit m_settled; QTimer m_settle;
    // Whether a removed passage settles on the pictures a copy can start on.
    bool m_snapsKeys = false;
    QString m_draftsFile; QSet<QString> m_keptDrafts; QTimer m_draftsSave;
    QList<qint64> m_marks;
    ClipExportOptions::Kind m_exportKind = ClipExportOptions::Kind::Video;
    ClipPlayer m_player;
    ClipExporter m_exporter;
    ClipInfo m_info;
    ClipEdit m_edit;
    // The file as it is, the same with each track at its usual level, the last export, the one running.
    ClipEdit m_originalEdit, m_usualEdit, m_baseline, m_exportEdit;
    TrackMix m_mix;
    TrackMix chosenMix() const;
    QSize previewBox() const;
    QTimer m_previewSize; QElapsedTimer m_refresh; bool m_seenPlaying = false, m_seenLoaded = false;
    QHash<QString, ClipEdit> m_drafts;
    QHash<QString, ClipEdit> m_exports;
    QString m_path, m_game;
    QString m_exportSource, m_exportedPath;
    QElapsedTimer m_exportClock;
    bool m_updating = false, m_initialized = false, m_compact = false;
    bool m_sharingBusy = false;
    int m_ratio = 0;
    QFutureWatcher<ClipAnalysis>* m_analysis = nullptr;
    QThreadPool m_analysisPool;
    QList<QFuture<ClipAnalysis>> m_analysisTasks;
    std::shared_ptr<std::atomic_bool> m_analysisStop;
    QHash<QString, ClipAnalysis> m_analysisCache;
    QString m_analysisKey;
    QWidget* m_header; Button* m_back; ElideLabel* m_title; QLineEdit* m_titleEdit; Button* m_rename; Tag* m_gameTag; Tag* m_stateTag;
    Button* m_discord; Button* m_export; Button* m_share = nullptr;
    QPointer<ModalDialog> m_exportDialog; IconBox* m_exportMark = nullptr; QWidget* m_exportProgress = nullptr; QLabel* m_exportPercent = nullptr; QLabel* m_exportEta = nullptr; Bar* m_exportBar = nullptr;
    Banner* m_banner; Banner* m_problem; Button* m_reload; qint64 m_reloadAt = 0;
    ClipSpan m_quickRange;
    VideoCanvas* m_canvas; Segmented* m_mode; Button* m_fullScreen; Button* m_screenshot;
    QVBoxLayout* m_center; QWidget* m_transport; Button* m_play; QLabel* m_time; QLabel* m_total; QLabel* m_selection; QLabel* m_selectionCaption; Button* m_startHere; Button* m_endHere;
    ClipTimeline* m_timeline; QWidget* m_zoomControls; QSlider* m_zoom; QLabel* m_zoomLabel; QScrollBar* m_pan; QLabel* m_zoomHint;
    QList<QSlider*> m_volumes; QList<QAbstractButton*> m_mutes;
    QWidget* m_inspector; QWidget* m_controls; QDoubleSpinBox* m_start; QDoubleSpinBox* m_end; QLabel* m_kept;
    // How the video is exported, and the choice offered when a copy without loss would start before the chosen frame.
    QLabel* m_cutSummary; const bool m_exactStart = true;
    // Whether the video is exported as it is or lightened, and what that means for this clip.
    Segmented* m_weightMode; QLabel* m_weightSummary; bool m_lighten = false;
    QList<QVBoxLayout*> m_sections; QWidget* m_facts;
    // The timeline takes the whole width of the window, its tools in a bar of its own; the picture stands above it, a
    // side beside the picture. The side shows one page at a time, chosen by its tabs; what it says of the export, and what
    // compresses or removes the clip, stay at its foot. What exports the clip is in the bar of the title.
    Segmented* m_tabs = nullptr; QList<QWidget*> m_pages; QHBoxLayout* m_stage = nullptr; QWidget* m_footer = nullptr; QLabel* m_exportNote = nullptr;
    // The whole clip on a line under the tools, while the timeline shows a part of it only.
    QWidget* m_overviewBar = nullptr; QLabel* m_overviewLabel = nullptr; TimelineOverview* m_overview = nullptr;
    void showPage(int page);
    // The height of the timeline, which the grip above it moves; the tools kept in the middle of their bar;
    // what the export makes, chosen beside its button.
    void fitTimeline();
    void placeTools();
    int m_timelineWanted = 0; QWidget* m_transportLead = nullptr; QWidget* m_toolsHost = nullptr; QWidget* m_toolsGap = nullptr; QWidget* m_stepsHost = nullptr;
    Segmented* m_formatMode = nullptr; QLabel* m_formatSummary = nullptr;
    QList<Tile*> m_ratios; QHBoxLayout* m_ratioRow; QWidget* m_precise; Button* m_preciseToggle; QSpinBox* m_x; QSpinBox* m_y; QSpinBox* m_width; QSpinBox* m_height;
    Segmented* m_audioMode; QLabel* m_audioSummary; Button* m_restoreTracks; Button* m_keepMix; QList<QLabel*> m_details; ElideLabel* m_fileName; Button* m_delete;
};
}
