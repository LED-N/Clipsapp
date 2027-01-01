#pragma once
#include "replay_engine.h"
#include <QThread>
#include <QJsonObject>
namespace clipsapp {
// Methods are called on the owner thread. The worker exclusively owns the
// counters, daily files and MP4 inspection. No reference to the encoder escapes.
class History final : public QObject {
    Q_OBJECT
public:
    explicit History(const QString& folder);
    ~History() override;
    void begin(const RecordingProfile& profile, bool replay, CaptureWindow window = CaptureWindow::Unknown);
    void sample(const CaptureStats& stats, const CapturePace& pace, bool replay, bool ending = false, bool error = false,
                QList<FrameIncident> incidents = {});
    bool encoderBusy() const { return pressure; }
    static bool sharedEncoderBusy(const QJsonObject& load, bool alreadyBusy);
    void event(const QString& kind, QJsonObject data = {});
    void file(const QString& kind, const QString& path, double seconds, quint64 frames = 0, bool incomplete = false);
    void exportTo(const QString& directory);
signals:
    void tick();
    void exported(const QString& path, const QString& error);
    void writeFailed();
private:
    class Worker;
    Worker* worker;
    QThread thread;
    QTimer timer, focusTimer;
    quintptr foreground = 0;
    bool pressure = false;
    int session = 0;
    bool active = false;
};
}
