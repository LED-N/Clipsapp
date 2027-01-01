#include "preferences.h"
#include "core/i18n.h"
#include "studio.h"
#include "ui/theme.h"
#include "ui/clip_feedback.h"
#include "platform/windows_monitors.h"
#include "platform/windows_video.h"
#include "platform/windows_audio.h"
#include "core/game_identity.h"
#include "core/track_mix.h"
#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QFileInfo>
#include <QDir>
#include <cmath>
#include <utility>
#include <QJsonArray>
#include <QtEndian>
#include <QtConcurrent/QtConcurrentRun>

namespace clipsapp::quick {
namespace {
SourcePreview::Read previewReader(bool isolated) {
#ifdef Q_OS_WIN
    if (!isolated) return sourceThumbnail;
#else
    Q_UNUSED(isolated);
#endif
    return {};
}
}

SourcePreview::SourcePreview(Art& art,Read read) : m_art(art),m_read(std::move(read)) {
    m_tick.setInterval(200);
    m_tick.setTimerType(Qt::CoarseTimer);
    connect(&m_tick,&QTimer::timeout,this,&SourcePreview::fetch);
    connect(&m_thumbnail,&QFutureWatcher<QImage>::finished,this,[this] {
        const auto request=std::exchange(m_pending,0);
        // Consume even a late result. Do not retain desktop pixels in the
        // watcher after the pane has been left or the game has focus.
        auto completed=m_thumbnail.future();
        auto frame=completed.isCanceled() || !completed.resultCount()?QImage{}:completed.takeResult();
        if (!m_tick.isActive()) return;
        if (request!=m_generation) { fetch(); return; }
        if (frame.isNull()) {
            if (m_art.badges.remove("monitor")) emit changed();
            return;
        }
        // Static screen: leave the URL and the existing Quick texture alone.
        if (m_art.badges.value("monitor")==frame) return;
        m_art.badges["monitor"]=std::move(frame);
        ++m_frame;
        emit changed();
    });
}
void SourcePreview::observe(bool foreground,const QString& target,bool cursor) {
    const bool live=foreground && m_read && !target.isEmpty();
    if (live && m_tick.isActive() && m_target==target && m_cursor==cursor) return;
    ++m_generation;
    m_tick.stop();
    m_target=live?target:QString{};
    m_cursor=cursor;
    if (m_art.badges.remove("monitor")) emit changed();
    if (live) { m_tick.start(); fetch(); }
}
void SourcePreview::fetch() {
    if (m_pending || !m_tick.isActive()) return;
    m_pending=m_generation;
    m_thumbnail.setFuture(QtConcurrent::run([read=m_read,id=m_target,cursor=m_cursor] {
        return read(id,cursor);
    }));
}
QString SourcePreview::source() const {
    return m_art.badges.contains("monitor")?QString("image://art/badge/monitor/%1").arg(m_frame):QString();
}

class Preferences::Monitor {
public:
    QTimer tick;
    bool recording=false;
#ifdef Q_OS_WIN
    QHash<QString,std::shared_ptr<WindowsAudio>> streams;
    QHash<QString,std::shared_ptr<WindowsAudio::Levels>> taps;
    ~Monitor() {
        for (auto& level:taps) level->watching=false;
        // Joining a WASAPI worker (e.g. a missing device) must not block navigation.
        if (!streams.isEmpty()) QThreadPool::globalInstance()->start([old=std::move(streams)]() mutable { old.clear(); });
    }
#endif
};
void Preferences::observeAudio(bool enabled,bool recording) {
#ifdef Q_OS_WIN
    if (!enabled || m_isolated || m_section!=1 || !m_window->isActive() ||
        !m_window->isVisible() || m_window->visibility()==QWindow::Minimized) {
        m_monitor.reset();
        if (!m_levels.isEmpty()) { m_levels.clear(); emit levelsChanged(); }
        return;
    }
    if (!m_monitor) {
        m_monitor=std::make_unique<Monitor>();
        auto& timer=m_monitor->tick;
        connect(&timer,&QTimer::timeout,this,[this] {
            QVariantMap next;
            for (auto it=m_monitor->taps.cbegin();it!=m_monitor->taps.cend();++it) {
                const auto before=m_levels.value(it.key()).toPoint();
                const auto segments=[](float peak,int old) {
                    const auto db=20.*std::log10(std::clamp(peak,.001f,1.f));
                    return std::max({0,old-3,qRound((db+54.)*32/54.)});
                };
                const int left=segments(it.value()->left.exchange(0),before.x());
                const int right=segments(it.value()->right.exchange(0),before.y());
                next.insert(it.key(),QPoint(left,right));
            }
            if (next!=m_levels) { m_levels=std::move(next); emit levelsChanged(); }
        });
        timer.start(50);
    }
    auto& monitor=*m_monitor;
    monitor.recording=recording;
    auto old=std::move(monitor.streams);
    for (auto& level:monitor.taps) level->watching=false;
    monitor.taps.clear();
    const auto& profile=active();
    for (auto src:profile.sources) {
        if (!src.enabled || src.targetId.isEmpty()) continue;
        auto level=WindowsAudio::levels(src.id);
        level->watching=true;
        monitor.taps.insert(src.id,level);
        if (recording) continue;
        if (src.kind==SourceKind::ApplicationMix) src.excludedApplications=applicationExclusions(src,profile);
        if (const auto stream=old.value(src.id)) {
            const auto& prior=stream->source();
            if (prior.kind==src.kind && prior.targetId==src.targetId && prior.excludedApplications==src.excludedApplications) {
                monitor.streams.insert(src.id,old.take(src.id));
                continue;
            }
        }
        try {
            auto stream=std::make_shared<WindowsAudio>(src);
            stream->start(windowsClock100ns(),true);
            monitor.streams.insert(src.id,std::move(stream));
        } catch (const std::exception&) {
            level->watching=false;
        }
    }
    if (!old.isEmpty()) QThreadPool::globalInstance()->start([old=std::move(old)]() mutable { old.clear(); });
#else
    Q_UNUSED(enabled); Q_UNUSED(recording);
#endif
}
Preferences::Preferences(AppConfig& config,Art& art,QQuickWindow* window,bool isolated)
    : QObject(window),m_config(config),m_preview(art,previewReader(isolated)),m_window(window),m_isolated(isolated),m_pad(this) {
    connect(&m_discovery,&QFutureWatcher<SourceCatalog>::finished,this,[this] {
        m_catalog=m_discovery.result(); m_scanned=true;
        emit catalogChanged(); updateScreen();
    });
    connect(this,&Preferences::changed,this,[this] {
        if (m_monitor) observeAudio(true,m_monitor->recording);
    });
    connect(&m_preview,&SourcePreview::changed,this,&Preferences::screenChanged);
    connect(m_window,&QWindow::visibilityChanged,this,[this]{ updateScreen(); updatePad(); });
    connect(m_window,&QWindow::activeChanged,this,[this]{ updateScreen(); updatePad(); });
    connect(&m_pad,&Gamepad::detected,this,[this] {
        const auto id=m_pad.activeId();
        if (!id.isEmpty()) m_selectedPad=id;
        emit padChanged();
    });
    connect(this,&Preferences::changed,this,&Preferences::padChanged);
    connect(&m_pad,&Gamepad::candidate,this,[this](int mask){emit padInput(mask,false);});
    connect(&m_pad,&Gamepad::learned,this,[this](int mask){emit padInput(mask,true);});
}
Preferences::~Preferences() { m_pad.observe(false); }
void Preferences::scan() {
    if (m_discovery.isRunning()) return;
    m_discovery.setFuture(QtConcurrent::run([]{return SourceCatalog::discover();}));
    emit catalogChanged();
}
void Preferences::observe(int section) {
    m_section=section;
    if (section!=1) observeAudio(false,false);
    if (!m_scanned && (section==0 || section==1 || section==5 || section==6)) scan();
    updatePad();
    updateScreen();
}
void Preferences::updatePad() {
    // Switching to a game with the binding dialog still open must neither
    // change the proposed binding nor prevent a previously saved shortcut.
    const bool foreground=m_window->isVisible() && m_window->visibility()!=QWindow::Minimized &&
                          (m_isolated || m_window->isActive());
    const bool observing=foreground && m_section==2 && !m_isolated;
    if (observing!=m_observingPad) {
        m_observingPad=observing;
        m_pad.observe(observing);
    }
    const bool learn=foreground && m_section==2 && m_wantsLearn;
    if (m_pad.learning()!=learn) m_pad.learn(learn);
}
void Preferences::updateScreen() {
    const auto& video=active().video;
    const bool foreground=m_section==0 && !m_choosing && !video.targetId.startsWith("window:") && m_window->isVisible() && m_window->isActive() &&
                          m_window->visibility()!=QWindow::Minimized;
    m_preview.observe(foreground,video.targetId,video.captureCursor);
}
QVariantMap Preferences::devices() const {
    const auto list=[](const QList<SourceTarget>& targets) {
        QVariantList result;
        for (const auto& target : targets) result.append(QVariantMap{{"id",target.id},{"text",target.label}});
        return result;
    };
    return {{"video",list(m_catalog.videoTargets)},{"microphone",list(m_catalog.microphones)},
        {"application",list(m_catalog.applications)},{"running",list(m_catalog.runningApplications)},
        {"output",list(m_catalog.outputs)},{"notes",m_catalog.notes}};
}
QVariantMap Preferences::captureInfo() const {
    const auto& p=active();
    QSet<QString> lanes;
    for (const auto& src:p.sources) if (src.enabled) lanes.insert(src.trackId);
    QVariantList levels;
    for (const auto& track:p.tracks) levels.append(qRound(mixLevel(m_config.defaultMix,track.name)*100));
    const auto minute=qRound(estimatedBufferMiB(p)*1.048576*60/std::max(1,p.replay.durationSeconds));
    const auto usage=qRound(estimatedBufferMiB(p));
    const auto limit=p.replay.storage=="memory"?p.replay.memoryLimitMiB:p.replay.diskLimitMiB;
    return {{"minute",minute},{"usage",usage},{"limit",limit},{"over",usage>limit},{"lanes",lanes.size()},
        {"volume",levels},{"diskFolder",QDir::toNativeSeparators(replayDiskFolder(p.replay))},
        {"folder",QDir::toNativeSeparators(m_config.libraryPath)},{"shots",QDir::toNativeSeparators(screenshotsDirectory(m_config.libraryPath))}};
}
void Preferences::manageProfile(const QString& action,const QString& name) {
    const auto label=name.trimmed().left(70);
    if (action=="switch") {
        for (const auto& p:std::as_const(m_config.profiles)) if (p.id==name) { m_config.activeProfileId=p.id; break; }
    } else if (action=="remove" && m_config.profiles.size()>1) {
        const auto id=m_config.activeProfileId;
        m_config.profiles.removeIf([id](const RecordingProfile& p){return p.id==id;});
        m_config.activeProfileId=m_config.profiles.first().id;
    } else if (!label.isEmpty()) {
        for (const auto& p:std::as_const(m_config.profiles)) if (!p.name.compare(label,Qt::CaseInsensitive) && (action!="rename" || p.id!=m_config.activeProfileId)) {
            emit message(trText("Profil existant"),trText("Ce nom est déjà utilisé."),true); return;
        }
        if (action=="rename") active().name=label;
        else {
            auto profile=action=="new"?AppConfig::defaults().profiles.first():active();
            profile.id=newId(); profile.name=label;
            m_config.profiles.append(profile); m_config.activeProfileId=profile.id;
        }
    }
    emit changed(); updateScreen();
}
void Preferences::chooseFolder(bool buffer) {
    const auto path=buffer?replayDiskFolder(active().replay):m_config.libraryPath;
    const auto folder=QFileDialog::getExistingDirectory(nullptr,buffer?trText("Dossier du tampon"):trText("Bibliothèque locale"),path);
    if (!folder.isEmpty()) set(buffer?"diskFolder":"library",QDir::cleanPath(folder));
}
QString Preferences::locateApplication() {
    return QFileDialog::getOpenFileName(nullptr,trText("Choisir une application"),{},trText("Programmes (*.exe)"));
}
void Preferences::addGame() {
    const auto path=locateApplication();
    if (path.isEmpty()) return;
    if (m_config.replayGames.size()>=64) { emit message(trText("Limite atteinte"),trText("Vous pouvez suivre 64 jeux."),true); return; }
    for (const auto& kept : std::as_const(m_config.replayGames)) if (programKey(kept)==programKey(path)) return;
    m_config.replayGames.append(path);
    emit changed();
}
void Preferences::removeGame(int index) {
    if (index<0 || index>=m_config.replayGames.size()) return;
    m_config.replayGames.removeAt(index); emit changed();
}
void Preferences::set(const QString& key,const QVariant& value) {
    auto& p=active(); auto& v=p.video; auto& r=p.replay;
    QString val=value.toString();
    if (key=="target") {
        v.targetId=val; v.targetLabel.clear();
        for (const auto& t:std::as_const(m_catalog.videoTargets)) if (t.id==val) {v.targetLabel=t.label; break;}
        updateScreen();
    }
    else if (key=="detectGame") p.detectGame=value.toBool();
    else if (key=="gameName") p.gameName=val.left(80);
    else if (key=="cursor") { v.captureCursor=value.toBool(); updateScreen(); }
    else if (key=="resolution") { v.height=value.toInt(); v.width=v.height*16/9; applyQualityPreset(v); }
    else if (key=="fps") { v.fps=value.toInt(); applyQualityPreset(v); }
    else if (key=="preset") { v.preset=val; applyQualityPreset(v); }
    else if (key=="encoder") v.encoder=val;
    else if (key=="codec") { v.codec=val; applyQualityPreset(v); }
    else if (key=="bitrate") { v.bitrateMbps=std::clamp(value.toInt(),5,300); v.preset.clear(); }
    else if (key=="control") { v.rateControl=val; v.preset.clear(); }
    else if (key=="effort") { v.effort=val; v.preset.clear(); }
    else if (key=="quality") { v.quality=std::clamp(value.toInt(),10,30); v.preset.clear(); }
    else if (key=="duration") r.durationSeconds=std::clamp(value.toInt(),15,600);
    else if (key=="storage") { r.storage=val; r.keepMemory=val=="memory"; }
    else if (key=="diskLimit") r.diskLimitMiB=std::clamp(value.toInt(),1024,262144);
    else if (key=="memory") r.memoryLimitMiB=std::clamp(value.toInt(),128,8192);
    else if (key=="diskFolder") r.diskFolder=QDir::fromNativeSeparators(val.trimmed());
    else if (key=="language" && (val=="en" || val=="fr")) m_config.language=val;
    else if (key=="library") m_config.libraryPath=QDir::fromNativeSeparators(val.trimmed());
    else if (key=="motion") { m_config.motion=std::clamp(value.toInt(),0,3); emit colorsChanged(); }
    else if (key=="clipSavedNotification") m_config.clipSavedNotification=value.toBool();
    else if (key=="studioNotification") m_config.studioNotification=value.toBool();
    else if (key=="startMenuShortcut") m_config.startMenuShortcut=value.toBool();
    else if (key=="updateMode") m_config.setUpdateMode(val);
    else if (key=="screenshotToClipboard") m_config.screenshotToClipboard=value.toBool();
    else if (key=="permanentDelete") m_config.permanentDelete=value.toBool();
    else if (key=="closeToTray") m_config.closeToTray=value.toBool();
    else if (key=="launchAtLogin") m_config.launchAtLogin=value.toBool();
    else if (key=="launchVisible") m_config.launchVisible=value.toBool();
    else if (key=="clipSavedSound") m_config.clipSavedSound=value.toBool();
    else if (key=="screenshotSound") m_config.screenshotSound=value.toBool();
    else if (key=="recordSound") m_config.recordSound=value.toBool();
    else if (key=="stopSound") m_config.stopSound=value.toBool();
    else if (key=="editorLighten") m_config.editorLighten=value.toBool();
    else if (key=="discordAutoResize") m_config.discordAutoResize=value.toBool();
    else if (key=="autoReplay") m_config.autoReplay=val;
    else if (key=="clipSavedSoundId") m_config.clipSavedSoundId=val;
    else if (key=="screenshotSoundId") m_config.screenshotSoundId=val;
    else if (key=="recordSoundId") m_config.recordSoundId=val;
    else if (key=="stopSoundId") m_config.stopSoundId=val;
    else if (key=="discordCodec") m_config.discordCodec=val;
    else if (key=="clipSavedSoundVolume") m_config.clipSavedSoundVolume=std::clamp(value.toInt(),0,100);
    else if (key=="screenshotSoundVolume") m_config.screenshotSoundVolume=std::clamp(value.toInt(),0,100);
    else if (key=="recordSoundVolume") m_config.recordSoundVolume=std::clamp(value.toInt(),0,100);
    else if (key=="stopSoundVolume") m_config.stopSoundVolume=std::clamp(value.toInt(),0,100);
    else return;
    emit changed();
}
QVariantList Preferences::themes() const {
    QVariantList list;
    for (const auto& preset:themePresets()) {
        auto theme=themeData(themeSettings(preset.colors));
        theme["name"]=preset.name;
        theme["selected"]=themeCode(themeFromSettings(m_config.theme))==themeCode(preset.colors);
        list.append(theme);
    }
    return list;
}
QVariantList Preferences::favorites() const {
    QVariantList list;
    for (const auto& code:m_config.savedThemes) {
        ThemeColors colors;
        if (!readThemeCode(code.section('|',0,0),colors)) {list.append(QVariantMap{}); continue;}
        auto theme=themeData(themeSettings(colors));
        theme["name"]=code.section('|',1);
        theme["selected"]=themeCode(themeFromSettings(m_config.theme))==themeCode(colors);
        list.append(theme);
    }
    return list;
}
void Preferences::applyTheme(const ThemeSettings& settings) {
    m_config.theme=settings;
    emit colorsChanged(); emit changed();
}
void Preferences::preset(int index) {
    if (index<0 || index>6) return;
    if (index<3) applyTheme(themeSettings(themePresets()[index].colors));
    else if (index-3<m_config.savedThemes.size()) importTheme(m_config.savedThemes[index-3].section('|',0,0));
}
void Preferences::custom(const QString& key,const QVariant& value) {
    auto colors=themeFromSettings(m_config.theme);
    if (key=="angle") colors.angle=value.toInt();
    else if (key=="landscape") {
        colors.windowGradient=value.toBool();
        if (colors.windowGradient && colors.windowEnd==colors.background)
            colors.windowEnd=tk::mix(colors.background,colors.accent,.14);
    } else if (key=="buttons") {
        colors.accentGradient=value.toBool();
        if (colors.accentGradient && colors.accentEnd==colors.accent)
            colors.accentEnd=QColor::fromHsvF(std::fmod(colors.accent.hsvHueF()+1.13,1.),colors.accent.hsvSaturationF(),colors.accent.valueF());
    } else {
        const QColor c(value.toString());
        if (!c.isValid()) { emit message(trText("Couleur invalide"),trText("Utilisez un code hexadécimal à six chiffres."),true); return; }
        if (key=="background") colors.background=c;
        else if (key=="accent") colors.accent=c;
        else if (key=="text") colors.text=c;
        else if (key=="end") colors.windowEnd=c;
        else if (key=="duo") colors.accentEnd=c;
        else return;
    }
    applyTheme(themeSettings(darkTheme(colors)));
}
void Preferences::keepTheme(int slot,const QString& name) {
    auto& saved=m_config.savedThemes;
    if (slot<0) {
        slot=saved.indexOf(QString());
        if (slot<0) slot=saved.size();
    }
    if (slot>=4) { emit message(trText("Quatre thèmes enregistrés"),trText("Ouvrez le menu d’un thème pour le remplacer."),false); return; }
    while (saved.size()<=slot) saved.append(QString());
    const auto label=(name.isEmpty()?saved.value(slot).section('|',1):name).simplified().remove('|').left(14);
    saved[slot]=themeCode(themeFromSettings(m_config.theme))+(label.isEmpty()?QString():"|"+label);
    emit colorsChanged(); emit changed();
}
void Preferences::renameTheme(int slot,const QString& name) {
    auto& saved=m_config.savedThemes;
    const auto label=name.simplified().remove('|').left(14);
    if (slot<0 || slot>=saved.size() || saved[slot].isEmpty() || label.isEmpty()) return;
    saved[slot]=saved[slot].section('|',0,0)+"|"+label;
    emit colorsChanged(); emit changed();
}
void Preferences::copySlot(int slot) {
    const auto code=m_config.savedThemes.value(slot).section('|',0,0);
    if (code.isEmpty()) return;
    QApplication::clipboard()->setText(code);
    emit message(trText("Code du thème copié"),trText("Collez-le dans un message pour le partager."),false);
}
void Preferences::removeTheme(int slot) {
    auto& saved=m_config.savedThemes;
    if (slot<0 || slot>=saved.size()) return;
    saved[slot].clear();
    while (!saved.isEmpty() && saved.last().isEmpty()) saved.removeLast();
    emit colorsChanged(); emit changed();
}
void Preferences::copyTheme() {
    QApplication::clipboard()->setText(themeCode(themeFromSettings(m_config.theme)));
    emit message(trText("Code du thème copié"),trText("Collez-le dans un message pour le partager."),false);
}
bool Preferences::importTheme(const QString& text) {
    ThemeColors colors;
    if (!readThemeCode(text.trimmed(),colors)) { emit message(trText("Code de thème invalide"),trText("Vérifiez que le code est complet."),true); return false; }
    applyTheme(themeSettings(colors));
    return true;
}
QString Preferences::pasted() const { return QApplication::clipboard()->text().left(320); }
QVariantList Preferences::sounds() const {
    QVariantList list;
    for (const auto& item:clipSavedSounds()) list.append(QVariantMap{{"id",item.id},{"text",trText(item.name)}});
    return list;
}
QVariantList Preferences::soundBank(bool classics) const {
    // Construct envelopes on the first opening of the catalogue only. Read
    // the same mono wave that Windows plays, including each cue's release.
    static const auto banks=[] {
        std::array<QVariantList,2> result;
        const QHash<QString,QString> descriptions{
            {"Clip","Verre · double"},{"Capture","Obturateur"},{"Debut","Montée douce"},{"Fin","Note descendante"},
            {"Nacre","Goutte claire"},{"Feutre","Touche amortie"},{"Lueur","Impulsion ronde"},{"Brume","Écho doux"},
            {"duo","Deux notes liées"},{"chime","Trois notes claires"},{"coin","Note brillante"},{"drop","Glissando descendant"},
            {"bubble","Glissando montant"},{"shutter","Double déclic"},{"beep","Tonalité brève"}};
        for (const auto& item : clipSavedSounds()) {
            const auto wav=clipSavedSoundWave(item.id,100);
            if (wav.size()<=44) continue;
            const auto* samples=wav.constData()+44;
            const int count=(wav.size()-44)/2, rate=qFromLittleEndian<quint32>(wav.constData()+24);
            if (rate<=0) continue;
            constexpr int bars=73;
            QVariantList peaks; peaks.reserve(bars);
            for (int j=0;j<bars;++j) {
                int peak=0;
                for (int i=count*j/bars;i<count*(j+1)/bars;++i)
                    peak=std::max(peak,std::abs(int(qFromLittleEndian<qint16>(samples+2*i))));
                peaks.append(std::min(1.,peak/16809.));
            }
            const int bank=QFile::exists(":/sounds/"+item.id+".wav")?0:1;
            result[bank].append(QVariantMap{{"id",item.id},{"name",item.name},{"subtitle",descriptions.value(item.id)},
                {"peaks",peaks},{"duration",qRound(count*1000./rate)}});
        }
        return result;
    }();
    auto list=banks[classics?1:0];
    if (englishUi()) for (auto& row:list) {
        auto item=row.toMap();
        item["name"]=trText(item.value("name").toString());
        item["subtitle"]=trText(item.value("subtitle").toString());
        row=item;
    }
    return list;
}
void Preferences::listen(const QString& id,int volume) {
    if (!m_isolated) playClipSavedSound(id,std::clamp(volume,0,100));
}
}
