#pragma once
#include "media/clip_exporter.h"
#include <QPointer>
#include <QTemporaryDir>
#include <QUrl>

class QNetworkReply;
class QNetworkAccessManager;

namespace clipsapp::quick {
// One explicit share at a time. Never use a user's browser session. Keep
// only the public player URL and only while the result is being displayed.
class WebShare final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString phase READ phase NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(int progress READ progress NOTIFY changed)
    Q_PROPERTY(QString link READ link NOTIFY changed)
    Q_PROPERTY(QString problem READ problem NOTIFY changed)
    Q_PROPERTY(QString size READ size NOTIFY changed)
    Q_PROPERTY(bool tooLarge READ tooLarge NOTIFY changed)
    Q_PROPERTY(qint64 catboxLimit READ catboxLimit CONSTANT)
public:
    explicit WebShare(bool isolated);
    ~WebShare() override;
    bool busy() const { return m_phase=="export" || m_phase=="upload"; }
    QString phase() const { return m_phase; }
    int progress() const { return m_progress; }
    QString link() const { return m_link; }
    QString problem() const { return m_problem; }
    QString size() const { return m_size; }
    bool uses(const QString& path) const;
    enum class Host { Gofile, Catbox };
    static constexpr qint64 catboxLimit() { return 200'000'000; } // MB, not MiB
    static bool accepts(Host host,qint64 bytes) { return bytes>0 && (host==Host::Gofile || bytes<=catboxLimit()); }
    bool tooLarge() const { return m_tooLarge; }
    void start(const ClipInfo& info,ClipEdit edit,bool sound,Host host,bool fitCatbox=false);
    static QString catboxLink(const QByteArray& response);
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void reset();
    Q_INVOKABLE bool copyLink() const;
    static QString playerPage(const QByteArray& response,qint64 expected);
    // C++ tests on an isolated Studio can only target a loopback server.
    void useTestServer(quint16 port);
signals:
    void changed();
    void busyChanged();
private:
    const bool m_isolated;
    quint16 m_localPort=0;
    QString m_phase="idle",m_link,m_problem,m_source,m_size;
    int m_progress=0;
    Host m_host=Host::Gofile;
    bool m_abort=false,m_tooLarge=false;
    std::unique_ptr<QTemporaryDir> m_directory;
    std::unique_ptr<ClipExporter> m_encoder;
    QPointer<QNetworkAccessManager> m_network;
    QPointer<QNetworkReply> m_reply;
    void transfer(const QString& path);
    void updateProgress(int percent);
    void complete(const QString& state, const QString& error={});
};
}
