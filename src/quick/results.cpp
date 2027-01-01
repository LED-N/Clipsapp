#include "studio.h"
#include "core/i18n.h"
#include <QClipboard>
#include <QDir>
#include "ui/file_drag.h"
#include <QScopedValueRollback>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMimeData>

namespace clipsapp::quick {
int Work::rowCount(const QModelIndex& parent) const { return parent.isValid()?0:m_rows; }
QVariant Work::data(const QModelIndex& idx,int role) const {
    return idx.isValid() && role==Qt::UserRole+1 ? result(idx.row()) : QVariant();
}
QVariantMap Work::result(int row) const {
    if (row<0 || row>=m_rows) return {};
    QString name,path,source,detail,codec,state;
    qint64 size=0,before=0,duration=0;
    int progress=0;
    bool ok=false,failed=false,replaced=false,skipped=false;
    if (m_mode=="storage" && row<m_space.jobs().size()) {
        const auto& job=m_space.jobs().at(row);
        source=job.source; name=job.name; codec=job.codec;
        path=job.path; before=job.before; progress=job.progress;
        static const QStringList states{"En attente","En cours","Vérifié","Remplacé","Conservé","Ignoré","Échec","Annulé"};
        state=trText(states.value(job.state));
        failed=job.state==CompressJob::Failed;
        skipped=job.state==CompressJob::Skipped || job.state==CompressJob::Kept;
        replaced=job.state==CompressJob::Replaced;
        ok=replaced || job.state==CompressJob::Copied;
        if (job.state==CompressJob::Copied) state=trText("Copie créée");
        size=ok?job.after:0;
        detail=failed?job.error:job.note.isEmpty() && job.state==CompressJob::Running?job.stage:job.note;
    } else if (m_mode=="share" && row<m_share.jobs().size()) {
        const auto& job=m_share.jobs().at(row);
        source=job.source; name=job.name; path=job.output; size=job.bytes; progress=job.progress;
        static const QStringList states{"En attente","En cours","Prêt","Échec","Annulé"};
        state=trText(states.value(job.state));
        failed=job.state==ShareJob::Failed; ok=job.state==ShareJob::Ready;
        detail=failed?job.error:ok?job.detail:job.stage;
        duration=job.durationMs;
        codec=job.codec.toUpper();
        if (codec=="H264") codec="H.264";
        if (codec.isEmpty() && job.copied) codec="Original";
    } else if (m_mode=="local" && row==0) {
        source=m_sources.value(0);
        failed=!m_problem.isEmpty();
        ok=!running() && !m_cancelled && !failed && m_progress==100;
        name=QFileInfo(m_target).fileName();
        if (ok) { path=m_target; size=QFileInfo(m_target).size(); }
        detail=failed?m_problem:m_stage;
        state=ok?trText("Créé"):failed?trText("Échec"):m_cancelled?trText("Annulé"):trText("En cours");
        if (ok && m_export.outcome()==ClipExporter::Outcome::AlreadyLight) detail=trText("Le fichier était déjà compact.");
        progress=m_progress;
    }
    const auto* media=s.m_clips.item(source);
    if (!before && media) before=media->file.size;
    return {{"source",source},{"name",name},{"target",path},{"size",size},{"before",before},{"duration",duration},{"detail",detail},
            {"state",state},{"progress",progress},{"ok",ok},{"replaced",replaced},{"skipped",skipped},{"failed",failed},{"codec",codec}};
}
QVariantMap Work::activity() const {
    const bool live=running();
    const bool storage=m_mode=="storage",share=m_mode=="share";
    const auto active=storage?m_space.current():share?m_share.current():0;
    int eta=storage?m_space.remainingSeconds():share?m_share.remainingSeconds():-1;
    const auto percent=storage?m_space.percent():share?m_share.percent():m_progress;
    if (m_mode=="local" && live && percent>3) eta=int(m_stopwatch.elapsed()*(100-percent)/percent/1000);
    int ok=0,bad=0,skipped=0;
    qint64 before=0,size=0;
    QStringList outputs;
    if (!live) {
        for (int i=0;i<m_rows;++i) {
            const auto entry=result(i);
            if (entry["ok"].toBool()) {
                ++ok; before+=entry["before"].toLongLong(); size+=entry["size"].toLongLong();
                outputs.append(entry["target"].toString());
            }
            if (entry["failed"].toBool()) ++bad;
            if (entry["skipped"].toBool()) ++skipped;
        }
    }
    const auto current=result(std::max(0,active));
    auto stage=current.value("detail").toString();
    if (m_stopping && live) stage=trText("Annulation en cours…");
    else if (live && storage && m_space.waitingForCapture()) stage=trText("En attente de la capture");
    return {{"index",active},{"count",m_rows},{"percent",percent},{"eta",eta},{"current",current},{"stage",stage},
            {"ok",ok},{"outputs",outputs},{"failed",bad},{"skipped",skipped},{"cancelled",m_cancelled},{"stopping",m_stopping},
            {"before",before},{"size",size},{"saved",std::max<qint64>(0,before-size)},{"copies",!storage || m_space.options().keepBoth},
            {"permanent",storage && m_space.options().permanent},{"elapsed",m_stopwatch.isValid()?m_stopwatch.elapsed():0}};
}
void Work::update() {
    const int count=m_mode=="storage"?int(m_space.jobs().size()):m_mode=="share"?int(m_share.jobs().size()):m_mode=="local"?1:0;
    const int current=m_mode=="storage"?m_space.current():m_mode=="share"?m_share.current():0;
    if (m_rows!=count) {
        const int common=std::min(count,m_rows);
        if (count<m_rows) {
            beginRemoveRows({},count,m_rows-1);
            m_rows=count;
            endRemoveRows();
        } else {
            beginInsertRows({},m_rows,count-1);
            m_rows=count;
            endInsertRows();
        }
        if (common>0) emit dataChanged(index(0),index(common-1));
    } else if (m_rows) {
        if (current<0) emit dataChanged(index(0),index(m_rows-1));
        else if (current<m_rows) {
            emit dataChanged(index(current),index(current));
            if (m_last>=0 && m_last!=current && m_last<m_rows) emit dataChanged(index(m_last),index(m_last));
        }
    }
    m_last=current;
    emit changed();
}
void Work::complete(bool cancelled) {
    m_cancelled=cancelled; m_stopping=false;
    if (m_mode=="storage") {
        QList<Filed> placed;
        for (const auto& job:m_space.jobs()) {
            if (job.state!=CompressJob::Copied) continue;
            const auto* original=s.m_clips.item(job.source);
            if (original && !original->game.isEmpty()) placed.append({job.path,job.path,original->game});
            s.m_index.fresh.insert(job.path);
        }
        QString error;
        if (!placed.isEmpty() && !s.m_index.labels.file(placed,error)) s.notice(trText("Classement indisponible"),error,"warn");
    }
    if (m_mode!="share") s.refresh();
    update();
    emit ready();
}
void Work::retry(int row) {
    if (running() || m_mode!="share" || !m_temp || row<0 || row>=m_share.jobs().size()) return;
    auto& job=m_share.jobs().at(row);
    if (job.state!=ShareJob::Failed || !canStart({job.source})) return;
    m_locked.insert(job.source);
    m_stopping=false; m_cancelled=false;
    m_share.retry(row); update();
}
void Work::copy(int row,bool drag) {
    if (running() || m_dragging || s.m_isolated) return;
    QList<QUrl> urls;
    for (int i=0;i<m_rows;++i) {
        if (row>=0 && row!=i) continue;
        const auto path=result(i).value("target").toString();
        if (!path.isEmpty() && QFileInfo(path).isFile()) urls.append(QUrl::fromLocalFile(path));
    }
    if (urls.isEmpty()) { s.notice(trText("Aucun fichier disponible"),{},"warn"); return; }
    if (drag) {
        QScopedValueRollback working(m_dragging,true);
        QScopedValueRollback window(s.m_draggingFiles,true);
        startWindowDrag(&s,urls,m_mode=="share");
    } else {
        auto* data=new QMimeData;
        data->setUrls(urls);
        QGuiApplication::clipboard()->setMimeData(data);
        s.notice(urls.size()>1?trText("Fichiers copiés"):trText("Fichier copié"),m_mode=="share"?trText("Collez avant de fermer la fenêtre de partage."):trText("Prêt à coller."),"copy");
    }
}
void Work::openOutput(int row) {
    const auto path=result(row).value("target").toString();
    if (path.isEmpty() || running()) return;
    if (m_mode=="share" || !isInside(path,s.m_saved.libraryPath) || (m_mode=="local" && m_kind!=0)) { s.reveal(path); return; }
    s.m_clips.resetFilters();
    if (s.m_clips.item(path)) s.m_clips.select(path);
    else { s.m_wantedClips={path}; s.refresh(); }
    emit s.navigate(0,0);
}
QStringList Work::oldCopies() const {
    const auto dir=QDir(s.m_saved.libraryPath).filePath("Partage Discord");
    QStringList paths;
    for (const auto& entry:s.m_library.shares.clips) {
        if (entry.path.endsWith(".discord.mp4",Qt::CaseInsensitive) && isInside(entry.path,dir) && !s.m_index.locked.contains(entry.path))
            paths.append(entry.path);
    }
    return paths;
}
void Work::cleanCopies() {
    if (running() || s.m_filesBusy || s.m_binTimer.isActive()) return;
    const auto paths=oldCopies();
    if (!paths.isEmpty()) s.runFiles("trash",paths);
}
void Work::learn(const ClipEdit& edit,const QString& path) {
    const auto levels=editLevels(edit);
    if (levels.isEmpty() || !s.m_error.isEmpty() || (path==s.m_deck->path() && s.m_deck->source().mixed)) return;
    const auto* entry=s.m_clips.item(path);
    const QString game=entry?entry->game:QString();
    auto& config=s.m_saved;
    auto& history=game.isEmpty()?config.mixHistory:config.gameMixHistory[game];
    rememberExport(history,levels);
    if (game.isEmpty()) s.m_config.mixHistory=history;
    else s.m_config.gameMixHistory[game]=history;
    s.persist();
    const auto usual=mixForGame(config.defaultMix,config.gameMixes,game);
    const auto proposal=suggestedMix(history,usual,game.isEmpty()?config.mixDeclined:config.gameMixDeclined.value(game));
    if (proposal) { m_game=game; m_suggested=*proposal; }
}
QVariantMap Work::suggestions() const {
    QStringList lines;
    for (auto it=m_suggested.cbegin();it!=m_suggested.cend();++it) lines.append(it.key()+"  "+QString::number(qRound(it.value()*100))+(englishUi()?"%":" %"));
    return {{"game",m_game=="Non classé"?trText("Non classé"):m_game},{"levels",lines.join("   ·   ")}};
}
void Work::mix(bool adopt) {
    if (m_suggested.isEmpty()) return;
    for (auto* cfg:{&s.m_saved,&s.m_config}) {
        if (m_game.isEmpty()) {
            if (adopt) cfg->defaultMix=m_suggested;
            cfg->mixDeclined=adopt?TrackMix{}:m_suggested; cfg->mixHistory.clear();
        } else {
            if (adopt) { cfg->gameMixes[m_game]=m_suggested; cfg->gameMixDeclined.remove(m_game); }
            else cfg->gameMixDeclined[m_game]=m_suggested;
            cfg->gameMixHistory.remove(m_game);
        }
    }
    m_suggested.clear(); s.persist(); s.syncConfig();
}
}
