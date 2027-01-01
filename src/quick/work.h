#pragma once
#include "shelf.h"
#include "web_share.h"
#include "ui/compress_batch.h"
#include "ui/discord_batch.h"
#include "media/clip_exporter.h"
#include <QTemporaryDir>
#include <QElapsedTimer>

namespace clipsapp::quick {
class Studio;
class PackingList final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(int chosen READ chosen NOTIFY selectionChanged)
    Q_PROPERTY(qint64 total READ total NOTIFY selectionChanged)
    Q_PROPERTY(qint64 largest READ largest NOTIFY changed)
    Q_PROPERTY(int protectedCount READ protectedCount NOTIFY selectionChanged)
    Q_PROPERTY(QStringList selection READ selection NOTIFY selectionChanged)
public:
    PackingList(Shelf& clips, QObject* parent);
    int rowCount(const QModelIndex& parent={}) const override { return parent.isValid()?0:int(m_paths.size()); }
    QVariant data(const QModelIndex& index,int role) const override;
    QHash<int,QByteArray> roleNames() const override;
    int count() const { return rowCount(); }
    int chosen() const { return int(m_selection.size()); }
    qint64 total() const { return m_bytes; }
    qint64 largest() const { return m_largest; }
    int protectedCount() const { return m_locked; }
    QStringList selection() const;
    Q_INVOKABLE void open();
    Q_INVOKABLE void close();
    Q_INVOKABLE void toggle(int row);
    Q_INVOKABLE void all(bool check);
    Q_INVOKABLE void sort(int field);
    Q_INVOKABLE void choose(const QStringList& paths);
    int sortField() const { return m_sort; }
private:
    Shelf& m_clips;
    QStringList m_paths;
    QSet<QString> m_selection;
    QStringList m_incoming;
    qint64 m_bytes=0, m_largest=0;
    int m_locked=0,m_sort=2;
    bool m_desc=true,m_active=false;
    void reload();
    void recount();
signals:
    void changed();
    void selectionChanged();
};
class Work final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QString mode READ mode NOTIFY changed)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(QVariantMap activity READ activity NOTIFY changed)
    Q_PROPERTY(QVariantMap suggestions READ suggestions NOTIFY suggested)
    Q_PROPERTY(QStringList oldCopies READ oldCopies NOTIFY oldCopiesChanged)
public:
    explicit Work(Studio& studio);
    ~Work() override;
    int rowCount(const QModelIndex& parent={}) const override;
    QVariant data(const QModelIndex& index,int role) const override;
    QHash<int,QByteArray> roleNames() const override { return {{Qt::UserRole+1,"job"}}; }
    QString mode() const { return m_mode; }
    bool running() const;
    bool uses(const QString& path) const;
    bool replacing() const { return m_space.replacing(); }
    void captureBusy(bool busy) { m_space.setCaptureBusy(busy); }
    QVariantMap activity() const;
    QVariantMap suggestions() const;
    QStringList oldCopies() const;
    Q_INVOKABLE bool store(const QStringList& files,int level,bool processor,int after,bool again=false);
    Q_INVOKABLE bool share(const QStringList& files,qint64 limit,const QString& codec,bool resize,bool edited);
    Q_INVOKABLE void publishClip(const QString& path,const QString& key,bool sound,const QString& host="gofile",bool fitCatbox=false);
    WebShare& webShare() { return m_web; }
    Q_INVOKABLE qint64 inputSize(const QStringList& paths) const;
    Q_INVOKABLE QVariantMap estimate(qint64 limit,const QString& codec,bool resize) const;
    Q_INVOKABLE QVariantMap plan(int kind,int quality,bool exact,int audioFormat=0) const;
    Q_INVOKABLE QString folder(const QString& initial) const;
    Q_INVOKABLE bool exportFile(const QString& folder,const QString& name,int kind,int quality,int mix,bool exact,int audioFormat=0);
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void finish();
    Q_INVOKABLE void preferRemoval(bool checked);
    Q_INVOKABLE void removeOriginal();
    Q_INVOKABLE void mix(bool adopt);
    Q_INVOKABLE void retry(int row);
    Q_INVOKABLE void copy(int row=-1,bool drag=false);
    Q_INVOKABLE void openOutput(int row=0);
    Q_INVOKABLE QVariantMap result(int row) const;
    Q_INVOKABLE void cleanCopies();
signals:
    void changed();
    void suggested();
    void oldCopiesChanged();
    void ready();
private:
    Studio& s;
    QString m_mode;
    QStringList m_sources;
    QSet<QString> m_locked;
    std::shared_ptr<QTemporaryDir> m_temp;
    CompressBatch m_space;
    DiscordBatch m_share;
    ClipExporter m_export;
    WebShare m_web;
    ClipEdit m_edit;
    QString m_target,m_problem,m_stage,m_originalKey,m_exportKey;
    QDateTime m_originalTime;
    int m_kind=0,m_progress=0,m_rows=0,m_last=-1;
    bool m_cancelled=false,m_stopping=false,m_dragging=false;
    QElapsedTimer m_stopwatch;
    QString m_game;
    TrackMix m_suggested;
    void learn(const ClipEdit& edit,const QString& path);
    void update();
    void complete(bool cancelled);
    void begin(const QString& mode,const QStringList& files);
    bool canStart(const QStringList& files);
    void placed(const QString& path,const QString& original);
};
}
