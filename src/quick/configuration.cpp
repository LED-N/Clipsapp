#include "studio.h"
#include "core/game_identity.h"
#include "platform/game_detection.h"
#include "platform/login_start.h"
#include "platform/start_menu.h"
#include "platform/windows_monitors.h"
#include "ui/theme.h"
#include "ui/clip_feedback.h"
#include <QApplication>
#include <QImageReader>
#include <QFileDialog>
#include <QSaveFile>
#include <QtConcurrentRun>
#include <QDir>
#include <QJsonArray>
#include <QQmlContext>
#include <QQmlEngine>
#include "core/i18n.h"
#include <QScreen>
#ifdef Q_OS_WIN
#include <windows.h>
#include <shellapi.h>
#endif

namespace clipsapp::quick {
void Studio::setupConfig() {
    m_prefs=new Preferences(m_config,*m_art,this,m_isolated);
    rootContext()->setContextProperty("prefs",m_prefs);
    connect(m_prefs,&Preferences::changed,this,&Studio::syncConfig);
    connect(m_prefs,&Preferences::colorsChanged,this,&Studio::updatePalette);
    connect(m_prefs,&Preferences::retryRequested,this,[this]{bindShortcuts(true);});
    connect(m_prefs,&Preferences::message,this,[this](const QString& title,const QString& detail,bool error) {
        toast(title,detail,error?"warn":"ok");
    });
    connect(&m_shotKey,&GlobalHotkey::activated,this,[this]{takeShot();});
    connect(&m_recordKey,&GlobalHotkey::activated,this,&Studio::toggleRecording);
    connect(&m_markKey,&GlobalHotkey::activated,this,[this] {
        if (!m_replay.replaying() && !m_replay.recording()) return;
        const auto now=QDateTime::currentMSecsSinceEpoch();
        if (!m_markTimes.isEmpty() && now-m_markTimes.last()<500) return;
        m_markTimes.append(now);
        while (m_markTimes.size()>500) m_markTimes.removeFirst();
        if (m_saved.clipSavedSound) playClipSavedSound("beep",m_saved.clipSavedSoundVolume);
    });
    connect(&m_zoneKey,&GlobalHotkey::activated,this,&Studio::region);
    connect(&m_prefs->controller(),&Gamepad::saveRequested,this,&Studio::saveReplay);
    connect(&m_prefs->controller(),&Gamepad::screenshotRequested,this,[this]{takeShot(true);});
    connect(&m_prefs->controller(),&Gamepad::detected,this,[this] {
        auto& controller=m_prefs->controller();
        bool pending=false,saved=false;
        for (const auto& id:controller.devices()) {
            pending|=m_config.attachPad(id);
            saved|=m_saved.attachPad(id);
        }
        if (saved) {
            // Migrate only the saved bindings. Unrelated draft edits must
            // never be committed merely because a controller connected.
            if (m_armed) controller.setBindings(m_saved,m_replay.replaying(),true);
            QString error;
            if (m_error.isEmpty() && !m_store.save(m_saved,error))
                toast(trText("Réglages non enregistrés"),error,"warn");
        }
        if (pending || saved) emit m_prefs->changed();
    });
#ifdef Q_OS_WIN
    if (!m_isolated) {
        const auto monitors=windowsMonitors();
        for (auto& profile:m_config.profiles) {
            // The setup can already have written the four startup choices.
            // A new profile still needs the primary screen for manual capture.
            if (profile.video.targetId.isEmpty() && (m_firstLaunch || profile.video.targetLabel.isEmpty())) {
                for (const auto& monitor:monitors) if (monitor.primary) {
                    profile.video.targetId=monitorTargetId(monitor); profile.video.targetLabel=monitorLabel(monitor);
                }
            } else if (profile.video.targetId.startsWith("screen:")) {
                const auto stable=stableMonitorTarget(profile.video.targetId);
                if (!stable.isEmpty() && stable!=profile.video.targetId) {
                    profile.video.targetId=stable;
                    for (const auto& monitor:monitors) if (stable==monitorTargetId(monitor)) profile.video.targetLabel=monitorLabel(monitor);
                }
            }
        }
        m_saved=m_config;
    }
#endif
    prepareLogos();
    syncConfig();
}
namespace {
QImage executableIcon(const QString& path) {
#ifdef Q_OS_WIN
    // Resolve only the executable of a declared or recognized game. Don't
    // wake network shares, search the user's disks or invoke shell handlers.
    const auto file=QDir::toNativeSeparators(path);
    if (file.size()<7 || file.at(1)!=':' || file.at(2)!='\\' || !file.endsWith(".exe",Qt::CaseInsensitive)) return {};
    const auto drive=GetDriveTypeW(file.left(3).toStdWString().c_str());
    if (drive!=DRIVE_FIXED && drive!=DRIVE_REMOVABLE) return {};
    if (!QFileInfo(file).isFile()) return {};
    HICON icon=nullptr;
    if (ExtractIconExW(file.toStdWString().c_str(),0,&icon,nullptr,1)!=1 || !icon) return {};
    auto result=QImage::fromHICON(icon);
    DestroyIcon(icon);
    if (result.width()>64 || result.height()>64)
        result=result.scaled(64,64,Qt::KeepAspectRatio,Qt::SmoothTransformation);
    return result;
#else
    Q_UNUSED(path)
    return {};
#endif
}
}
void Studio::prepareLogos() {
    QHash<QString,QString> paths;
    for (const auto& exe : std::as_const(m_saved.replayGames)) {
        const auto key=gameKey(gameNameFromApplication(exe,{}));
        if (key.isEmpty() || !m_index.logo(key).isEmpty() || m_requestedLogos.contains(key)) continue;
        paths[key]=exe;
    }
    loadLogos(paths,!std::exchange(m_readLogoCache,true));
}
void Studio::matchLibraryGames() {
    if (m_isolated || m_checkedGames.size()>=128) return;
    QHash<QString,QString> missing;
    for (const auto* shelf:{&m_clips,&m_shots}) {
        for (const auto& game:shelf->games()) {
            const auto key=gameKey(game.toMap().value("name").toString());
            if (key.isEmpty() || key=="nonclassé" || key=="uncategorized" || m_checkedGames.contains(key) ||
                m_requestedLogos.contains(key) || !m_index.logo(key).isEmpty()) continue;
            m_checkedGames.insert(key);
            // Empty paths ask the worker to resolve these titles locally.
            missing.insert(key,QString());
            if (m_checkedGames.size()>=128) break;
        }
        if (m_checkedGames.size()>=128) break;
    }
    loadLogos(std::move(missing),false);
}
void Studio::rememberGameLogo(const QString& game,const QString& exe) {
    const auto key=gameKey(game);
    if (key.isEmpty() || exe.isEmpty() || !m_index.logo(key).isEmpty() || m_requestedLogos.contains(key)) return;
    loadLogos({{key,exe}},false);
}
void Studio::loadLogos(QHash<QString,QString> paths,bool cached) {
    if (!cached && paths.isEmpty()) return;
    using Images=QHash<QString,QImage>;
    for (auto it=paths.cbegin();it!=paths.cend();++it) m_requestedLogos.insert(it.key());
    auto* task=new QFutureWatcher<Images>(this);
    connect(task,&QFutureWatcher<Images>::finished,this,[this,task,keys=paths.keys()] {
        const auto images=task->result();
        task->deleteLater();
        for (const auto& key : keys) m_requestedLogos.remove(key);
        QSet<QString> updated;
        for (auto it=images.cbegin();it!=images.cend();++it) {
            if (m_index.logos.contains(it.key())) continue;
            const auto tag="app"+QString::fromLatin1(it.key().toUtf8().toHex());
            m_art->badges[tag]=it.value();
            m_index.logos[it.key()]="image://art/badge/"+tag;
            updated.insert(it.key());
        }
        m_clips.refreshLogos(updated);
        m_shots.refreshLogos(updated);
    });
    const auto folder=QDir(m_directory).filePath("cache/game-icons");
    task->setFuture(QtConcurrent::run([folder,paths=std::move(paths),cached] {
        Images icons;
        const QDir cache(folder);
        if (cached) {
            const auto files=cache.entryInfoList({"game-*.png"},QDir::Files|QDir::NoSymLinks,QDir::Time);
            for (const auto& file:files) {
                if (icons.size()>=128) break;
                const auto key=file.completeBaseName().mid(5);
                if (file.size()>65536 || key.isEmpty() || key!=gameKey(key)) continue;
                QImageReader reader(file.filePath(),"png");
                if (!reader.size().isValid() || reader.size().width()>64 || reader.size().height()>64) continue;
                const auto icon=reader.read();
                if (!icon.isNull()) icons[key]=icon;
            }
        }
        QSet<QString> missing;
        for (auto it=paths.cbegin();it!=paths.cend();++it)
            if (it.value().isEmpty() && !icons.contains(it.key())) missing.insert(it.key());
        const auto found=gameIconSources(missing);
        for (auto it=paths.cbegin();it!=paths.cend();++it) {
            if (icons.contains(it.key())) continue;
            const auto image=executableIcon(it.value().isEmpty()?found.value(it.key()):it.value());
            if (image.isNull()) continue;
            icons[it.key()]=image;
            // Keep an icon for future sessions, never the path of a detected game.
            if (it.key().size()>100 || !cache.mkpath(".")) continue;
            QSaveFile out(cache.filePath("game-"+it.key()+".png"));
            if (out.open(QIODevice::WriteOnly) && image.save(&out,"PNG")) out.commit();
        }
        return icons;
    }));
}
void Studio::chooseGameLogo(const QString& game,bool reset) {
    if (!reset && m_isolated) return;
    const auto path=reset?QString():QFileDialog::getOpenFileName(nullptr,trText("Choisir l’icône du jeu"),{},
        trText("Images et programmes (*.png *.jpg *.jpeg *.ico *.exe);;Images (*.png *.jpg *.jpeg *.ico);;Programmes (*.exe)"));
    if (!reset && path.isEmpty()) return;
    if (!setGameLogo(game,path))
        toast(trText("Icône inchangée"),reset?trText("Impossible de retirer l’icône personnelle."):trText("Choisissez une image PNG, JPG, ICO ou un programme local avec une icône."),"warn");
}
bool Studio::setGameLogo(const QString& game,const QString& path) {
    const auto key=gameKey(game);
    if (key.isEmpty() || key.size()>100) return false;
    const QDir folder(QDir(m_directory).filePath("game-icons"));
    const auto file=folder.filePath("user-"+key+".png");
    if (QFileInfo(folder.path()).isSymLink() || QFileInfo(file).isSymLink()) return false;
    if (path.isEmpty()) {
        if (!m_index.userLogos.contains(key) || (QFileInfo::exists(file) && !QFile::remove(file))) return false;
        m_index.userLogos.remove(key);
        m_checkedGames.remove(key);
    } else {
        const QFileInfo src(path);
        if (!src.isFile() || !src.isReadable() || !src.size()) return false;
        const auto suffix=src.suffix().toLower();
        QImage icon;
        if (suffix=="exe") icon=executableIcon(path);
        else if (QStringList{"png","jpg","jpeg","ico"}.contains(suffix) && src.size()<=16*1024*1024) {
            QFile input(path);
            if (!input.open(QIODevice::ReadOnly)) return false;
            QImageReader reader(&input,suffix=="jpg"?"jpeg":suffix.toLatin1());
            reader.setAutoDetectImageFormat(false);
            reader.setAutoTransform(true);
            const auto size=reader.size();
            if (size.isEmpty() || size.width()>8192 || size.height()>8192 || qint64(size.width())*size.height()>16777216) return false;
            if (size.width()>96 || size.height()>96) reader.setScaledSize(size.scaled(96,96,Qt::KeepAspectRatio));
            icon=reader.read();
        }
        if (icon.isNull() || !folder.mkpath(".")) return false;
        QSaveFile out(file);
        if (!out.open(QIODevice::WriteOnly) || !icon.save(&out,"PNG") || !out.commit()) return false;
        auto url=QUrl::fromLocalFile(file);
        url.setQuery("v="+QString::number(++m_logoVersion));
        m_index.userLogos[key]=url.toString();
    }
    m_clips.refreshLogos({key});
    m_shots.refreshLogos({key});
    if (path.isEmpty()) matchLibraryGames();
    return true;
}
void Studio::syncConfig() {
    const bool languageChanged=englishUi()!=(m_config.language=="en");
    if (languageChanged) UiLanguage::instance().select(m_config.language=="en");
    m_options=m_config.toJson().toVariantMap();
    m_options.insert("updateMode",m_config.updateMode());
    const auto profiles=m_options.value("profiles").toList();
    for (const auto& p:profiles) if (p.toMap().value("id").toString()==m_config.activeProfileId) {m_profile=p.toMap(); break;}
    emit configChanged();
    if (languageChanged && rootObject()) {
        engine()->retranslate();
        m_clips.retranslate();
        m_shots.retranslate();
        if (m_prefs) {
            emit m_prefs->colorsChanged();
            m_prefs->scan();
        }
        updateCapture();
        refreshTray();
        emit diskChanged();
    }
}
void Studio::updatePalette() {
    const auto colors=themeFromSettings(m_config.theme);
    setColor(colors.background);
    emit paletteChanged();
}
void Studio::revertConfig() {
    m_config=m_saved;
    updatePalette();
    syncConfig();
    emit m_prefs->colorsChanged();
    emit m_prefs->changed();
}
bool Studio::saveConfig(bool announce) {
    for (auto& profile:m_config.profiles) profile.gameName=profile.gameName.trimmed();
    const auto issues=m_config.validationErrors();
    if (!issues.isEmpty()) { toast(trText("Réglages à corriger"),issues.first(),"warn"); return false; }
    if (!m_error.isEmpty() && QFile::exists(m_store.filePath())) {
        toast(trText("Réglages non enregistrés"),trText("Le fichier d’origine est illisible. Il a été préservé."),"warn"); return false;
    }
    const auto previous=m_saved;
    const bool folder=previous.libraryPath!=m_config.libraryPath;
    if (folder && (m_filesBusy || m_work->running() || m_shotPending || m_binTimer.isActive())) {
        toast(trText("Changement de dossier en attente"),trText("Une opération sur les fichiers est en cours."),"warn"); return false;
    }
    QString error;
    if (folder && !QDir().mkpath(m_config.libraryPath)) {
        toast(trText("Dossier inaccessible"),QDir::toNativeSeparators(m_config.libraryPath),"warn"); return false;
    }
    if (!m_store.save(m_config,error)) { toast(trText("Réglages non enregistrés"),error,"warn"); return false; }
    m_saved=m_config; m_error.clear(); m_firstLaunch=false;
    declareGames(m_saved.replayGames); prepareLogos();
    if (folder) {
        m_replay.setDirectory(m_saved.libraryPath);
        m_wantedClips.clear(); m_wantedShots.clear(); m_clips.resetFilters(); m_shots.resetFilters();
        refresh();
    }
    m_auto.setMode(m_saved.autoReplay);
    if (m_autoReady && m_saved.autoReplay=="games" && !m_saved.replayGames.isEmpty()) {
        if (!m_watchGames.isActive()) m_watchGames.start();
    } else m_watchGames.stop();
    refreshTray();
    if (previous.theme!=m_saved.theme) {
        applyShellPalette(themeFromSettings(m_saved.theme));
        setIcon(appIcon()); QApplication::setWindowIcon(appIcon());
        if (m_tray) m_tray->setIcon(icon());
        if (!m_isolated) {
            m_themeIcon=writeThemeIcon(m_directory);
            if (!m_programs.isEmpty() && m_saved.startMenuShortcut) setShortcutIcon(startMenuShortcut(m_programs),m_themeIcon);
        }
    }
    if (m_saved.startMenuShortcut!=previous.startMenuShortcut && !m_programs.isEmpty() &&
        !setStartMenuShortcut(m_programs,QCoreApplication::applicationFilePath(),m_saved.startMenuShortcut,error,m_themeIcon))
        toast(trText("Menu Démarrer inchangé"),error,"warn");
    if (m_saved.launchAtLogin!=previous.launchAtLogin && !m_loginLocation.isEmpty() &&
        !setLoginStart(m_loginLocation,QCoreApplication::applicationFilePath(),m_saved.launchAtLogin,error))
        toast(trText("Lancement avec la session inchangé"),error,"warn");
    if (previous.updateMode()!=m_saved.updateMode()) updatePolicyChanged();
    if (announce) toast(trText("Réglages enregistrés"),trText("Ils s’appliquent aux prochains clips."),"ok");
    if (m_armed) bindShortcuts();
    syncConfig(); updateCapture();
    return true;
}
void Studio::manageStartMenu(const QString& programs) {
    if (m_isolated) return;
    m_programs=programs;
    if (programs.isEmpty() || m_firstLaunch || !m_saved.startMenuShortcut) return;
    m_themeIcon=writeThemeIcon(m_directory);
    QString error;
    if (!startMenuShortcutWorks(programs))
        setStartMenuShortcut(programs,QCoreApplication::applicationFilePath(),true,error,m_themeIcon);
    else if (QFileInfo(QFileInfo(startMenuShortcut(programs)).symLinkTarget())==QFileInfo(QCoreApplication::applicationFilePath()))
        setShortcutIcon(startMenuShortcut(programs),m_themeIcon);
}
void Studio::manageLoginStart(const QString& location) {
    if (m_isolated) return;
    m_loginLocation=location; QString error;
    if (!location.isEmpty() && m_saved.launchAtLogin && !m_firstLaunch && !loginStartWorks(location))
        setLoginStart(location,QCoreApplication::applicationFilePath(),true,error);
}
void Studio::armShortcuts() {
    if (m_isolated) return;
    m_armed=true;
    bindShortcuts(); updateCapture();
}
void Studio::editingShortcut(bool editing) {
    if (m_keyEditing==editing) return;
    m_keyEditing=editing;
    bindShortcuts();
}
void Studio::bindShortcuts(bool retry) {
    if (!m_armed || m_stopping) return;
    if (!retry) {
        // Release all keys first so two bindings can exchange their keys.
        m_saveKey.unbind(); m_shotKey.unbind(); m_zoneKey.unbind(); m_markKey.unbind(); m_recordKey.unbind();
    }
    if (m_keyEditing) return;
    const auto previous=m_prefs->keyConflicts();
    const bool retryZone=retry && previous.count(QString())==previous.size();
    QStringList unavailable;
    QString singleTitle,singleReason;
    auto bind=[&](Preferences::KeyAction action,GlobalHotkey& key,const QString& text,const QString& name){
        if (retry && previous.at(action).isEmpty() && !(retryZone && action==Preferences::RegionKey)) return;
        QString error;
        const bool ok=key.bind(QKeySequence::fromString(text,QKeySequence::PortableText),error);
        m_prefs->setKeyConflict(action,ok?QString():text);
        if (!ok) {
            singleTitle=name;
            const auto shortcut=text=="Print"?trText("Impr. écran"):text;
            singleReason=shortcut+"   ·   "+error;
            unavailable<<shortcut;
        }
    };
    bind(Preferences::RecordKey,m_recordKey,m_saved.recordHotkey,trText("Raccourci d’enregistrement indisponible"));
    bind(Preferences::MarkKey,m_markKey,m_saved.bookmarkHotkey,trText("Raccourci de signet indisponible"));
    bind(Preferences::ShotKey,m_shotKey,m_saved.screenshotHotkey,trText("Raccourci de capture indisponible"));
    bind(Preferences::RegionKey,m_zoneKey,m_saved.regionHotkey,trText("Capture de zone indisponible"));
    const auto replay=m_saved.activeProfile()->replay.hotkey;
    if (m_replay.replaying() || (!replay.isEmpty() && previous.at(Preferences::ReplayKey)==replay)) {
        bind(Preferences::ReplayKey,m_saveKey,replay,trText("Raccourci de replay indisponible"));
        // A retry can check a previously refused key without starting replay
        // or holding that key when the buffer is off.
        if (!m_replay.replaying()) m_saveKey.unbind();
    } else {
        m_prefs->setKeyConflict(Preferences::ReplayKey,{});
    }
    if (unavailable.isEmpty()) {
        if (retry) toast(retryZone?trText("Raccourci de zone disponible"):trText("Raccourcis disponibles"),{},"ok");
    } else if (retry || previous!=m_prefs->keyConflicts()) {
        const auto title=unavailable.size()==1?singleTitle:trText("%1 raccourcis indisponibles").arg(unavailable.size());
        toast(title,unavailable.size()==1?singleReason:unavailable.join("   ·   "),"warn",trText("Raccourcis"),[this]{emit navigate(6,2);});
    }
}
}
