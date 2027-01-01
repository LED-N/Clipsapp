#pragma once
#include <QFrame>
class QLabel;
namespace clipsapp {
class Bar;
class Button;
class Toggle;
struct ReplayView {
    enum State { Idle, Starting, Running, Stopping, Error };
    State state = Idle;
    QString profileSummary, liveSummary, warning, warningTitle, error, hotkey;
    double seconds = 0, capacity = 60;
    qint64 bytes = 0;
    // The buffer is kept in files rather than in memory.
    bool onDisk = false;
    bool saving = false, canStart = true, canSave = false, canFixWarning = false;
    QString blockedReason, cadenceHint;
    // "state" is that of the capture, which serves the replay ("replay"), a recording, or both.
    bool replay = true;
    // A recording under way (or asked while the capture starts), its length and weight, and its key.
    bool recording = false, canRecord = true; double recordingSeconds = 0; qint64 recordingBytes = 0; QString recordHotkey;
};
// Always visible at the top of the window, editor included: the state of the replay
// is the most important thing the application has to say.
class ReplayStrip final : public QFrame {
    Q_OBJECT
public:
    explicit ReplayStrip(QWidget* parent = nullptr);
    void apply(const ReplayView& view);
    void attachSearch(QWidget* clips, QWidget* shots);
    void showSearch(bool shots);
    void saved();
    QSize minimumSizeHint() const override { return {780, 70}; }
signals:
    void startRequested();
    void stopRequested();
    void saveRequested();
    void recordRequested();
    void fullScreenRequested();
    void settingsRequested();
protected:
    void resizeEvent(QResizeEvent* event) override;
private:
    void refresh();
    ReplayView m_view;
    QWidget *m_status,*m_recordStatus;
    class CaptureControl *m_replaySwitch,*m_recordSwitch;
    Button *m_primary,*m_retry,*m_openSettings,*m_fix;
    QWidget *m_search;
    bool m_success=false;
};
}
