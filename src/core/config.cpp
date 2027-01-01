#include "config.h"
#include "core/i18n.h"
#include "variant.h"
#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>
#include <cmath>

namespace clipsapp {
QString newId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
QString sourceKindKey(SourceKind kind) {
    switch (kind) {
    case SourceKind::Microphone: return "microphone";
    case SourceKind::Application: return "application";
    case SourceKind::Output: return "output";
    case SourceKind::ApplicationMix: return "applicationMix";
    }
    return {};
}
QString sourceKindLabel(SourceKind kind) {
    switch (kind) {
    case SourceKind::Microphone: return QStringLiteral("Microphone");
    case SourceKind::Application: return QStringLiteral("Application");
    case SourceKind::Output: return trText("Sortie audio");
    case SourceKind::ApplicationMix: return trText("Applications sauf exclusions");
    }
    return {};
}
AppConfig AppConfig::defaults() {
    AppConfig config;
    const QString movies = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    config.libraryPath = QDir(movies.isEmpty() ? QDir::homePath() : movies).filePath(appName());
    if (labBuild()) { config.checkUpdates = false; config.startMenuShortcut = false; }
    RecordingProfile profile;
    profile.id = newId();
    profile.name = trText("Principal");
    for (const auto kind : {SourceKind::Microphone, SourceKind::ApplicationMix, SourceKind::Application}) {
        const auto name = kind == SourceKind::Microphone ? trText("Micro") : kind == SourceKind::ApplicationMix ? trText("Jeu") : QStringLiteral("Discord");
        AudioTrack track {newId(), name};
        profile.tracks.append(track);
        AudioSource source;
        source.id = newId(); source.name = name; source.trackId = track.id;
        source.kind = kind;
        source.enabled = source.kind == SourceKind::Microphone;
        if (kind == SourceKind::ApplicationMix) {
            source.enabled = true;
            source.targetId = "@applications"; source.targetLabel = trText("Toutes les applications sauf exclusions");
        }
        if (source.kind == SourceKind::Microphone) {
            source.targetId = "@default";
            source.targetLabel = trText("Microphone par défaut");
        }
        profile.sources.append(source);
    }
    config.activeProfileId = profile.id;
    config.profiles.append(profile);
    return config;
}
RecordingProfile* AppConfig::activeProfile() {
    for (auto& profile : profiles) if (profile.id == activeProfileId) return &profile;
    return nullptr;
}
const RecordingProfile* AppConfig::activeProfile() const {
    for (const auto& profile : profiles) if (profile.id == activeProfileId) return &profile;
    return nullptr;
}
namespace {
double bufferMiB(const RecordingProfile& profile, double videoMbps) {
    QSet<QString> activeTracks;
    for (const auto& source : profile.sources) if (source.enabled) activeTracks.insert(source.trackId);
    const double bitrate = videoMbps * 1000000.0 + activeTracks.size() * 192000.0;
    return bitrate * profile.replay.durationSeconds / 8.0 / 1048576.0;
}
}
int presetBitrate(const QString& preset, int width, int height, int fps, const QString& codec) {
    const double base = preset == QLatin1String("light") ? 10 : preset == QLatin1String("high") ? 35 : 20;
    double value = base * std::pow(double(width) * height / (1920.0 * 1080), 0.75) * std::pow(fps / 60.0, 0.7);
    if (codec == QLatin1String("hevc")) value *= 0.7;
    // Round figures: to the unit below 20 Mbit/s, to five above.
    return std::clamp(int(value < 20 ? std::round(value) : std::round(value / 5) * 5), 5, 300);
}
void applyQualityPreset(VideoSettings& video) {
    if (video.preset.isEmpty()) return;
    video.rateControl = QStringLiteral("bitrate"); video.bitrateMbps = presetBitrate(video.preset, video.width, video.height, video.fps, video.codec);
}
double estimatedBufferMiB(const RecordingProfile& profile) { return bufferMiB(profile, profile.video.bitrateMbps); }
BufferRange usualBufferMiB(const RecordingProfile& profile) {
    const auto& video = profile.video; const double ceiling = estimatedBufferMiB(profile);
    if (video.rateControl != "quality") return {ceiling, ceiling};
    // Measured at level 20 in 1440p at 60 FPS: 56 Mbit/s on a calm game, 91 on a busy one, and
    // twice as much every 5.5 levels down. Other sizes follow the three-quarter power of the
    // number of pixels per second, the usual rule for video. An order of magnitude, not a promise.
    const double scale = std::pow(double(video.width) * video.height * video.fps / (2560.0 * 1440 * 60), 0.75) * std::pow(2.0, (20 - video.quality) / 5.5);
    return {std::min(ceiling, bufferMiB(profile, 56 * scale)), std::min(ceiling, bufferMiB(profile, 91 * scale))};
}
QString replayDiskFolder(const ReplaySettings& replay) {
    return replay.diskFolder.isEmpty() ? QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("Buffer du replay")) : replay.diskFolder;
}
bool suggestsDiskBuffer(const RecordingProfile& profile, qint64 physicalMemoryBytes) {
    return physicalMemoryBytes > 0 && usualBufferMiB(profile).high * 1048576.0 > std::min(diskBufferMemoryShare * double(physicalMemoryBytes), diskBufferMemoryCeilingMiB * 1048576.0);
}
static bool regionConflict(const AppConfig& config) {
    if (config.regionHotkey.isEmpty()) return false;
    const auto same = [&](const QString& other) { return !other.compare(config.regionHotkey, Qt::CaseInsensitive); };
    if (same(config.screenshotHotkey) || same(config.bookmarkHotkey) || same(config.recordHotkey)) return true;
    for (const auto& p : config.profiles) if (same(p.replay.hotkey)) return true;
    return false;
}
int PadButtons::supported(const QString& model) {
    if (model=="xbox") return commonMask;
    if (model=="steam") return commonMask|steamMask;
    if (model=="ps") return commonMask|sonyMask;
    if (model=="ds4") return commonMask|(sonyMask & ~(1<<20)); // no DualSense mic button
    return 0;
}
bool PadButtons::validId(const QString& id) {
    static const QRegularExpression format(QStringLiteral("^(?:ps|ds4|xbox|steam)(?::[a-z0-9-]{1,64})?$"));
    return format.match(id).hasMatch();
}
bool AppConfig::attachPad(const QString& id) {
    // A profile prepared offline belongs to the first matching controller.
    // Convert it once instead of also applying it to every identical model.
    const auto model=id.section(':',0,0);
    if (model==id || !padBindings.contains(model) || padBindings.contains(id) || !PadButtons::validId(id)) return false;
    const auto buttons=padBindings.take(model);
    padBindings.insert(id,buttons);
    if (preferredPad==model) preferredPad=id;
    return true;
}
PadButtons resolvePad(const QString& id,const PadBindings& bindings,PadButtons legacy) {
    const auto model=id.section(':',0,0);
    const auto allowed=PadButtons::supported(model);
    if (!allowed) return {};
    for (const auto& key:{id,model}) {
        const auto it=bindings.constFind(key);
        if (it!=bindings.cend()) return *it;
    }
    // Only the old shared format needs inference. If one binding identifies
    // its hardware (e.g. L5 + R5), keep its companion View on that family too.
    const auto specific=(legacy.replay|legacy.screenshot)&~PadButtons::commonMask;
    if (specific && !(specific&allowed)) return {};
    const auto compatible=[allowed](int mask){return (mask&~allowed) ? 0 : mask;};
    return {compatible(legacy.replay),compatible(legacy.screenshot)};
}
QStringList AppConfig::validationErrors() const {
    QStringList errors;
    if (libraryPath.trimmed().isEmpty() || !QDir::isAbsolutePath(libraryPath)) errors << trText("Choisissez un dossier de clips avec un chemin absolu.");
    if (!QStringList{"off", "launch", "games"}.contains(autoReplay)) errors << trText("Mode de replay automatique inconnu.");
    if (replayGames.size() > 64) errors << trText("Le replay automatique suit 64 jeux au plus.");
    if (gameMixes.size() > 200) errors << trText("Les volumes habituels sont retenus pour 200 jeux au plus.");
    if (screenshotSoundVolume < 0 || screenshotSoundVolume > 100) errors << trText("Le volume du son des screenshots doit être compris entre 0 et 100.");
    if (recordSoundVolume < 0 || recordSoundVolume > 100) errors << trText("Le volume du son de l'enregistrement doit être compris entre 0 et 100.");
    if (regionConflict(*this)) errors << trText("Choisissez une touche distincte pour la capture de zone.");
    const auto validatePad=[&errors](PadButtons keys,int allowed) {
        const auto invalid=[allowed](int buttons) {
            return (buttons&~allowed) || (buttons&3)==3 || (buttons&12)==12 ||
                ((buttons&PadButtons::sonyMask) && (buttons&PadButtons::steamMask));
        };
        if (invalid(keys.screenshot)) errors << trText("Combinaison manette de capture invalide.");
        const int common=keys.screenshot&keys.replay;
        if (common && (common==keys.screenshot || common==keys.replay))
            errors << trText("Les raccourcis manette se chevauchent. Choisissez des touches ou des combinaisons distinctes.");
        if (invalid(keys.replay)) errors << trText("Combinaison de manette invalide.");
    };
    validatePad({replayButtons,screenshotButtons},PadButtons::commonMask|PadButtons::sonyMask|PadButtons::steamMask);
    for (auto it=padBindings.cbegin();it!=padBindings.cend();++it) {
        if (!PadButtons::validId(it.key())) { errors << trText("Identifiant de manette invalide."); break; }
        validatePad(*it,PadButtons::supported(it.key().section(':',0,0)));
    }
    if (!recordHotkey.isEmpty() && recordHotkey.compare(screenshotHotkey, Qt::CaseInsensitive) == 0) errors << trText("Le raccourci de l'enregistrement doit être différent de celui des screenshots.");
    if (!bookmarkHotkey.isEmpty()) {
        bool taken = bookmarkHotkey.compare(screenshotHotkey, Qt::CaseInsensitive) == 0 || bookmarkHotkey.compare(recordHotkey, Qt::CaseInsensitive) == 0;
        for (const auto& profile : profiles) taken |= bookmarkHotkey.compare(profile.replay.hotkey, Qt::CaseInsensitive) == 0;
        if (taken) errors << trText("Le raccourci des signets doit être différent de ceux du replay, des screenshots et de l'enregistrement.");
    }
    if (profiles.isEmpty() || !activeProfile()) errors << trText("Le profil actif est absent.");
    QSet<QString> profileIds;
    for (const auto& profile : profiles) {
        const QString prefix = profile.name + ": ";
        if (profile.id.isEmpty() || profileIds.contains(profile.id)) errors << trText("Identifiant de profil absent ou dupliqué.");
        profileIds.insert(profile.id);
        if (profile.name.trimmed().isEmpty()) errors << trText("Un profil doit avoir un nom.");
        if (!QList<int>{30, 60, 120, 144}.contains(profile.video.fps)) errors << prefix + trText("La fréquence doit être de 30, 60, 120 ou 144 FPS.");
        const auto& v = profile.video;
        if (!((v.width == 1920 && v.height == 1080) || (v.width == 2560 && v.height == 1440) || (v.width == 3840 && v.height == 2160))) errors << prefix + trText("Résolution non prise en charge.");
        if (v.bitrateMbps < 5 || v.bitrateMbps > 300) errors << prefix + trText("Le débit doit être compris entre 5 et 300 Mbit/s.");
        if (v.rateControl != "bitrate" && v.rateControl != "quality") errors << prefix + trText("Mode de débit inconnu.");
        if (v.quality < 10 || v.quality > 30) errors << prefix + trText("Le niveau de qualité doit être compris entre 10 et 30.");
        if (v.effort != "fast" && v.effort != "thorough") errors << prefix + trText("Effort d'encodage inconnu.");
        if (!QStringList{QString(), "light", "balanced", "high"}.contains(v.preset)) errors << prefix + trText("Préréglage de qualité inconnu.");
        if (v.codec != "h264" && v.codec != "hevc") errors << prefix + trText("Codec inconnu.");
        if (!QStringList{"auto", "nvenc", "amf", "mf", "vaapi"}.contains(v.encoder)) errors << prefix + trText("Encodeur inconnu.");
        if (profile.replay.durationSeconds < 15 || profile.replay.durationSeconds > 600) errors << prefix + trText("La durée doit être comprise entre 15 et 600 secondes.");
        if (profile.replay.memoryLimitMiB < 128 || profile.replay.memoryLimitMiB > 8192) errors << prefix + trText("La limite de mémoire doit être comprise entre 128 et 8192 Mio.");
        if (profile.replay.storage != "memory" && profile.replay.storage != "disk") errors << prefix + trText("Emplacement du buffer inconnu.");
        if (profile.replay.diskLimitMiB < 1024 || profile.replay.diskLimitMiB > 262144) errors << prefix + trText("Le plafond du buffer sur disque doit être compris entre 1 et 256 Gio.");
        if (!profile.replay.diskFolder.isEmpty() && !QDir::isAbsolutePath(profile.replay.diskFolder)) errors << prefix + trText("Choisissez un dossier du buffer avec un chemin absolu.");
        // One key pressed, one thing done: a shortcut that saved a clip and took a screenshot would do both.
        if (!screenshotHotkey.isEmpty() && profile.replay.hotkey.compare(screenshotHotkey, Qt::CaseInsensitive) == 0) errors << prefix + trText("Le raccourci des screenshots doit être différent de celui du replay.");
        if (!recordHotkey.isEmpty() && profile.replay.hotkey.compare(recordHotkey, Qt::CaseInsensitive) == 0) errors << prefix + trText("Le raccourci de l'enregistrement doit être différent de celui du replay.");
        QSet<QString> trackIds;
        for (const auto& track : profile.tracks) {
            if (track.id.isEmpty() || trackIds.contains(track.id) || track.name.trimmed().isEmpty()) errors << prefix + trText("Une piste audio est invalide.");
            trackIds.insert(track.id);
        }
        QSet<QString> sourceIds;
        int automaticSources = 0;
        for (const auto& source : profile.sources) {
            if (source.id.isEmpty() || sourceIds.contains(source.id) || source.name.trimmed().isEmpty()) errors << prefix + trText("Une source audio est invalide.");
            sourceIds.insert(source.id);
            if (!trackIds.contains(source.trackId)) errors << prefix + trText("Une source référence une piste absente.");
            if (source.kind == SourceKind::ApplicationMix && source.enabled) ++automaticSources;
            if (source.excludedApplications.size() > 64) errors << prefix + trText("Une source ne peut pas exclure plus de 64 applications.");
        }
        if (automaticSources > 1) errors << prefix + trText("Utilisez une seule source automatique pour éviter de doubler le son des applications.");
    }
    return errors;
}
QJsonObject AppConfig::toJson() const {
    QJsonArray profileArray;
    for (const auto& p : profiles) {
        QJsonArray tracks, sources;
        for (const auto& t : p.tracks) tracks.append(QJsonObject{{"id", t.id}, {"name", t.name}});
        for (const auto& s : p.sources) {
            auto entry=QJsonObject{{"id", s.id}, {"name", s.name}, {"kind", sourceKindKey(s.kind)}, {"targetId", s.targetId}, {"targetLabel", s.targetLabel}, {"trackId", s.trackId}, {"enabled", s.enabled}, {"excludedApplications", QJsonArray::fromStringList(s.excludedApplications)}, {"excludeSeparateApplications", s.excludeSeparateApplications}};
            if (s.kind==SourceKind::Application && s.excludeFromMix.has_value())
                entry.insert("excludeFromMix",*s.excludeFromMix);
            sources.append(entry);
        }
        profileArray.append(QJsonObject{
            {"id", p.id}, {"name", p.name}, {"gameName", p.gameName}, {"detectGame", p.detectGame},
            {"video", QJsonObject{{"targetId", p.video.targetId}, {"targetLabel", p.video.targetLabel}, {"width", p.video.width}, {"height", p.video.height}, {"fps", p.video.fps}, {"bitrateMbps", p.video.bitrateMbps}, {"rateControl", p.video.rateControl}, {"quality", p.video.quality}, {"effort", p.video.effort}, {"codec", p.video.codec}, {"encoder", p.video.encoder}, {"captureCursor", p.video.captureCursor}, {"preset", p.video.preset}}},
            {"replay", QJsonObject{{"durationSeconds", p.replay.durationSeconds}, {"memoryLimitMiB", p.replay.memoryLimitMiB}, {"hotkey", p.replay.hotkey}, {"storage", p.replay.storage}, {"diskLimitMiB", p.replay.diskLimitMiB}, {"diskFolder", p.replay.diskFolder}, {"keepMemory", p.replay.keepMemory}}},
            {"tracks", tracks}, {"sources", sources}
        });
    }
    const auto levels = [](const TrackMix& mix) { QJsonObject object; for (auto track = mix.cbegin(); track != mix.cend(); ++track) object.insert(track.key(), track.value()); return object; };
    const auto historyOf = [&levels](const QList<TrackMix>& exports) { QJsonArray array; for (const auto& exported : exports) array.append(levels(exported)); return array; };
    QSet<QString> named; for (auto it = gameMixes.cbegin(); it != gameMixes.cend(); ++it) named.insert(it.key());
    for (auto it = gameMixHistory.cbegin(); it != gameMixHistory.cend(); ++it) named.insert(it.key());
    for (auto it = gameMixDeclined.cbegin(); it != gameMixDeclined.cend(); ++it) named.insert(it.key());
    QJsonObject games; for (const auto& game : named) games.insert(game, QJsonObject{{"levels", levels(gameMixes.value(game))}, {"history", historyOf(gameMixHistory.value(game))}, {"declined", levels(gameMixDeclined.value(game))}});
    QJsonObject written{{"mix", QJsonObject{{"levels", levels(defaultMix)}, {"history", historyOf(mixHistory)}, {"declined", levels(mixDeclined)}, {"games", games}}},
            {"screenshots", QJsonObject{{"copyToClipboard", screenshotToClipboard}, {"hotkey", screenshotHotkey}, {"regionHotkey", regionHotkey}, {"sound", screenshotSound}, {"soundId", screenshotSoundId}, {"soundVolume", screenshotSoundVolume}}}, {"recording", QJsonObject{{"hotkey", recordHotkey}, {"sound", recordSound}, {"soundId", recordSoundId}, {"soundVolume", recordSoundVolume}}},
            {"theme", QJsonObject{{"background", theme.background}, {"accent", theme.accent}, {"text", theme.text}, {"windowGradient", theme.windowGradient}, {"windowEnd", theme.windowEnd}, {"accentGradient", theme.accentGradient}, {"accentEnd", theme.accentEnd}, {"angle", theme.angle}}},{"schemaVersion", 1}, {"audioRoutingVersion", 2}, {"libraryPath", libraryPath}, {"activeProfileId", activeProfileId}, {"profiles", profileArray}, {"clipSavedSound", clipSavedSound}, {"clipSavedSoundId", clipSavedSoundId}, {"clipSavedSoundVolume", clipSavedSoundVolume}, {"clipSavedNotification", clipSavedNotification}, {"playbackVolume", playbackVolume}, {"editorLighten", editorLighten}, {"checkUpdates", checkUpdates}, {"closeToTray", closeToTray}, {"trayNoticeShown", trayNoticeShown}, {"startMenuShortcut", startMenuShortcut}, {"startup", QJsonObject{{"atLogin", launchAtLogin}, {"visible", launchVisible}, {"autoReplay", autoReplay}, {"games", QJsonArray::fromStringList(replayGames)}}}, {"discord", QJsonObject{{"limitBytes", discordLimitBytes}, {"codec", discordCodec}, {"autoResize", discordAutoResize}}}, {"compress", QJsonObject{{"level", compressLevel}, {"processor", compressProcessor}}}};
    // The shortcut of the bookmarks, and the way the libraries are shown.
    // Pre-0.8.5 profiles may still carry an obsolete manual game. Only
    // restore an explicit choice made with the new Studio controls.
    written.insert("gameFilingVersion", 2);
    if (checkUpdates && installUpdatesOnExit) written.insert("installUpdatesOnExit",true);
    written.insert("screenshotButtons", screenshotButtons);
    written.insert("motion", motion);
    if (theme.base>=0 && theme.base<=2) {
        auto palette=written["theme"].toObject();
        palette.insert("base",theme.base);
        written.insert("theme",palette);
    }
    written.insert("savedThemes", QJsonArray::fromStringList(savedThemes.mid(0, 4)));
    written.insert("stopSound", stopSound);
    written.insert("permanentDelete",permanentDelete);
    written.insert("language",language);
    written.insert("removeAfterExport",removeAfterExport);
    written.insert("shortcutOrder",QJsonArray::fromStringList(shortcutOrder));
    written.insert("gameOrder",QJsonArray::fromStringList(gameOrder));
    written.insert("soundDefaultsVersion",1);
    written.insert("stopSoundId", stopSoundId);
    written.insert("stopSoundVolume", stopSoundVolume);
    written.insert("replayButtons", replayButtons);
    if (!padBindings.isEmpty()) {
        QJsonObject pads;
        for (auto it=padBindings.cbegin();it!=padBindings.cend();++it)
            pads.insert(it.key(),QJsonObject{{"replay",it->replay},{"screenshot",it->screenshot}});
        written.insert("padBindings",pads);
        if (padBindings.contains(preferredPad)) written.insert("preferredPad",preferredPad);
    }
    written.insert("studioNotification", studioNotification);
    written.insert("bookmarks", QJsonObject{{"hotkey", bookmarkHotkey}});
    written.insert("libraryViews", QJsonObject{{"clips", clipsView}, {"screenshots", screenshotsView}});
    return written;
}
bool AppConfig::fromJson(const QJsonObject& object, AppConfig& result, QString& error) {
    if (object.value("schemaVersion").toInt(-1) != 1) { error = trText("Version du fichier de configuration non prise en charge."); return false; }
    AppConfig candidate;
    candidate.libraryPath = object.value("libraryPath").toString();
    candidate.activeProfileId = object.value("activeProfileId").toString();
    candidate.clipSavedSound = object.value("clipSavedSound").toBool(true); candidate.clipSavedNotification = object.value("clipSavedNotification").toBool(true);
    candidate.clipSavedSoundId = object.value("clipSavedSoundId").toString(QStringLiteral("duo")).left(32); candidate.clipSavedSoundVolume = std::clamp(object.value("clipSavedSoundVolume").toInt(50), 0, 100);
    candidate.editorLighten = object.value("editorLighten").toBool(false);
    candidate.playbackVolume = std::clamp(object.value("playbackVolume").toInt(100), 0, 100); candidate.checkUpdates = object.value("checkUpdates").toBool(true);
    candidate.installUpdatesOnExit=candidate.checkUpdates && object.value("installUpdatesOnExit").toBool(false);
    candidate.closeToTray = object.value("closeToTray").toBool(true); candidate.trayNoticeShown = object.value("trayNoticeShown").toBool(false); candidate.startMenuShortcut = object.value("startMenuShortcut").toBool(false);
    const auto startup = object.value("startup").toObject(); candidate.launchAtLogin = startup.value("atLogin").toBool(false); candidate.launchVisible = startup.value("visible").toBool(false); candidate.autoReplay = startup.value("autoReplay").toString("off");
    for (const auto& game : startup.value("games").toArray()) if (const auto path = QDir::fromNativeSeparators(game.toString().trimmed()); !path.isEmpty() && !candidate.replayGames.contains(path, Qt::CaseInsensitive)) candidate.replayGames.append(path);
    const auto discord = object.value("discord").toObject(); candidate.discordLimitBytes = discord.value("limitBytes").toInteger(20000000); candidate.discordCodec = discord.value("codec").toString("h264"); candidate.discordAutoResize = discord.value("autoResize").toBool(true);
    const auto compress = object.value("compress").toObject(); candidate.compressLevel = std::clamp(compress.value("level").toInt(0), 0, 2); candidate.compressProcessor = compress.value("processor").toBool(false);
    // A level outside what the editor allows is not a setting: the track goes back to its recorded level.
    const auto levels = [](const QJsonValue& value) { TrackMix mix; const auto object = value.toObject(); for (auto track = object.constBegin(); track != object.constEnd(); ++track) { const double level = track.value().toDouble(-1); if (level >= 0 && level <= 2 && !mixKey(track.key()).isEmpty()) mix.insert(mixKey(track.key()), level); } return mix; };
    const auto mix = object.value("mix").toObject(); candidate.defaultMix = levels(mix.value("levels")); candidate.mixDeclined = levels(mix.value("declined"));
    for (const auto& exported : mix.value("history").toArray()) rememberExport(candidate.mixHistory, levels(exported));
    const auto games = mix.value("games").toObject();
    for (auto game = games.constBegin(); game != games.constEnd() && candidate.gameMixes.size() < 200; ++game) {
        const auto name = game.key().trimmed().left(80); if (name.isEmpty()) continue; const auto entry = game.value().toObject();
        if (const auto own = levels(entry.value("levels")); !own.isEmpty()) candidate.gameMixes.insert(name, own);
        if (const auto refused = levels(entry.value("declined")); !refused.isEmpty()) candidate.gameMixDeclined.insert(name, refused);
        QList<TrackMix> exports; for (const auto& exported : entry.value("history").toArray()) rememberExport(exports, levels(exported));
        if (!exports.isEmpty()) candidate.gameMixHistory.insert(name, exports);
    }
    const auto screenshots = object.value("screenshots").toObject();
    candidate.screenshotHotkey = screenshots.value("hotkey").toString(QStringLiteral("Ctrl+Alt+F11")); candidate.screenshotSound = screenshots.value("sound").toBool(true);
    candidate.screenshotSoundId = screenshots.value("soundId").toString(QStringLiteral("shutter")).left(32); candidate.screenshotSoundVolume = std::clamp(screenshots.value("soundVolume").toInt(50), 0, 100);
    if (candidate.discordLimitBytes < 100000 || candidate.discordLimitBytes > 10000000000LL || !QStringList{"h264", "hevc", "av1"}.contains(candidate.discordCodec)) { error = trText("Réglages de partage Discord invalides."); return false; }
    for (const auto& value : object.value("profiles").toArray()) {
        const auto obj = value.toObject();
        RecordingProfile p;
        p.id = obj.value("id").toString(); p.name = obj.value("name").toString();
        if (object.value("gameFilingVersion").toInt() == 2) {
            p.detectGame = obj.value("detectGame").toBool(true);
            p.gameName = obj.value("gameName").toString().trimmed().left(80);
        }
        const auto v = obj.value("video").toObject();
        p.video.targetId = v.value("targetId").toString(); p.video.targetLabel = v.value("targetLabel").toString();
        p.video.width = v.value("width").toInt(1920); p.video.height = v.value("height").toInt(1080);
        p.video.fps = v.value("fps").toInt(60); p.video.bitrateMbps = v.value("bitrateMbps").toInt(25);
        p.video.rateControl = v.value("rateControl").toString("bitrate"); p.video.quality = v.value("quality").toInt(20); p.video.effort = v.value("effort").toString("fast");
        p.video.codec = v.value("codec").toString("h264"); p.video.encoder = v.value("encoder").toString("auto");
        // Intel Quick Sync was offered once and never worked: a profile that chose it goes back to the automatic choice.
        if (p.video.encoder == QLatin1String("qsv")) p.video.encoder = QStringLiteral("auto");
        p.video.captureCursor = v.value("captureCursor").toBool(false);
        if (v.contains("preset")) p.video.preset = v.value("preset").toString();
        else {
            // Before 0.8.5, four fixed qualities: each becomes the preset that replaced it, at the same size and
            // frequency; the highest one, whose clips were far too heavy, becomes « Haut ». Anything else was set by hand.
            const auto& w = p.video; const bool target = w.rateControl == QLatin1String("bitrate");
            if (w.width == 1920 && w.fps == 30 && target && w.bitrateMbps == 12) p.video.preset = QStringLiteral("light");
            else if (w.width == 1920 && w.fps == 60 && target && w.bitrateMbps == 25) p.video.preset = QStringLiteral("balanced");
            else if (w.width == 2560 && w.fps == 60 && ((target && w.bitrateMbps == 50) || (!target && w.bitrateMbps == 200 && w.quality == 14))) p.video.preset = QStringLiteral("high");
            else p.video.preset.clear();
        }
        // A preset decides its bitrate, whatever the file says: it follows the formula of this version.
        applyQualityPreset(p.video);
        const auto r = obj.value("replay").toObject();
        p.replay.durationSeconds = r.value("durationSeconds").toInt(60); p.replay.memoryLimitMiB = r.value("memoryLimitMiB").toInt(512); p.replay.hotkey = r.value("hotkey").toString("Ctrl+Alt+F10");
        p.replay.storage = r.value("storage").toString("memory"); p.replay.diskLimitMiB = r.value("diskLimitMiB").toInt(16384);
        p.replay.diskFolder = QDir::fromNativeSeparators(r.value("diskFolder").toString().trimmed()); p.replay.keepMemory = r.value("keepMemory").toBool(false);
        for (const auto& track : obj.value("tracks").toArray()) {
            const auto t = track.toObject(); p.tracks.append({t.value("id").toString(), t.value("name").toString()});
        }
        for (const auto& source : obj.value("sources").toArray()) {
            const auto s = source.toObject(); AudioSource a;
            a.id = s.value("id").toString(); a.name = s.value("name").toString();
            const QString kind = s.value("kind").toString();
            if (kind == "microphone") a.kind = SourceKind::Microphone;
            else if (kind == "application") a.kind = SourceKind::Application;
            else if (kind == "output") a.kind = SourceKind::Output;
            else if (kind == "applicationMix") a.kind = SourceKind::ApplicationMix;
            else { error = trText("Type de source audio inconnu."); return false; }
            a.targetId = s.value("targetId").toString(); a.targetLabel = s.value("targetLabel").toString(); a.trackId = s.value("trackId").toString();
            a.enabled = s.value("enabled").toBool(true);
            for (const auto& excluded : s.value("excludedApplications").toArray()) a.excludedApplications.append(excluded.toString());
            a.excludeSeparateApplications = s.value("excludeSeparateApplications").toBool(true);
            if (a.kind==SourceKind::Application && s.value("excludeFromMix").isBool())
                a.excludeFromMix=s.value("excludeFromMix").toBool();
            if (object.value("audioRoutingVersion").toInt(1) < 2 && a.kind == SourceKind::Application && a.name == QStringLiteral("Jeu")) {
                a.kind = SourceKind::ApplicationMix; a.targetId = "@applications";
                a.targetLabel = QStringLiteral("Toutes les applications sauf exclusions"); a.enabled = true;
            }
            p.sources.append(a);
        }
        candidate.profiles.append(p);
    }
    // A file written before screenshots existed may use their default for the replay: they take another.
    if (!screenshots.contains("hotkey")) for (const auto& p : candidate.profiles) if (p.replay.hotkey.compare(candidate.screenshotHotkey, Qt::CaseInsensitive) == 0) candidate.screenshotHotkey = QStringLiteral("Ctrl+Alt+F12");
    // A color that is not one is the default theme's, rather than a file that cannot be read.
    const auto theme = object.value("theme").toObject(); static const QRegularExpression hex(QStringLiteral("^#[0-9A-Fa-f]{6}$"));
    const auto color = [&theme](const char* key) { const auto value = theme.value(QLatin1String(key)).toString().trimmed(); return hex.match(value).hasMatch() ? value.toUpper() : QString(); };
    candidate.theme.background = color("background"); candidate.theme.accent = color("accent"); candidate.theme.text = color("text");
    candidate.theme.windowEnd = color("windowEnd"); candidate.theme.accentEnd = color("accentEnd");
    candidate.theme.windowGradient = theme.value("windowGradient").toBool(false) && !candidate.theme.windowEnd.isEmpty();
    candidate.theme.accentGradient = theme.value("accentGradient").toBool(false) && !candidate.theme.accentEnd.isEmpty();
    candidate.theme.angle = ((theme.value("angle").toInt(135) % 360) + 360) % 360;
    const auto base=theme.value("base").toInt(-1);
    if (base>=0 && base<=2) candidate.theme.base=base;
    // The same for the recording, which came later still: it takes the first of its keys that is free.
    const auto recording = object.value("recording").toObject();
    candidate.recordHotkey = recording.value("hotkey").toString(QStringLiteral("Ctrl+Alt+F9"));
    // Before it had its own sound, a recording followed the sound of the clips, at their level.
    candidate.recordSound = recording.value("sound").toBool(candidate.clipSavedSound); candidate.recordSoundId = recording.value("soundId").toString(QStringLiteral("beep")).left(32);
    candidate.recordSoundVolume = std::clamp(recording.value("soundVolume").toInt(candidate.clipSavedSoundVolume), 0, 100);
    if (!recording.contains("hotkey")) for (const auto& key : {QStringLiteral("Ctrl+Alt+F9"), QStringLiteral("Ctrl+Alt+F8"), QStringLiteral("Ctrl+Alt+F7")}) {
        bool taken = key.compare(candidate.screenshotHotkey, Qt::CaseInsensitive) == 0;
        for (const auto& p : candidate.profiles) taken |= key.compare(p.replay.hotkey, Qt::CaseInsensitive) == 0;
        if (!taken) { candidate.recordHotkey = key; break; }
    }
    // The bookmarks came last: their shortcut takes the first of its keys that is free.
    const auto views = object.value("libraryViews").toObject(); const auto viewOf = [&views](const char* name) { return views.value(QLatin1String(name)).toString() == QLatin1String("list") ? QStringLiteral("list") : QStringLiteral("grid"); };
    candidate.clipsView = viewOf("clips"); candidate.screenshotsView = viewOf("screenshots");
    const auto bookmarks = object.value("bookmarks").toObject(); candidate.bookmarkHotkey = bookmarks.value("hotkey").toString(QStringLiteral("Ctrl+Alt+F8"));
    if (!bookmarks.contains("hotkey")) for (const auto& key : {QStringLiteral("Ctrl+Alt+F8"), QStringLiteral("Ctrl+Alt+F7"), QStringLiteral("Ctrl+Alt+F6"), QString()}) {
        bool taken = !key.isEmpty() && (key.compare(candidate.screenshotHotkey, Qt::CaseInsensitive) == 0 || key.compare(candidate.recordHotkey, Qt::CaseInsensitive) == 0);
        for (const auto& p : candidate.profiles) taken |= !key.isEmpty() && key.compare(p.replay.hotkey, Qt::CaseInsensitive) == 0;
        if (!taken) { candidate.bookmarkHotkey = key; break; }
    }
    candidate.screenshotToClipboard = screenshots.value("copyToClipboard").toBool(true);
    candidate.permanentDelete = object.value("permanentDelete").toBool(false);
    candidate.language=object.value("language").toString()=="en" ? "en" : "fr";
    candidate.removeAfterExport=object.value("removeAfterExport").toBool(false);
    const auto order=[&](const char* key) {
        QStringList result;
        for (const auto& item:object.value(key).toArray())
            if (const auto name=item.toString(); !name.isEmpty() && name.size()<=256) result.append(name);
        result.removeDuplicates();
        return result;
    };
    candidate.shortcutOrder=order("shortcutOrder");
    candidate.gameOrder=order("gameOrder");
    candidate.regionHotkey = screenshots.value("regionHotkey").toString(QStringLiteral("Print"));
    if (!screenshots.contains("regionHotkey") && regionConflict(candidate)) candidate.regionHotkey.clear();
    candidate.screenshotButtons = object.value("screenshotButtons").toInt();
    candidate.motion = std::clamp(object.value("motion").toInt(), 0, 3);
    for (const auto& code : object.value("savedThemes").toArray()) {
        if (candidate.savedThemes.size() == 4) break;
        candidate.savedThemes << code.toString().left(160);
    }
    candidate.stopSound = object.value("stopSound").toBool(candidate.recordSound);
    candidate.stopSoundId = object.value("stopSoundId").toString("Fin");
    candidate.stopSoundVolume = std::clamp(object.value("stopSoundVolume").toInt(candidate.recordSoundVolume), 0, 100);
    // Apply the V1 set once, even to a customized pre-V1 profile. Keep
    // mute switches and levels. Subsequent choices (including classics)
    // round-trip unchanged as soon as the settings are saved.
    if (object.value("soundDefaultsVersion").toInt()<1) {
        const AppConfig defaults;
        candidate.clipSavedSoundId=defaults.clipSavedSoundId;
        candidate.screenshotSoundId=defaults.screenshotSoundId;
        candidate.recordSoundId=defaults.recordSoundId;
        candidate.stopSoundId=defaults.stopSoundId;
    }
    candidate.replayButtons = object.value("replayButtons").toInt();
    const auto pads=object.value("padBindings").toObject();
    for (auto it=pads.begin();it!=pads.end();++it) {
        const auto buttons=it.value().toObject();
        candidate.padBindings.insert(it.key(),{buttons.value("replay").toInt(-1),buttons.value("screenshot").toInt(-1)});
    }
    const auto preferred=object.value("preferredPad").toString();
    if (candidate.padBindings.contains(preferred)) candidate.preferredPad=preferred;
    candidate.studioNotification = object.value("studioNotification").toBool(true);
    const auto errors = candidate.validationErrors();
    if (!errors.isEmpty()) { error = errors.join('\n'); return false; }
    result = candidate; error.clear(); return true;
}
QStringList applicationExclusions(const AudioSource& source, const RecordingProfile& profile) {
    QStringList result = source.excludedApplications;
    for (const auto& other : profile.sources) {
        if (other.enabled && other.kind==SourceKind::Application && other.id!=source.id &&
            !other.targetId.isEmpty() && other.excludeFromMix.value_or(source.excludeSeparateApplications))
            result.append(other.targetId);
    }
    for (auto& path : result) path = QDir::fromNativeSeparators(path).toCaseFolded();
    result.removeDuplicates(); result.removeAll(QString()); return result;
}
}
