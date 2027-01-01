#pragma once
#include "core/capture_pace.h"
#include <QMainWindow>
#include <QFutureWatcher>
#include <QPointer>
#include <QSet>
#include "core/auto_replay.h"
#include "core/config_store.h"
#include "core/clip_library.h"
#include "capture/replay_engine.h"
#include "platform/global_hotkey.h"
class QPushButton;
class QAction;
class QCloseEvent;
class QShowEvent;
class QStackedWidget;
class QSystemTrayIcon;
class QTimer;
class QVBoxLayout;

namespace clipsapp {
class JournalPage;
class Button;
class ClipEditor;
class FolderWatcher;
struct SourceTarget;
class UpdateService;
class ClipViewer;
class CompressBatch;
class CompressorDialog;
class CompressorPage;
class DiscordBatch;
class LibraryPage;
class OnboardingPage;
class ReplayStrip;
class ScreenshotEditor;
class ImageViewer;
class SettingsPage;
class ThumbnailCache;
class ToastHost;
class MainWindow final : public QMainWindow {
public:
    enum Page { Library, Compressor, Settings, Editor, Onboarding, Screenshots, ScreenshotView, Journal };
    explicit MainWindow(QString configDirectory, QWidget* parent = nullptr, ClipTrashOperation trashOperation = {});
    QJsonObject smokeReport() const;
    bool smokeCheck(QString& error);
    bool writePreviews(const QString& directory, QString& error);
    void setPage(Page page);
    // Updates: the repository followed ("owner/name"), or for tests a local description of a release.
    void followUpdates(const QString& repository, const QUrl& feed = {});
    UpdateService* updates() const { return m_updates; }
    void announceUpdated(const QString& previousVersion);
    // The journal of the versions, open on the one in use.
    void showChangelog();
    // Set once the files of a new version are in place: the application closes and is started again.
    bool relaunchRequested() const { return m_relaunch; }
    // The folder where Windows lists the user's programs: this copy keeps its shortcut there when
    // the settings ask for one. Without this call it never touches the Start menu.
    void manageStartMenu(const QString& programsDirectory);
    // Where the system lists what starts with the session: this copy keeps its entry there when the
    // settings ask for one. Without this call it never touches it.
    void manageLoginStart(const QString& location);
    // Instead of showing the window, waits behind the icon of the notification area. Refused, and
    // nothing is done, when there is no icon to come back from or the welcome page has to be seen.
    bool startInTray();
    // From now on the replay starts by itself, as the settings say. Tests never call it: nothing
    // they run captures the screen. "atLogin" leaves the session time to settle first.
    void beginAutoReplay(bool atLogin);
    // What « Copier le diagnostic » puts on the clipboard, for this load of the machine. "findings" receives how many points it puts first.
    QString diagnosticText(const MachineLoad& load, int* findings = nullptr);
    // From now on the screenshot shortcut works, whether the replay runs or not. Tests never call it:
    // a shortcut is the whole system's, and the copy of Clipsapp in use may hold it.
    void armShortcuts();
    // A screenshot of the captured screen, as the shortcut takes it.
    void takeScreenshot(bool wholeScreen = false);
    // What the recording shortcut does: starts a recording, the replay with it if it is stopped, or stops it.
    void toggleRecording();
    // A crash report left by the previous launch.
    void announceCrash(const QString& report);
    // Clipsapp Lab opened for the first time, with the settings of Clipsapp.
    void announceLabSettings();
    // Brings the window back from the notification area, as when the application is started again.
    void surface();
    // The window of the application: closing it for good, from its icon or from an update, ends the program.
    void quitWhenClosed();
    // As "Quitter" in the menu of the icon: settings left unsaved are asked about first.
    void quit();
protected:
    void closeEvent(QCloseEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
private:
    // The parts of the constructor, called in this order: the icon of the notification area, then
    // what each part of the window and each task in the background answers.
    void buildTray();
    void connectReplay();
    void connectLibrary();
    void connectScreenshots();
    void connectCompressor();
    void connectSettings();
    void connectUpdates();
    void connectEditor();
    void connectOnboarding();
    void connectFileTasks();
    void watchLibraryFolder();
    QWidget* buildRail();
    void rebuildRail();
    void updateNav();
    bool dirty() const;
    bool saveConfig(bool announce = true);
    void revertConfig();
    void refreshLibrary();
    void rebuildLibrary();
    // The copies earlier versions kept in « Partage Discord », offered for cleaning on the page of the compressor.
    void refreshOldCopies();
    void updateBusy();
    // The compressor on these clips, for a goal (CompressorDialog::Goal) or to choose one; with no clip, the library compressing in the background.
    void openCompressor(QStringList paths, int goal, bool fromEditor = false, bool library = false, bool quick = false);
    void savedFeedback(const QString& path);
    // Classifying puts each file in the folder of its game, created when needed; « Revenir au dossier
    // d'origine » ("game" empty) takes it back where it was. What stays where it is only changes its label.
    void classifyClips(const QStringList& paths, const QString& game);
    // The folder a file goes into when classified under "game", empty when it stays where it is.
    QString filingFolder(const QString& path, const QString& game) const;
    void startFiling(const QList<Filed>& plan, const QList<FileMove>& moves, bool automatic);
    void finishFiling(QList<Filed> plan, const FileMoves& result, bool automatic);
    // Once both lists are read: the clips classified before classifying moved files go to the folder of their game.
    void fileClassifiedClips();
    // Files being deleted, renamed or moved: the lists and the editor wait for them.
    bool filesBusy() const;
    // Asked first unless "confirmed"; "permanent" skips the trash of the system.
    void deleteClips(QStringList paths, bool confirmed = false, bool permanent = false);
    void renameClip(const QString& path, const QString& name);
    void copyFiles(const QStringList& paths);
    // Whether some of these clips will not play everywhere on Discord: if so it is said, and true.
    bool warnShared(const QStringList& paths, bool copied = false);
    void revealFile(const QString& path);
    void chooseLibraryFolder();
    void openClip(const QString& path);
    // By value: the editor may hand over a path it forgets on opening.
    void openScreenshot(QString path);
    void viewImages(const QStringList& playlist, int index);
    void refreshScreenshots();
    void rebuildScreenshots();
    void screenshotFromClip(const QString& path, qint64 positionMs, const QRect& crop);
    void screenshotDone();
    void bindScreenshotHotkey(bool announce);
    void bindRegionHotkey();
    void captureRegion();
    QPointer<QWidget> m_regionOverlay, m_captureNotice;
    void notifyCapture(const QString& title, const QString& detail);
    GlobalHotkey* m_regionHotkey;
    void bindRecordHotkey(bool announce);
    // The shortcut of the bookmarks; a bookmark set now; those a clip or a recording that
    // ran from "startedAt" to "endedAt" holds, kept with it; and what is kept of them beside the settings.
    void bindMarkHotkey(bool announce);
    void noteMark();
    void keepMarks(const QString& path, qint64 startedAt, qint64 endedAt);
    void loadMarks();
    bool saveMarks();
    QSet<QString> m_protected;
    QPointer<QWidget> m_pendingTrash;
    // The logo in the colors of the theme, on the window and its icon; with "files", the Start menu's too.
    void refreshIcons(bool files);
    // The game a clip or a screenshot belongs to: its classification, or its folder. Empty when it has none.
    QString gameOf(const QString& path) const;
    TrackMix mixForClip(const QString& path) const;
    // Queued or under way in the compression that saves room: it is neither renamed nor deleted meanwhile.
    bool compressing(const QString& path) const;
    void adoptGameMix(const QString& game, const TrackMix& mix);
    void viewClips(const QStringList& playlist, int index, bool fromEditor = false);
    void toggleCapture();
    void startCapture(ReplayEngine::Purpose purpose = ReplayEngine::Purpose::Replay);
    // The replay the user stops: what starts it by itself waits until its reason comes again.
    void stopCapture();
    bool startAutomatically(const QString& reason);
    void autoReplayTick();
    const SourceTarget* mainScreen() const;
    void copyDiagnostic();
    void saveReplay();
    void captureWholeScreen();
    void updateCapture();
    void showUpdate();
    void installUpdate();
    void refreshUpdateButton();
    void refreshTray();
    // The usual mix: handed to what plays and exports clips, replaced on request, learnt from the exports.
    void spreadMix();
    void adoptMix(const TrackMix& mix);
    void learnMix(const TrackMix& levels, const QString& game);
    QString mixText(const TrackMix& from, const TrackMix& to) const;
    QString targetName(const VideoSettings& video) const;
    RecordingProfile& profile();

    ConfigStore m_store;
    LibraryLabels m_labels;
    AppConfig m_config, m_saved;
    QString m_loadError, m_replayError;
    bool m_rescanPending = false, m_shareRescanPending = false, m_restartPending = false, m_scanned = false, m_diagnosing = false;
    ReplayEngine* m_replay;
    GlobalHotkey* m_globalHotkey;
    QList<ClipEntry> m_clips;
    QStringList m_oldCopies; qint64 m_oldCopyBytes = 0;
    QSet<QString> m_fresh;
    QStringList m_selectAfterScan;
    QString m_reopenAfterRename;
    QFutureWatcher<LibraryScan>* m_scan;
    QFutureWatcher<ClipTrashResult>* m_trash;
    QFutureWatcher<LibraryScan>* m_shareScan;
    QFutureWatcher<ClipRename>* m_rename;
    QString m_renaming;
    // The files a classification moves, what each is classified under, and the clip the editor opens again after.
    QFutureWatcher<FileMoves>* m_move; QList<Filed> m_filing; QString m_reopenAfterMove; bool m_filingAutomatic = false, m_classifiedFiled = false; QStringList m_selectShotsAfterScan;
    ClipTrashOperation m_trashOperation; bool m_trashPermanent = false;
    DiscordBatch* m_batch;
    QPointer<CompressorDialog> m_compressDialog;
    // Saving room, one clip or the whole library; what it replaces, the editor opens again on.
    CompressBatch* m_compress; QString m_reopenAfterCompress; bool m_cacheHeldForCompress = false, m_volumeToSave = false;
    ThumbnailCache* m_cache;
    ToastHost* m_toasts;
    ReplayStrip* m_strip;
    QWidget* m_rail = nullptr;
    QWidget* m_clipsNav; QWidget* m_compressNav; QWidget* m_settingsNav;
    QStackedWidget* m_pages;
    JournalPage* m_journal;
    QPushButton* m_versionButton;
    Page m_previousPage=Library;
    void openJournal(QString previous);
    LibraryPage* m_library;
    CompressorPage* m_compressor;
    SettingsPage* m_settings;
    ClipEditor* m_editor;
    ClipViewer* m_viewer = nullptr;
    OnboardingPage* m_onboarding;
    int m_libraryFilter = 0; QString m_libraryGame;
    bool m_firstLaunch = false, m_relaunch = false;
    UpdateService* m_updates; Button* m_updateButton;
    QSystemTrayIcon* m_tray; QAction* m_traySave; QAction* m_trayToggle; QAction* m_trayRecord;
    QString m_programs; bool m_quitting = false, m_quitOnClose = false; TrackMix m_mixAsked;
    QString m_configDirectory, m_loginLocation, m_scanWarning, m_themeIcon; bool m_trayStart = false;
    AutoReplay m_auto; QTimer* m_autoWatch; bool m_autoArmed = false;
    // The folder of the clips, followed for what the Explorer adds, renames or removes in it.
    QString m_writingRecording;
    FolderWatcher* m_folderWatch; QTimer* m_folderSettle; bool m_folderLibrary = false, m_folderSharing = false, m_folderShots = false;
    // Screenshots: their page, their editor, what the folder holds, the shortcut and the capture under way.
    LibraryPage* m_shots; ScreenshotEditor* m_shotEditor; ImageViewer* m_imageViewer = nullptr; QList<ClipEntry> m_images; QSet<QString> m_freshShots;
    QFutureWatcher<LibraryScan>* m_imageScan; bool m_imageRescanPending = false, m_imagesScanned = false;
    GlobalHotkey* m_shotHotkey; GlobalHotkey* m_recordHotkey; bool m_shortcutsArmed = false; QFutureWatcher<QString>* m_shotTask;
    // When bookmarks were set, when the last clip was asked for and the recording started and
    // was asked to stop (ms of the clock), and the bookmarks of each clip, in ms from its start.
    QHash<QString,QHash<qint64,QString>> m_markLabels;
    QHash<QString,QIcon> m_gameIcons;
    GlobalHotkey* m_markHotkey; QList<qint64> m_markTimes; qint64 m_saveAskedAt = 0, m_recordStartedAt = 0, m_recordStopAskedAt = 0; QHash<QString, QList<qint64>> m_marks;
    QWidget* m_shotsNav; int m_shotFilter = 0; QString m_shotGame, m_mixAskedGame, m_shotLabel;
};
}
