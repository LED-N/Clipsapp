#pragma once
#include "art.h"
#include "markup.h"
#include "playback.h"
#include "preferences.h"
#include "shelf.h"
#include "work.h"
#include "core/config_store.h"
#include "core/auto_replay.h"
#include "capture/replay_engine.h"
#include "platform/source_catalog.h"
#include "platform/folder_watch.h"
#include "platform/gamepad.h"
#include "platform/global_hotkey.h"
#include "ui/update_service.h"
#include <QPointer>
#include <QMenu>
#include <QQuickView>
#include <QSystemTrayIcon>

namespace clipsapp::quick {
struct FileJobResult {
    QStringList removed, errors;
    QStringList restored;
    QList<Filed> filed;
    ClipRename rename;
};
struct LibraryResult {
    QString root;
    LibraryScan videos, images, shares;
    QVariantMap disk;
};
QVariantMap themeData(const ThemeSettings& settings);
QVariantMap diskInfo(const QString& path);
class Studio final : public QQuickView {
    Q_OBJECT
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QString updatedFrom READ updatedFrom NOTIFY installed)
    Q_PROPERTY(QVariantMap distribution READ distribution NOTIFY distributionChanged)
    Q_PROPERTY(QStringList versions READ versions CONSTANT)
    Q_PROPERTY(bool software READ software CONSTANT)
    Q_PROPERTY(bool firstLaunch READ firstLaunch NOTIFY configChanged)
    Q_PROPERTY(QVariantMap palette READ palette NOTIFY paletteChanged)
    Q_PROPERTY(int motion READ motion NOTIFY paletteChanged)
    Q_PROPERTY(QVariantMap options READ options NOTIFY configChanged)
    Q_PROPERTY(QVariantMap profile READ profileData NOTIFY configChanged)
    Q_PROPERTY(QVariantMap capture READ capture NOTIFY captureChanged)
    Q_PROPERTY(QVariantMap disk READ disk NOTIFY diskChanged)
    Q_PROPERTY(bool dirty READ dirty NOTIFY configChanged)
    Q_PROPERTY(QVariantMap performance READ performance NOTIFY performanceChanged)
    Q_PROPERTY(bool diagnosing READ diagnosing NOTIFY performanceChanged)
    Q_PROPERTY(bool filesBusy READ filesBusy NOTIFY filesChanged)
    Q_PROPERTY(int pendingTrash READ pendingTrash NOTIFY filesChanged)
    Q_PROPERTY(int pendingOriginals READ pendingOriginals NOTIFY filesChanged)
    Q_PROPERTY(QStringList categories READ categories NOTIFY diskChanged)
    Q_PROPERTY(QString library READ library NOTIFY diskChanged)
public:
    explicit Studio(const QString& directory, bool isolated = false, ClipTrashOperation trash = {},
                    CaptureBackendFactory isolatedSource = {});
    ~Studio() override;
    bool initialize();
    void quit();
    void surface();
    bool startInTray();
    void beginAutoReplay(bool atLogin);
    void announceCrash(const QString& report);
    void announceLabSettings();
    void followUpdates(const QString& repository);
    UpdateService* updates() { return m_updates; }
    // An isolated test window may only use a local, sandboxed installation.
    bool followTestFeed(const QString& testRoot,const QUrl& feed);
    QVariantMap distribution() const;
    bool migrationRequested() const { return m_migrateOnExit; }
    bool installFailed() const { return m_installFailed; }
    bool relaunchRequested() const { return m_relaunch; }
    bool smokeCheck(QString& error);
    bool writePreviews(const QString& directory,QString& error);
    QJsonObject smokeReport() const;
    Q_INVOKABLE void finishQuit();
    Q_INVOKABLE void captureWhole();
    Q_INVOKABLE QVariantMap memoryUsage() const;
    Q_INVOKABLE void dismissAlert();
    Q_INVOKABLE void updateAction();
    Q_INVOKABLE bool saveUpdateMode(const QString& value);
    Q_INVOKABLE void installPortable();
    QString version() const { return QStringLiteral(CLIPSAPP_VERSION); }
    bool software() const;
    QString updatedFrom() const { return m_updatedFrom; }
    void announceUpdated(const QString& version);
    QStringList versions() const;
    Q_INVOKABLE QVariantMap release(int index) const;
    bool firstLaunch() const { return m_firstLaunch; }
    QVariantMap palette() const { return themeData(m_config.theme); }
    int motion() const;
    QVariantMap options() const;
    Preferences* preferences() const { return m_prefs; }
    void manageStartMenu(const QString& programsDirectory);
    void manageLoginStart(const QString& location);
    void armShortcuts();
    bool setGameLogo(const QString& game,const QString& path);
    Q_INVOKABLE void chooseGameLogo(const QString& game,bool reset);
    Q_INVOKABLE void editingShortcut(bool editing);
    Q_INVOKABLE bool saveConfig(bool announce=true);
    Q_INVOKABLE void revertConfig();
    QVariantMap profileData() const;
    QVariantMap capture() const { return m_capture; }
    QVariantMap disk() const { return m_library.disk; }
    bool dirty() const { return m_config.toJson()!=m_saved.toJson(); }
    QString library() const;
    Work& operations() { return *m_work; }
    Playback& player() { return *m_deck; }
    Shelf& clips() { return m_clips; }
    Shelf& shots() { return m_shots; }
    Q_INVOKABLE void windowAction(const QString& action);
    Q_INVOKABLE void startResize(int edges);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void skim(QObject* owner, const QString& path, double position);
    Q_INVOKABLE void endSkim(QObject* owner=nullptr);
    Q_INVOKABLE void reveal(const QString& path);
    Q_INVOKABLE void classify(const QStringList& paths, const QString& game);
    Q_INVOKABLE void renameFile(const QString& path,const QString& name);
    Q_INVOKABLE void orderLibrary(bool games,const QStringList& order);
    Q_INVOKABLE void trashFiles(const QStringList& paths) { trashFiles(paths,m_saved.permanentDelete); }
    Q_INVOKABLE void trashFiles(const QStringList& paths,bool permanent);
    Q_INVOKABLE void undoTrash();
    Q_INVOKABLE void cancelSelectionTrash();
    Q_INVOKABLE void logoReward();
    QVariantMap performance() const;
    bool diagnosing() const { return m_diagnosing; }
    Q_INVOKABLE void copyDiagnostic();
    Q_INVOKABLE void exportMeasures();
    QStringList categories() const;
    bool filesBusy() const { return m_filesBusy; }
    int pendingTrash() const { return int(m_pending.size())+pendingOriginals(); }
    int pendingOriginals() const { return int(m_pendingOriginals.size()); }
    Q_INVOKABLE void favorite(const QStringList& paths, bool starred);
    Q_INVOKABLE void protect(const QStringList& paths, bool locked);
    Q_INVOKABLE void dragFiles(const QStringList& paths);
    Q_INVOKABLE void copy(const QStringList& paths, bool pixels = false);
    Q_INVOKABLE QString cornerSource(const QUrl& source,qreal aspect,qreal corner,qreal zoom) const;
    Q_INVOKABLE QString url(const QString& path) const;
    Q_INVOKABLE void takeShot(bool wholeScreen = false);
    QQuickView* chooseRegion(QImage frame, const QString& game, QScreen* output);
    Q_INVOKABLE void region();
    Q_INVOKABLE void finishRegion(const QRectF& rect);
    Q_INVOKABLE void still();
    Q_INVOKABLE void saveAnnotation(QObject* pen,const QString& path,const QString& expectedKey,bool clipboard);
    Q_INVOKABLE void toggleReplay();
    Q_INVOKABLE void toggleRecording();
    Q_INVOKABLE void saveReplay();
    Q_INVOKABLE void previewNotification();
    Q_INVOKABLE void notice(const QString& title, const QString& body = {}, const QString& icon = "info");
    void toast(const QString& title, const QString& body = {}, const QString& icon = "info",
               const QString& action = {}, std::function<void()> callback = {});
    Q_INVOKABLE void acceptNotice(int id);
signals:
    void skimmed(QObject* owner,const QString& source,qint64 timestamp);
    void installed();
    void distributionChanged();
    void updateProgressRequested();
    void filesChanged();
    void fileDragStarted(const QList<QUrl>& urls);
    void performanceChanged();
    void memoryReclaimed(bool ok);
    void configChanged();
    void paletteChanged();
    void captureChanged();
    void diskChanged();
    void notified(const QString& title, const QString& body, const QString& icon, const QString& action, int id);
    void replaySaved();
    void copyScreenshot(const QImage& pixels);
    void navigate(int page, int detail);
    void quitRequested(bool recording,bool working);
protected:
    void closeEvent(QCloseEvent* event) override;
private:
    friend class Work;
    Index m_index;
    Work* m_work=nullptr;
    PackingList* m_table=nullptr;
    Art* m_art;
    Shelf m_clips, m_shots;
    Playback* m_deck = nullptr;
    const bool m_isolated;
    const bool m_canCapture;
    const QString m_directory;
    ConfigStore m_store;
    AppConfig m_config, m_saved;
    Preferences* m_prefs=nullptr;
    QString m_programs,m_loginLocation,m_themeIcon;
    QVariantMap m_options,m_profile;
    void setupConfig();
    void syncConfig();
    void updatePalette();
    void bindShortcuts(bool retry=false);
    void prepareLogos();
    void matchLibraryGames();
    void rememberGameLogo(const QString& game,const QString& executable);
    void loadLogos(QHash<QString,QString> paths, bool cached);
    QSet<QString> m_requestedLogos, m_checkedGames;
    bool m_readLogoCache=false;
    unsigned m_logoVersion=0;
    GlobalHotkey m_shotKey{this,0x4c44}, m_recordKey{this,0x4c45}, m_markKey{this,0x4c46}, m_zoneKey{this,0x4c47};
    bool m_armed=false,m_keyEditing=false;
    QString m_error, m_updatedFrom;
    bool m_firstLaunch = false;
    RecordingProfile& profile() { return *m_config.activeProfile(); }
    void persist();
    void setupLibrary();
    void setupMemoryRest();
    void setupSkimming();
    void pullStill();
    QThreadPool m_stillPool;
    QFutureWatcher<QImage> m_stillTask;
    QPointer<QObject> m_stillOwner;
    std::shared_ptr<std::atomic_bool> m_stillStop;
    QString m_stillPath;
    qint64 m_stillTime=-1, m_stillWanted=-1;
    unsigned m_stillSerial=0;
    LibraryResult m_library;
    QFutureWatcher<LibraryResult> m_scan;
    bool m_scanning = false, m_rescan = false;
    QStringList m_wantedClips, m_wantedShots;
    FolderWatcher m_watcher;
    QTimer m_settle;
    ClipTrashOperation m_trash;
    QHash<QString,QString> m_pending;
    QList<ShotBackup> m_pendingOriginals;
    QFutureWatcher<AnnotationResult>* m_annotationTask=nullptr;
    bool m_undoRequested=false;
    void resolveTrash(bool undo);
    void reloadShot(const QString& path);
    QTimer m_binTimer;
    bool m_filesBusy=false, m_draggingFiles=false;
    QFutureWatcher<FileJobResult> m_task;
    void setupFiles();
    MediaItem* known(const QString& path) const;
    QString filingFolder(const QString& path,const QString& game) const;
    bool available(const QStringList& paths);
    void runFiles(const QString& operation,const QStringList& paths, const QString& name={},bool permanent=false,
                  const QList<ShotBackup>& originals={});
    std::function<void()> m_notificationAction;
    int m_message = 0;
    ReplayEngine m_replay;
    AutoReplay m_auto;
    GlobalHotkey m_saveKey{this};
    QList<qint64> m_markTimes;
    qint64 m_recordAt=0, m_stopAt=0, m_saveAt=0;
    void keepMarks(const QString& path,qint64 start,qint64 end);
    QVariantMap m_capture;
    QString m_writing, m_replayError;
    void setupShots();
    QPointer<QQuickView> m_region;
    QImage m_frozen;
    QString m_regionFolder, m_shotLabel;
    QFutureWatcher<QPair<QString,QImage>> m_shotTask;
    bool m_shotPending=false;
    void setupDiagnostics();
    void samplePerformance();
    bool m_diagnosing=false,m_replayOnDisk=false;
    QElapsedTimer m_sampleTime;
    struct Sample { qint64 time; CapturePace pace; };
    QList<Sample> m_samples;
    void setupReplay();
    void updateCapture();
    bool start(ReplayEngine::Purpose purpose,bool automatic=false);
    void runtime();
    void refreshTray();
    void autoTick();
    void autoStart(const QString& program);
    void message(const QString& title,const QString& detail,const QString& icon,
                 const QString& action={},std::function<void()> callback={},bool sample=false);
    QSystemTrayIcon* m_tray=nullptr;
    std::unique_ptr<QMenu> m_trayMenu;
    QAction *m_traySave=nullptr,*m_trayToggle=nullptr,*m_trayRecord=nullptr;
    QTimer m_watchGames,m_trayTimeout;
    QFutureWatcher<QStringList> m_gameScan;
    QPointer<QQuickView> m_alert;
    bool m_autoReady=false,m_screenLost=false;
    bool m_quitting=false,m_relaunch=false,m_restart=false,m_stopping=false;
    UpdateService* m_updates=nullptr;
    QTimer m_updateDelay,m_restartDelay;
    bool m_portable=false,m_managed=false,m_migrateOnExit=false;
    bool m_manualInstall=false,m_installFailed=false,m_autoDownload=false,m_hasChecked=false;
    bool m_installPending=false;
    QString m_updateError;
    void setupDistribution();
    void bindUpdates();
    void updatePolicyChanged();
    void resumeRequestedUpdate();
    bool canRestart() const;
    void finishUpdate();
    QStringList m_qmlIssues;
};
}
