#pragma once
#include "core/config.h"
#include "platform/source_catalog.h"
#include <QKeySequence>
#include <QWidget>
class QCheckBox;
class QComboBox;
class QKeySequenceEdit;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QSlider;
class QSpinBox;
class QStackedWidget;
class QVBoxLayout;
class QBoxLayout;
class QSpacerItem;
class QVariantAnimation;
namespace clipsapp {
class Gamepad;
class Banner;
class Bar;
class Button;
class Keycaps;
class QualityTile;
class Segmented;
class Tag;
class Tile;
// Three tabs over one profile. Nothing is applied before "Enregistrer"; while the
// replay runs the page says so and offers to stop it, rather than greying out silently.
class SettingsPage final : public QWidget {
    Q_OBJECT
public:
    SettingsPage(AppConfig& config, const QString& settingsPath, QWidget* parent = nullptr);
    Gamepad* gamepad() const { return m_gamepad; }
    void regionAvailability(const QString& warning);
    void refreshCatalog();
    // Reads the applications and devices again and shows the sources against them.
    void refreshSources();
    const SourceCatalog& catalog() const { return m_catalog; }
    void load();
    void collect();
    void setSaved(const AppConfig& saved);
    void setLocked(bool locked);
    void showTab(int index);
    int currentTab() const;
    QKeySequence hotkey() const;
    bool setFps(int fps);
    void setFolder(const QString& path);
    // Whether this build follows a repository for its updates, and the version it is.
    void setUpdates(bool followed, const QString& version);
    // Whether this copy keeps its own shortcut in the Start menu.
    void setStartMenu(bool managed);
    // Whether this copy can start with the session of the system.
    void setLoginStart(bool managed);
    // A game whose launch starts the replay, in "games" mode. The same game twice is kept once.
    void addReplayGame(const QString& executable);
    RecordingProfile& profile();
signals:
    void retryRegion();
    void checkUpdatesRequested();
    void journalRequested();
    void storageRequested();
    void copyDiagnosticRequested();
    void exportHistoryRequested();
    void edited();
    void saveRequested();
    void revertRequested();
    void stopReplayRequested();
    // The theme shown changed, saved or not: the window's icon follows it.
    void themePreviewed();
    void chooseFolderRequested();
    void openSettingsFolderRequested();
    void notice(const QString& title, const QString& text);
private:
    QWidget* buildCaptureTab();
    QWidget* buildAudioTab();
    QWidget* buildGeneralTab(const QString& settingsPath);
    void changed();
    void populateVideoTargets();
    void populateSources();
    void editSource(int index);
    void removeSource(int index);
    void pruneTracks();
    void duplicateProfile();
    void updateEstimate();
    void updateQuality();
    int selectedSize() const;
    void followPreset();
    void leavePreset();
    void updateHotkey();
    void refreshDirty();
    void populateGames();
    void populateGameMixes();
    void chooseGame();
    void updateLoginHint();
    AppConfig& m_config; AppConfig m_saved; SourceCatalog m_catalog; bool m_loading = true, m_locked = false;
    QComboBox* m_profiles; Button* m_duplicate; QList<QWidget*> m_tabButtons; QStackedWidget* m_tabs; Banner* m_lock; QWidget* m_saveBar; QLabel* m_dirtyTitle; QLabel* m_dirtyDetail; Button* m_save;
    QComboBox* m_videoTarget; QWidget* m_advanced;
    // The quality in three choices: the size, the frequency, the preset (-1: set by hand), and the rest on demand.
    QList<QPushButton*> m_sizes; Segmented* m_rates; QList<QualityTile*> m_presets; int m_preset = -1; bool m_applying = false; QLabel* m_presetText; QLabel* m_presetWeight; QCheckBox* m_advancedToggle;
    QComboBox* m_codec; QComboBox* m_encoder; QSpinBox* m_bitrate; QCheckBox* m_cursor;
    QComboBox* m_rateControl; QComboBox* m_quality; QComboBox* m_effort; QLabel* m_bitrateLabel; QLabel* m_qualityLabel;
    QSlider* m_durationSlider; QSpinBox* m_duration; QComboBox* m_memory; QWidget* m_estimateCalm; QLabel* m_estimateCalmText; Bar* m_estimateCalmBar;
    // The sections of « Capture » the list on the left leads to, and beside them what the settings give.
    QWidget* m_anchorHost = nullptr; QList<QWidget*> m_anchors; QScrollArea* m_captureScroll = nullptr; QWidget* m_summary = nullptr; QLabel* m_sumImage = nullptr; QLabel* m_sumRate = nullptr; QLabel* m_sumClip = nullptr; QLabel* m_sumBuffer = nullptr;
    void refreshSummary();
    void resizeEvent(QResizeEvent* event) override;
    // The entries of the sections of « Capture ». The one being read is lit, and follows the page as it scrolls; one
    // asked for by a click stays lit until the page is scrolled by hand, even where the page ends before it reaches the top.
    QList<QPushButton*> m_anchorEntries; int m_anchorAsked = -1; QVariantAnimation* m_anchorSlide = nullptr;
    void showAnchor(int anchor);
    void updateAnchor();
    QBoxLayout* m_captureLayout = nullptr;
    QWidget* m_settingsNav = nullptr;
    QWidget* m_targetSection; QWidget* m_qualitySection; QWidget* m_addSource; QWidget* m_addLane;
    QComboBox* m_storage; QWidget* m_diskProposal; QLabel* m_diskProposalTitle; QLabel* m_diskProposalText; QWidget* m_memoryField;
    QWidget* m_diskBox; QComboBox* m_diskLimit; QLineEdit* m_diskFolder; QLabel* m_diskSpace;
    QWidget* m_estimateWarn; QLabel* m_estimateWarnTitle; QLabel* m_estimateWarnLimit; Bar* m_estimateWarnBar; QLabel* m_estimateWarnText;
    Gamepad* m_gamepad;
    int m_padMask = 0, m_padShot = 0;
    bool m_selectShot = false;
    class PadDiagram* m_padDiagram;
    QComboBox* m_padModel;
    Button* m_shotLearn;
    Button* m_shotClear;
    QLabel* m_shotDisplay;
    QComboBox* m_motion;
    QBoxLayout *m_systemLayout=nullptr,*m_appearanceLayout=nullptr,*m_shortcutLayout=nullptr;
    QWidget *m_shortcutsPage, *m_systemPage, *m_diagnosticPage, *m_folderBlock;
    QLabel* m_pageHeading;
    QLabel* m_profileHeading=nullptr;
    QCheckBox* m_stopSound; QWidget* m_stopOptions; QComboBox* m_stopChoice; QSlider* m_stopVolume; QLabel* m_stopPercent;
    void showPad();
    QLabel* m_padDisplay;
    QLabel* m_padStatus;
    Button* m_padLearn;
    Button* m_padClear;
    QKeySequenceEdit* m_regionKey;
    Keycaps* m_regionCaps;
    Button* m_regionChange;
    Button* m_retryRegion;
    QLabel* m_regionHint;
    QLabel* m_regionWarning;
    Keycaps* m_hotkeyCaps; QKeySequenceEdit* m_hotkey; Button* m_hotkeyChange; QLabel* m_hotkeyHint;
    Tag* m_captureTag; Tag* m_qualityTag; Tag* m_replayTag;
    QVBoxLayout* m_lanes; QLabel* m_sourceNotes; QLineEdit* m_folder; QCheckBox* m_savedSound; QCheckBox* m_savedNotify; QComboBox* m_notificationStyle; QWidget* m_soundOptions; QComboBox* m_sound; QSlider* m_soundVolume; QLabel* m_soundPercent;
    class ThemeEditor* m_themeEditor; Keycaps* m_recordCaps; QKeySequenceEdit* m_recordKey; Button* m_recordChange; QLabel* m_recordHint;
    // The shortcut of the bookmarks.
    Keycaps* m_markCaps; QKeySequenceEdit* m_markKey; Button* m_markChange; QLabel* m_markHint;
    QCheckBox* m_recordSound; QWidget* m_recordSoundOptions; QComboBox* m_recordSoundChoice; QSlider* m_recordVolume; QLabel* m_recordPercent;
    QCheckBox* m_shotSound; QWidget* m_shotSoundOptions; QComboBox* m_shotSoundChoice; QSlider* m_shotVolume; QLabel* m_shotPercent; Keycaps* m_shotCaps; QKeySequenceEdit* m_shotKey; Button* m_shotChange; QLabel* m_shotHint; QVBoxLayout* m_gameMixes; QWidget* m_gameMixHost;
    QWidget* m_updateSection; QCheckBox* m_checkUpdates; QLabel* m_version; QCheckBox* m_closeToTray; QCheckBox* m_startMenu;
    QCheckBox* m_loginStart; QWidget* m_loginWindow; QComboBox* m_loginShow; QLabel* m_loginHint; QComboBox* m_autoReplay; QLabel* m_autoHint; QWidget* m_gamesHost; QVBoxLayout* m_games; QLabel* m_gamesEmpty;
};
}
