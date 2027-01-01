#pragma once
#include "art.h"
#include "core/config.h"
#include "platform/source_catalog.h"
#include "platform/gamepad.h"
#include <QFutureWatcher>
#include <QTimer>
#include <QVariantMap>
#include <QQuickWindow>
#include <functional>

namespace clipsapp::quick {
// The Settings preview never owns the capture engine. Only one thumbnail
// may be outstanding, and a frame belongs to the exact activation that
// requested it, even after switching away and back to the same monitor.
class SourcePreview final : public QObject {
    Q_OBJECT
public:
    using Read=std::function<QImage(const QString&,bool)>;
    SourcePreview(Art& art,Read read);
    void observe(bool foreground,const QString& target,bool cursor);
    QString source() const;
signals:
    void changed();
private:
    Art& m_art;
    Read m_read;
    QTimer m_tick;
    QFutureWatcher<QImage> m_thumbnail;
    QString m_target;
    bool m_cursor=false;
    quint64 m_generation=0, m_pending=0, m_frame=0;
    void fetch();
};

class Preferences final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap levels READ levels NOTIFY levelsChanged)
    Q_PROPERTY(QVariantMap devices READ devices NOTIFY catalogChanged)
    Q_PROPERTY(bool discovering READ discovering NOTIFY catalogChanged)
    Q_PROPERTY(bool livePreviews READ livePreviews CONSTANT)
    Q_PROPERTY(QString screenImage READ screenImage NOTIFY screenChanged)
    Q_PROPERTY(QVariantList themes READ themes NOTIFY colorsChanged)
    Q_PROPERTY(QVariantList favorites READ favorites NOTIFY colorsChanged)
    Q_PROPERTY(QVariantList sounds READ sounds NOTIFY changed)
    Q_PROPERTY(QVariantMap pad READ pad NOTIFY padChanged)
    Q_PROPERTY(QVariantMap captureInfo READ captureInfo NOTIFY changed)
    Q_PROPERTY(QStringList keyConflicts READ keyConflicts NOTIFY keysChanged)
public:
    Preferences(AppConfig& config,Art& art,QQuickWindow* window,bool isolated);
    ~Preferences() override;
    const SourceCatalog& catalog() const { return m_catalog; }
    QVariantMap devices() const;
    QVariantMap levels() const { return m_levels; }
    Q_INVOKABLE void observeAudio(bool enabled,bool recording);
    bool discovering() const { return m_discovery.isRunning(); }
    bool livePreviews() const { return !m_isolated; }
    Q_INVOKABLE void choosingSource(bool choosing) { m_choosing=choosing; updateScreen(); }
    QString screenImage() const { return m_preview.source(); }
    QVariantList themes() const;
    QVariantList favorites() const;
    QVariantList sounds() const;
    QVariantMap captureInfo() const;
    QVariantMap pad() const;
    // Store the failed *saved* sequence per row. An unsaved replacement has
    // not yet been registered, and must not inherit the previous warning.
    enum KeyAction { ReplayKey, RecordKey, MarkKey, ShotKey, RegionKey, KeyCount };
    QStringList keyConflicts() const { return m_keyConflicts; }
    void setKeyConflict(KeyAction action,const QString& shortcut) {
        if (m_keyConflicts.at(action)==shortcut) return;
        m_keyConflicts[action]=shortcut;
        emit keysChanged();
    }
    Gamepad& controller() { return m_pad; }
    Q_INVOKABLE void scan();
    Q_INVOKABLE void observe(int section);
    Q_INVOKABLE void set(const QString& key,const QVariant& value);
    Q_INVOKABLE void manageProfile(const QString& action,const QString& name);
    Q_INVOKABLE void chooseFolder(bool buffer=false);
    Q_INVOKABLE QString locateApplication();
    Q_INVOKABLE void addGame();
    Q_INVOKABLE void removeGame(int index);
    Q_INVOKABLE void preset(int index);
    Q_INVOKABLE void custom(const QString& key,const QVariant& value);
    Q_INVOKABLE void keepTheme(int slot,const QString& name={});
    Q_INVOKABLE void renameTheme(int slot,const QString& name);
    Q_INVOKABLE void copySlot(int slot);
    Q_INVOKABLE void removeTheme(int slot);
    Q_INVOKABLE void copyTheme();
    Q_INVOKABLE bool importTheme(const QString& text);
    Q_INVOKABLE QString pasted() const;
    Q_INVOKABLE QVariantList soundBank(bool classics) const;
    Q_INVOKABLE void listen(const QString& sound,int volume);
    Q_INVOKABLE void route(int row,int track);
    Q_INVOKABLE void enableSource(int row,bool enabled);
    Q_INVOKABLE bool saveSource(int row,const QVariantMap& value);
    Q_INVOKABLE void removeSource(int row);
    Q_INVOKABLE bool track(int row,const QString& name);
    Q_INVOKABLE void removeTrack(int row);
    Q_INVOKABLE void mix(int row,int volume);
    Q_INVOKABLE void exclusions(bool exclude);
    Q_INVOKABLE void forgetMix(const QString& game);
    Q_INVOKABLE int shortcutKey(int key,quint32 scanCode) const;
    Q_INVOKABLE QString keyName(int key,int modifiers) const;
    Q_INVOKABLE bool bind(int action,const QString& text);
    Q_INVOKABLE void learn(bool enabled);
    Q_INVOKABLE QVariantList padLayout(const QString& model) const;
    Q_INVOKABLE QString describe(int mask,bool sony) const;
    Q_INVOKABLE void selectPad(const QString& id);
    Q_INVOKABLE bool bindPads(const QVariantMap& changes,const QString& id);
    Q_INVOKABLE bool bindPad(bool screenshot,int mask);
    Q_INVOKABLE void retryKey();
signals:
    void changed();
    void colorsChanged();
    void levelsChanged();
    void catalogChanged();
    void screenChanged();
    void padChanged();
    void keysChanged();
    void retryRequested();
    void padInput(int mask,bool released);
    void message(const QString& title,const QString& text,bool error);
private:
    AppConfig& m_config;
    SourcePreview m_preview;
    class Monitor;
    std::unique_ptr<Monitor> m_monitor;
    QVariantMap m_levels;
    QQuickWindow* m_window;
    const bool m_isolated;
    RecordingProfile& active() { return *m_config.activeProfile(); }
    const RecordingProfile& active() const { return *m_config.activeProfile(); }
    SourceCatalog m_catalog;
    QFutureWatcher<SourceCatalog> m_discovery;
    QStringList m_keyConflicts=QStringList(KeyCount);
    bool m_scanned=false, m_choosing=false;
    int m_section=-1;
    Gamepad m_pad;
    QString m_selectedPad;
    bool m_observingPad=false, m_wantsLearn=false;
    void updateScreen();
    void updatePad();
    void applyTheme(const ThemeSettings& settings);
};
}
