#include "studio.h"
#include "core/i18n.h"
#include <QDir>
#include <QFileInfo>
#include <QtConcurrent/QtConcurrentRun>

namespace clipsapp::quick {
QString Studio::filingFolder(const QString& path, const QString& game) const {
    const bool image = isImageFile(path); const auto root = image ? screenshotsDirectory(m_saved.libraryPath) : m_saved.libraryPath;
    if (!isInside(path, root)) return {};
    if (game.isEmpty()) {
        // Back where classifying took it from, as long as that is still in the library.
        const auto origin = m_index.labels.originOf(path);
        if (origin.isEmpty() || (!samePath(origin, root) && !isInside(origin, root)) || samePath(QFileInfo(path).absolutePath(), origin)) return {};
        return origin;
    }
    const auto folder = categoryFolder(root, game);
    // The folders the library keeps for itself never become a game's.
    if (!image) for (const auto& own : {QStringLiteral("Screenshots"), QStringLiteral("Partage Discord")}) if (QDir(folder).dirName().compare(own, Qt::CaseInsensitive) == 0) return {};
    // Already in the folder of its game, at any depth: it stays.
    return isInside(path, folder) ? QString() : folder;
}
MediaItem* Studio::known(const QString& path) const {
    return isImageFile(path)?m_shots.item(path):m_clips.item(path);
}
QStringList Studio::categories() const {
    auto games=m_index.labels.gameNames();
    for (const auto* shelf : {&m_clips,&m_shots}) for (const auto& game : shelf->games()) games.append(game.toMap()["name"].toString());
    games.removeDuplicates(); games.removeAll("Non classé"); games.removeAll(trText("Non classé")); games.removeAll("");
    games.sort(Qt::CaseInsensitive); return games;
}
bool Studio::available(const QStringList& paths) {
    if (m_filesBusy) { toast(trText("Opération en cours"),trText("Attendez la fin du traitement."),"clock"); return false; }
    if (paths.isEmpty()) return false;
    for (const auto& path : paths) {
        if (std::any_of(m_pendingOriginals.cbegin(),m_pendingOriginals.cend(),
                        [&](const ShotBackup& edit){return edit.path==path;})) {
            toast(trText("Modification en attente"),trText("Annulez la modification ou attendez la fin du délai avant de déplacer ou supprimer cette capture."),"clock");
            return false;
        }
        if (m_work->uses(path)) {
            toast(trText("Fichier en cours de traitement"),trText("Attendez la fin de l’opération sur ce clip."),"clock"); return false;
        }
        if (!known(path) || !isInside(path,m_saved.libraryPath) || samePath(path,m_writing)) {
            toast(trText("Fichier indisponible"),trText("La sélection ne correspond plus à la bibliothèque."),"warn"); return false;
        }
    }
    return true;
}
void Studio::classify(const QStringList& paths,const QString& game) {
    const auto name=game.trimmed().left(80);
    if (!available(paths)) return;
    if (!name.isEmpty() && (name=="." || name==".." || name.contains('/') || name.contains('\\'))) {
        toast(trText("Nom invalide"),trText("Indiquez un nom de jeu sans chemin."),"warn"); return;
    }
    runFiles("classify",paths,name);
}
void Studio::renameFile(const QString& path, const QString& name) {
    if (available({path})) runFiles("rename",{path},name);
}
void Studio::trashFiles(const QStringList& paths,bool permanent) {
    if (!permanent && !m_pending.isEmpty()) {
        toast(trText("Suppression définitive en attente"),trText("Annulez-la avant d’utiliser la corbeille."),"clock");
        return;
    }
    if (!available(paths)) return;
    auto keep=paths;
    keep.removeDuplicates();
    const auto protectedCount=keep.removeIf([this](const QString& path){return m_index.locked.contains(path);});
    if (protectedCount) toast(trText("Protection active"),trText("%1 fichier(s) protégé(s) conservé(s).").arg(protectedCount),"lock");
    if (keep.isEmpty()) return;
    if (!permanent) { runFiles("trash",keep); return; }
    // Only permanent removal has a countdown. Recheck the file identity
    // and protection just before giving the operation to the worker.
    // A repeat of the same selection must not extend the deadline or replace
    // the identity of a file already waiting for deletion.
    const auto previous=m_pending.size();
    for (const auto& path : std::as_const(keep))
        if (!m_pending.contains(path)) m_pending.insert(path,known(path)->key);
    if (previous==m_pending.size()) return;
    m_binTimer.start(5000);
    emit filesChanged();
}
void Studio::cancelSelectionTrash() {
    if (m_pending.isEmpty()) return;
    m_pending.clear();
    if (m_pendingOriginals.isEmpty()) m_binTimer.stop();
    emit filesChanged();
    toast(trText("Suppression définitive annulée"),{},"undo");
}
void Studio::undoTrash() { resolveTrash(true); }
void Studio::resolveTrash(bool undo) {
    if (!pendingTrash()) return;
    if (m_filesBusy) {
        m_undoRequested|=undo;
        m_binTimer.start(100);
        return;
    }
    undo|=std::exchange(m_undoRequested,false);
    m_binTimer.stop();
    auto originals=std::exchange(m_pendingOriginals,{});
    const auto files=std::exchange(m_pending,{});
    emit filesChanged();
    QStringList paths;
    if (!undo && !files.isEmpty() && available(files.keys())) {
        paths=files.keys();
        for (auto it=files.cbegin();it!=files.cend();++it) {
            if (m_index.locked.contains(it.key()) || known(it.key())->key!=it.value()) {
                toast(trText("Suppression définitive annulée"),trText("La sélection a changé."),"warn");
                paths.clear(); break;
            }
        }
    }
    if (!paths.isEmpty() || !originals.isEmpty()) runFiles(undo?"restore":"trash",paths,{},true,originals);
    else if (undo) toast(trText("Suppression définitive annulée"),{},"undo");
}
void Studio::setupFiles() {
    m_binTimer.setSingleShot(true);
    m_binTimer.setTimerType(Qt::PreciseTimer); m_binTimer.setInterval(5000);
    connect(this,&QWindow::visibilityChanged,this,[this](QWindow::Visibility v){
        if (v==Hidden || v==Minimized) cancelSelectionTrash();
    });
    connect(&m_binTimer,&QTimer::timeout,this,[this]{resolveTrash(false);});
}
void Studio::runFiles(const QString& operation,const QStringList& paths,const QString& name,bool permanent,
                      const QList<ShotBackup>& originals) {
    cancelSelectionTrash();
    m_filesBusy=true;
    emit filesChanged();
    QList<Filed> plan;
    QList<FileMove> moves;
    QHash<QString,QString> expected;
    for (const auto& path : paths) {
        if (const auto* media=known(path)) expected.insert(path,media->key);
        else if (operation=="trash" && !permanent) {
            for (const auto& old : std::as_const(m_library.shares.clips)) if (old.path==path)
                expected.insert(path,ThumbnailCache::keyFor(path,old.size,old.modified));
        }
        if (!expected.contains(path)) {
            m_filesBusy=false; emit filesChanged(); toast(trText("Fichier indisponible"),trText("La bibliothèque a changé."),"warn"); return;
        }
        if (operation!="classify") continue;
        plan.append({path,path,name});
        if (const auto folder=filingFolder(path,name); !folder.isEmpty()) moves.append({path,folder});
    }
    if (paths.contains(m_deck->path())) m_deck->stop(true);
    m_index.cache.setActive(false);
    auto preview=m_index.cache.pending();
    auto headers=m_index.cache.headersInFlight();
    endSkim();
    auto hover=m_stillTask.future();
    const auto bin=permanent?permanentDeletion():m_trash;
    connect(&m_task,&QFutureWatcher<FileJobResult>::finished,this,[this,operation,paths,permanent] {
        auto result=m_task.result();
        QString problem;
        const auto changed=[&](const QString& from,const QString& to) {
            m_index.move(from,to);
            if (!to.isEmpty()) (isImageFile(to)?m_wantedShots:m_wantedClips).append(to);
        };
        QString title, detail;
        for (const auto& path:std::as_const(result.restored)) reloadShot(path);
        if (operation=="restore") {
            title=trText("Modifications annulées");
        } else if (operation=="trash" && paths.isEmpty()) {
            // The countdown itself confirmed the disposal of replaced originals.
        } else if (operation=="trash") {
            if (!result.removed.isEmpty()) m_index.labels.forget(result.removed,problem);
            for (const auto& path : std::as_const(result.removed)) changed(path,{});
            title=permanent?trText("Suppression définitive"):trText("Corbeille");
            detail=(result.removed.size()==1?trText("%1 fichier"):trText("%1 fichier(s)")).arg(result.removed.size());
        } else if (operation=="rename") {
            if (!result.rename.path.isEmpty()) {
                m_index.labels.moveClip(paths.first(),result.rename.path,problem);
                changed(paths.first(),result.rename.path);
                title=trText("Fichier renommé"); detail=QFileInfo(result.rename.path).fileName();
            }
        } else {
            if (!result.filed.isEmpty()) m_index.labels.file(result.filed,problem);
            for (const auto& item : std::as_const(result.filed)) changed(item.from,item.to);
            title=trText("Classement mis à jour");
            if (!result.filed.isEmpty()) detail=result.filed.first().game;
        }
        if (!problem.isEmpty()) result.errors.append(problem);
        if (!paths.isEmpty() && (!m_index.saveMarks() || !m_index.saveDrafts())) result.errors.append(trText("Vérifiez les signets et les brouillons."));
        if (!result.errors.isEmpty()) toast(trText("Traitement incomplet"),result.errors.join("\n").left(420),"warn");
        else if (!title.isEmpty()) toast(title,detail,"ok");
        m_filesBusy=false; m_index.cache.setActive(true); emit filesChanged();
        m_rescan=false; refresh();
    },Qt::SingleShotConnection);
    m_task.setFuture(QtConcurrent::run([=]() mutable {
        FileJobResult result;
        if (preview.isStarted()) preview.waitForFinished();
        if (headers.isStarted()) headers.waitForFinished();
        if (hover.isStarted()) hover.waitForFinished();
        if (!originals.isEmpty()) result.errors=finishShotEdits(originals,operation=="restore",result.restored);
        for (auto it=expected.cbegin();it!=expected.cend();++it) {
            const QFileInfo file(it.key());
            if (!file.isFile() || file.isSymLink() || ThumbnailCache::keyFor(it.key())!=it.value()) {
                result.errors.append(trText("Le fichier a changé sur le disque. Opération annulée.")); return result;
            }
        }
        if (operation=="classify") {
            const auto outcome=moveFiles(moves);
            result.errors=outcome.errors;
            for (auto& item : plan) {
                for (const auto& moved : outcome.moved) if (moved.from==item.from) { item.to=moved.to; break; }
                result.filed.append(item);
            }
        } else if (operation=="rename") {
            result.rename=renameClipFile(paths.first(),name);
            if (!result.rename.error.isEmpty()) result.errors.append(result.rename.error);
        } else if (operation=="trash" && !paths.isEmpty()) {
            const auto outcome=trashClips(paths,bin); result.removed=outcome.removed; result.errors.append(outcome.errors);
        }
        return result;
    }));
}
}
