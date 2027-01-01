#include "studio.h"
#include "core/i18n.h"
#include <QSystemTrayIcon>
#include <QClipboard>
#include <QDir>
#include <QDrag>
#include <QFileDialog>
#include <QFile>
#include "ui/thumbnail_cache.h"
#include <QGuiApplication>
#include <QMimeData>
#include <QRegularExpression>
#include <algorithm>

namespace clipsapp::quick {
Work::Work(Studio& studio)
    : QAbstractListModel(&studio),s(studio),m_space(this,studio.m_trash),m_share(this),m_export(this),m_web(studio.m_isolated) {
    connect(&m_web,&WebShare::busyChanged,this,&Work::changed);
    connect(this,&Work::ready,this,[this] {
        if (s.m_isolated || s.m_quitting || !s.m_tray || (s.isActive() && s.isVisible() && s.visibility()!=QWindow::Minimized) ||
            !QSystemTrayIcon::isSystemTrayAvailable()) return;
        const auto title=m_cancelled?trText("Opération annulée"):activity()["failed"].toInt()?trText("Traitement à vérifier"):
            m_mode=="share"?trText("Copie prête à partager"):m_mode=="local"?trText("Export terminé"):trText("Compression terminée");
        s.m_trayTimeout.start(8000);
        s.refreshTray();
        s.m_tray->showMessage(title,trText("Ouvrez Clipsapp pour voir le résultat."),QSystemTrayIcon::NoIcon,5000);
    });
    connect(&studio,&Studio::diskChanged,this,&Work::oldCopiesChanged);
    connect(&m_export,&ClipExporter::progress,this,[this](int value){m_progress=value; update();});
    connect(&m_export,&ClipExporter::stageChanged,this,[this](const QString& text){m_stage=text; update();});
    connect(&m_export,&ClipExporter::cancelled,this,[this]{complete(true);});
    connect(&m_export,&ClipExporter::failed,this,[this](const QString& error){m_problem=error; complete(false);});
    connect(&m_export,&ClipExporter::completed,this,[this](const QString& path){
        m_target=path; m_progress=100; m_stage=trText("Fichier créé");
        // The library groups by last modification time, including on rescan.
        QFile output(path);
        if (!m_originalTime.isValid() || !output.open(QIODevice::ReadWrite) ||
            !output.setFileTime(m_originalTime,QFileDevice::FileModificationTime))
            s.notice(trText("Date d’origine indisponible"),trText("Le fichier a été exporté avec la date du jour."),"warn");
        output.close();
        m_exportKey=ThumbnailCache::keyFor(path);
        if (!m_kind) placed(path,m_sources.value(0));
        if (m_kind!=1) learn(m_edit,m_sources.value(0));
        complete(false);
    });
    connect(&m_space,&CompressBatch::changed,this,&Work::update);
    connect(&m_share,&DiscordBatch::changed,this,&Work::update);
    connect(&m_space,&CompressBatch::finished,this,[this](int,int,bool cancelled){complete(cancelled);});
    connect(&m_share,&DiscordBatch::finished,this,[this](int,int,bool cancelled){complete(cancelled);});
    m_space.setReplaceGuard([this](const QString& name){
        return s.m_clips.item(name) && !s.m_index.locked.contains(name) && !samePath(name,s.m_writing);
    });
    m_space.setRelease([this](const QString& name){
        if (s.m_deck->path()==name) s.m_deck->stop(true);
    });
    connect(&m_space,&CompressBatch::replaced,this,[this](const QString& path,const QString& original){
        QString error;
        if (!samePath(path,original)) {
            s.m_index.labels.moveClip(original,path,error);
            s.m_index.move(original,path);
        }
        // A compressed file has the same duration, tracks and framing. Keep the
        // marks and the saved edit tied to the new physical file.
        if (s.m_index.drafts.contains(path)) {
            const QFileInfo target(path);
            s.m_index.drafts[path].identity=QString("%1/%2").arg(target.size()).arg(target.lastModified().toMSecsSinceEpoch());
        }
        if (!s.m_index.saveMarks() || !s.m_index.saveDrafts() || !error.isEmpty())
            s.notice(trText("Métadonnées à vérifier"),error.isEmpty()?trText("Vérifiez les signets et les brouillons."):error,"warn");
    });
}
Work::~Work() {
    disconnect(&m_web,nullptr,this,nullptr);
    disconnect(&m_export,nullptr,this,nullptr);
    disconnect(&m_share,nullptr,this,nullptr);
    disconnect(&m_space,nullptr,this,nullptr);
    cancel();
}
bool Work::running() const { return m_web.busy() || m_share.running() || m_space.busy() || m_export.running(); }
bool Work::uses(const QString& path) const { return m_web.uses(path) || (running() && (m_locked.contains(path) || samePath(m_target,path))); }
bool Work::canStart(const QStringList& paths) {
    if (m_dragging || running()) { s.notice(trText("Traitement en cours"),trText("Attendez sa fin ou annulez-le."),"clock"); return false; }
    if (!s.available(paths)) return false;
    for (const auto& path:paths) {
        const auto* media=s.m_clips.item(path);
        if (!media || s.m_pending.contains(path)) { s.notice(trText("Clip indisponible"),trText("Vérifiez la sélection."),"warn"); return false; }
    }
    return true;
}
void Work::begin(const QString& mode,const QStringList& files) {
    beginResetModel();
    m_mode=mode; m_sources=files;
    m_locked=QSet<QString>(files.cbegin(),files.cend());
    m_progress=0; m_cancelled=false; m_stopping=false; m_rows=0; m_last=-1;
    m_target.clear(); m_problem.clear(); m_stage=trText("Préparation");
    m_stopwatch.start();
    endResetModel();
}
bool Work::store(const QStringList& files,int level,bool processor,int after,bool again) {
    if (level<0 || level>2 || after<0 || after>2 || !canStart(files)) return false;
    auto paths=files;
    paths.removeDuplicates();
    if (after) paths.removeIf([this](const QString& path){return s.m_index.locked.contains(path);});
    if (paths.isEmpty()) { s.notice(trText("Clips protégés"),trText("Choisissez « Garder les originaux » pour créer des copies."),"lock"); return false; }
    CompressOptions options;
    options.settings.level=level; options.settings.processor=processor;
    options.keepBoth=after==0; options.permanent=after==2; options.again=again;
    s.m_config.compressLevel=s.m_saved.compressLevel=level;
    s.m_config.compressProcessor=s.m_saved.compressProcessor=processor;
    s.persist(); s.syncConfig();
    begin("storage",paths);
    m_space.start(paths,options);
    update();
    return true;
}
bool Work::share(const QStringList& files,qint64 limit,const QString& codec,bool resize,bool edited) {
    if (limit<100000 || limit>10000000000LL || !QStringList{"h264","hevc","av1"}.contains(codec) || !canStart(files)) return false;
    auto paths=files;
    paths.removeDuplicates();
    if (edited && (!s.m_deck->ready() || s.m_deck->path()!=files.first() || files.size()!=1 ||
                    s.m_deck->editing()["reducing"].toBool())) {
        s.notice(trText("Montage indisponible"),trText("Attendez la fin de la préparation du clip."),"clock"); return false;
    }
    auto temporary=std::make_shared<QTemporaryDir>(QDir(QDir::tempPath()).filePath("Clipsapp-discord-XXXXXX"));
    if (!temporary->isValid()) { s.notice(trText("Dossier temporaire indisponible"),temporary->errorString(),"warn"); return false; }
    ShareOptions options;
    options.directory=temporary->path();
    options.maxBytes=limit; options.autoResize=resize; options.codec=codec;
    options.keepHighQuality=false;
    options.clipMix=[this](const QString& path) {
        const auto* clip=s.m_clips.item(path);
        return mixForGame(s.m_saved.defaultMix,s.m_saved.gameMixes,clip?clip->game:QString());
    };
    s.m_config.discordLimitBytes=s.m_saved.discordLimitBytes=limit;
    s.m_config.discordAutoResize=s.m_saved.discordAutoResize=resize;
    s.m_config.discordCodec=s.m_saved.discordCodec=codec;
    s.persist(); s.syncConfig();
    s.m_deck->pause();
    m_temp=std::move(temporary);
    begin("share",paths);
    if (edited) m_share.start(paths,options,s.m_deck->source(),s.m_deck->edit());
    else m_share.start(paths,options);
    update(); return true;
}
void Work::publishClip(const QString& path,const QString& key,bool sound,const QString& host,bool fitCatbox) {
    if ((host!="gofile" && host!="catbox") || (fitCatbox && host!="catbox") || !canStart({path})) return;
    auto* media=s.m_clips.item(path);
    if (media!=s.m_clips.single() && (!s.m_table || s.m_table->selection()!=QStringList{path})) return;
    if (!media || media->path()!=path || media->key!=key || key!=ThumbnailCache::keyFor(path) ||
        QFileInfo(path).isSymLink() || !s.m_deck->ready() || s.m_deck->path()!=path ||
        s.m_deck->source().path!=path || s.m_deck->editing()["reducing"].toBool()) {
        s.notice(trText("Clip indisponible"),trText("Vérifiez le clip et son montage avant de le partager."),"warn"); return;
    }
    s.m_deck->pause();
    m_web.start(s.m_deck->source(),s.m_deck->edit(),sound,host=="catbox"?WebShare::Host::Catbox:WebShare::Host::Gofile,fitCatbox);
}
qint64 Work::inputSize(const QStringList& paths) const {
    qint64 total=0;
    for (const auto& path:paths) if (const auto* item=s.m_clips.item(path)) total+=item->file.size;
    return total;
}
QVariantMap Work::estimate(qint64 limit,const QString& codec,bool resize) const {
    if (!s.m_deck->ready()) return {};
    auto edit=s.m_deck->edit(); edit.separateTracks=false;
    ClipExportOptions options;
    options.maxBytes=std::clamp<qint64>(limit,100000,10000000000LL); options.codec=codec; options.autoResize=resize;
    const auto& info=s.m_deck->source();
    const auto* media=s.m_clips.item(info.path);
    if (!media) return {};
    const auto calc=planSizedExport(info,edit,media->file.size,options);
    return {{"feasible",calc.feasible},{"width",calc.outputSize.width()},{"height",calc.outputSize.height()},
            {"copy",calc.copyVideo},{"bytes",calc.estimatedBytes},{"source",media->file.size}};
}
static ClipExportOptions outputSelection(int kind,int audioFormat) {
    ClipExportOptions options;
    options.kind=static_cast<ClipExportOptions::Kind>(kind);
    options.audioFormat=static_cast<ClipExportOptions::AudioFormat>(audioFormat);
    return options;
}
QVariantMap Work::plan(int kind,int quality,bool exact,int audioFormat) const {
    const auto suffix=outputSelection(kind,audioFormat).suffix();
    if (suffix.isEmpty() || !s.m_deck->ready()) return {};
    const auto& info=s.m_deck->source();
    const auto edit=s.m_deck->edit();
    const auto calc=kind==0?planEditorExport(info,edit,false):EditorExportPlan{};
    const auto actual=kind==0?planEditorExport(info,edit,exact || quality==2,quality==1):EditorExportPlan{};
    const auto file=QFileInfo(info.path);
    const auto base=file.completeBaseName().left(99)+QStringList{trText(" - extrait"),trText(" - animation"),trText(" - son")}.value(kind);
    const auto ext="."+suffix;
    QString name=base;
    for (int i=2;i<1000 && file.dir().exists(name+ext);++i) name=base+" "+QString::number(i);
    return {{"name",name},{"extension",ext},{"folder",QDir::toNativeSeparators(file.absolutePath())},
            {"light",canLighten(info)},{"copy",actual.copyVideo},{"extra",calc.extraUs/1000},{"cuts",calc.cutsKept},
            {"sound",audioExportTrackCount(edit)},{"separate",edit.separateTracks}};
}
QString Work::folder(const QString& initial) const {
    if (s.m_isolated) return {};
    return QDir::toNativeSeparators(QFileDialog::getExistingDirectory(nullptr,trText("Dossier de l’export"),initial));
}
bool Work::exportFile(const QString& directory,const QString& requested,int kind,int quality,int mixMode,bool exact,int audioFormat) {
    auto options=outputSelection(kind,audioFormat);
    const auto suffix=options.suffix();
    if (suffix.isEmpty() || quality<0 || quality>2 || mixMode<0 || mixMode>2 || !s.m_deck->ready() ||
            s.m_deck->editing()["reducing"].toBool() || !canStart({s.m_deck->path()})) return false;
    const auto ext="."+suffix;
    auto name=requested.trimmed();
    if (options.kind==ClipExportOptions::Kind::Sound) {
        static const QRegularExpression audioSuffix(QStringLiteral("\\.(m4a|mp3|wav)$"),QRegularExpression::CaseInsensitiveOption);
        name.remove(audioSuffix);
    } else if (name.endsWith(ext,Qt::CaseInsensitive)) name.chop(ext.size());
    static const QRegularExpression invalid(QStringLiteral("[<>:\"/\\\\|?*\\x00-\\x1f]"));
    static const QRegularExpression device(QStringLiteral("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(\\.|$)"),QRegularExpression::CaseInsensitiveOption);
    if (name.isEmpty() || name.startsWith('.') || name.endsWith('.') || name.endsWith(' ') || name.size()>125 ||
        name.contains(invalid) || device.match(name).hasMatch() || name.endsWith(".discord",Qt::CaseInsensitive) ||
        !QDir::isAbsolutePath(directory) || !QDir(directory).exists()) {
        s.notice(trText("Nom ou dossier invalide"),trText("Indiquez un nom de fichier et un dossier accessible."),"warn"); return false;
    }
    const auto target=QDir(directory).filePath(name+ext);
    const auto& info=s.m_deck->source();
    m_edit=s.m_deck->edit();
    m_edit.separateTracks=kind==0 && mixMode==1;
    if (kind==0 && mixMode==2) for (auto& track:m_edit.tracks) track.muted=true;
    m_kind=kind;
    options.keepQuality=kind==0;
    options.lighten=kind==0 && quality==1;
    options.exactStart=exact || quality==2;
    if (!kind && quality==1 && !canLighten(info)) {
        s.notice(trText("Format incompatible"),trText("Choisissez le poids d’origine ou la qualité élevée."),"warn"); return false;
    }
    if (!kind && quality==2) { options.keepQuality=true; options.highQuality=true; }
    s.m_deck->pause();
    const auto* original=s.m_clips.item(info.path);
    m_originalKey=original->key;
    m_originalTime=original->file.modified;
    m_exportKey.clear();
    begin("local",{info.path});
    m_target=target;
    QString error;
    if (!m_export.start(info,m_edit,target,error,kind==0?qualityEncoders(info.videoCodec):QStringList{},options)) {
        finish(); s.notice(trText("Export impossible"),error,"warn"); return false;
    }
    if (!kind) {
        s.m_saved.editorLighten=s.m_config.editorLighten=options.lighten;
        s.persist(); s.syncConfig();
    }
    update(); return true;
}
void Work::placed(const QString& path,const QString& original) {
    if (!isInside(path,s.m_saved.libraryPath)) return;
    if (const auto* clip=s.m_clips.item(original);clip && !clip->game.isEmpty()) {
        QString error;
        if (!s.m_index.labels.file({{path,path,clip->game}},error)) s.notice(trText("Classement indisponible"),error,"warn");
    }
    s.m_index.fresh.insert(path);
}
void Work::cancel() {
    if (m_web.busy()) { m_web.cancel(); return; }
    if (m_stopping || !running()) return;
    m_stopping=true;
    if (m_mode=="local") m_export.cancel();
    if (m_mode=="share") m_share.cancel();
    if (m_mode=="storage") m_space.cancel();
    emit changed();
}
void Work::preferRemoval(bool checked) {
    if (m_mode!="local" || running() || !result(0)["ok"].toBool()) return;
    s.m_config.removeAfterExport=s.m_saved.removeAfterExport=checked;
    s.persist(); s.syncConfig();
}
void Work::removeOriginal() {
    if (m_mode!="local" || running() || !result(0)["ok"].toBool() || !s.m_saved.removeAfterExport) return;
    const auto path=m_sources.value(0);
    const auto* original=s.m_clips.item(path);
    const QFileInfo target(m_target);
    if (!original || original->key!=m_originalKey || ThumbnailCache::keyFor(path)!=m_originalKey ||
        !target.isFile() || target.isSymLink() || !target.size() || samePath(path,m_target) ||
        ThumbnailCache::keyFor(m_target)!=m_exportKey) {
        s.notice(trText("Original conservé"),trText("L’original ou l’export a changé depuis le début de l’opération."),"warn");
        return;
    }
    s.trashFiles({path});
}
void Work::finish() {
    if (running() || m_dragging) return;
    beginResetModel();
    m_sources.clear(); m_locked.clear();
    m_mode.clear(); m_rows=0; m_last=-1; m_target.clear();
    m_temp.reset();
    endResetModel();
    emit changed();
    if (!m_suggested.isEmpty()) emit suggested();
}
}
