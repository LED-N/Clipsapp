#include "markup.h"
#include "core/i18n.h"
#include "ui/thumbnail_cache.h"
#include "core/clip_library.h"
#include <QCryptographicHash>
#include <QDir>
#include <QImageReader>
#include <QImageWriter>
#include <QPainter>
#include <QSaveFile>
#include <QScopeGuard>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>

namespace clipsapp::quick {
namespace {
// A crop can keep both the byte count and the original timestamp. Only trust
// the exact files we wrote when undoing or disposing of an earlier version.
QByteArray fingerprint(const QString& path) {
    const QFileInfo info(path);
    QFile file(path);
    if (!info.isFile() || info.isSymLink() || !file.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return hash.addData(&file) ? hash.result() : QByteArray();
}
QString temporaryShot(const QString& path,const QString& suffix) {
    return QFileInfo(path).dir().filePath(".clipsapp-"+QUuid::createUuid().toString(QUuid::Id128)+suffix);
}
QString changedShot() {
    return trText("L’image d’origine a changé sur le disque. Rouvrez la capture avant de l’annoter.");
}
QString recovery(const QString& backup,const QString& path) {
    // Never overwrite an external edit to undo our own. Keep the original as
    // a readable image alongside it in this exceptional case.
    const QFileInfo original(path), saved(backup);
    if (!saved.isFile() || saved.isSymLink()) return trText("Sauvegarde introuvable pour %1.").arg(original.fileName());
    const auto name=original.completeBaseName().left(160)+" (original "+QUuid::createUuid().toString(QUuid::Id128).left(8)+")."+original.suffix();
    const auto recovered=original.dir().filePath(name);
    return trText("L’original a été conservé ici : %1").arg(QDir::toNativeSeparators(QFile::rename(backup,recovered)?recovered:backup));
}
bool keepTime(const QString& path,const QFileInfo& original) {
    QFile file(path);
    if (!file.open(QIODevice::ReadWrite)) return false;
    if (original.birthTime().isValid()) file.setFileTime(original.birthTime(),QFileDevice::FileBirthTime);
    return file.setFileTime(original.lastModified(),QFileDevice::FileModificationTime);
}
void discardTemporary(const QString& copy,const QString& path) {
    QString error;
    if (!permanentDeletion()(copy,error) && QFileInfo::exists(copy)) qWarning().noquote()<<recovery(copy,path);
}
AnnotationResult replaceShot(const QString& path,const QString& expectedKey,const QByteArray& original,
                             const QImage& pixels,bool permanent,const ClipTrashOperation& trash) {
    const QFileInfo input(path);
    const auto staged=temporaryShot(path,".tmp");
    const auto backup=temporaryShot(path,"."+input.suffix()+".bak");
    const auto failed=trText("Impossible d’enregistrer la capture. L’original est intact.");
    // Both temporary names are outside the gallery's image extensions. The
    // replacement must be complete, readable and dated before touching the source.
    QSaveFile file(staged);
    auto format=input.suffix().toLower().toLatin1();
    if (format=="jpg") format="jpeg";
    QImageWriter writer(&file,format);
    if (format=="jpeg" || format=="webp") writer.setQuality(100);
    if (!file.open(QIODevice::WriteOnly) || !writer.write(pixels) || !file.commit()) return {failed};
    auto cleanup=qScopeGuard([&]{ QFile::remove(staged); });
    if (!keepTime(staged,input) || QImageReader(staged,format).size()!=pixels.size()) return {failed};
    const auto edited=fingerprint(staged);
    if (edited.isEmpty()) return {failed};
    if (original.isEmpty() || ThumbnailCache::keyFor(path)!=expectedKey || fingerprint(path)!=original) return {changedShot()};

    if (permanent) {
        if (!QFile::rename(path,backup)) return {failed};
    } else {
        // The Recycle Bin must receive the real name in its original folder.
        // Hold a fallback until the edited image has taken that exact path.
        if (!QFile::copy(path,backup)) return {failed};
        if (!keepTime(backup,input) || fingerprint(backup)!=original || fingerprint(path)!=original) {
            discardTemporary(backup,path);
            return {changedShot()};
        }
        const auto result=trashClips({path},trash);
        if (!result.errors.isEmpty() || QFileInfo::exists(path)) {
            if (fingerprint(path)==original) discardTemporary(backup,path);
            else if (!QFile::rename(backup,path)) return {recovery(backup,path)};
            return {trText("Impossible de déplacer l’original dans la corbeille. La capture n’a pas été modifiée.")};
        }
    }
    if (fingerprint(backup)!=original || !QFile::rename(staged,path)) {
        if (!QFile::rename(backup,path)) return {recovery(backup,path)};
        return {failed};
    }
    cleanup.dismiss();
    if (!permanent) {
        discardTemporary(backup,path);
        return {};
    }
    return {{},{},{path,backup,original,edited}};
}
}
QStringList finishShotEdits(const QList<ShotBackup>& backups,bool undo,QStringList& restored) {
    QStringList errors;
    QSet<QString> verified;
    // Multiple saves of the same image within one grace period unwind newest first.
    for (auto it=backups.crbegin();it!=backups.crend();++it) {
        const auto& edit=*it;
        if (fingerprint(edit.backup)!=edit.original ||
            ((undo || !verified.contains(edit.path)) && fingerprint(edit.path)!=edit.edited)) {
            errors.append(recovery(edit.backup,edit.path)); continue;
        }
        verified.insert(edit.path);
        if (!undo) {
            QString error;
            if (!permanentDeletion()(edit.backup,error)) errors.append(recovery(edit.backup,edit.path));
            continue;
        }
        const auto displaced=temporaryShot(edit.path,".tmp");
        if (!QFile::rename(edit.path,displaced)) { errors.append(recovery(edit.backup,edit.path)); continue; }
        if (fingerprint(displaced)!=edit.edited || !QFile::rename(edit.backup,edit.path)) {
            if (!QFile::rename(displaced,edit.path)) errors.append(trText("Capture modifiée conservée ici : %1").arg(QDir::toNativeSeparators(displaced)));
            errors.append(recovery(edit.backup,edit.path)); continue;
        }
        discardTemporary(displaced,edit.path);
        if (!restored.contains(edit.path)) restored.append(edit.path);
    }
    return errors;
}
PenLayer::PenLayer(QQuickItem* parent) : QQuickPaintedItem(parent) {}
void PenLayer::paint(QPainter* painter) {
    if (m_size.isEmpty()) return;
    painter->scale(width()/m_size.width(),height()/m_size.height());
    paintMarks(*painter,m_state.marks);
}
void PenLayer::setOriginal(QSize size) {
    if (m_size==size) return;
    m_size=size; m_past.clear(); m_future.clear();
    m_state={{},QRect(QPoint(),size)};
    update(); emit changed();
}
QPointF PenLayer::point(QPointF p) const {
    return {std::clamp(p.x()/std::max(1.,width()),0.,1.)*m_size.width(),std::clamp(p.y()/std::max(1.,height()),0.,1.)*m_size.height()};
}
void PenLayer::record() {
    m_past.append(m_state); m_future.clear();
    if (m_past.size()>100) m_past.removeFirst();
}
void PenLayer::start(QPointF position,int kind,QColor color,double stroke) {
    if (m_size.isEmpty()) return;
    record();
    m_state.marks.append({static_cast<Mark::Kind>(std::clamp(kind,0,3)),color,stroke*m_size.width()/std::max(1.,width()),{point(position)}});
    emit changed(); update();
}
void PenLayer::draw(QPointF position) {
    if (m_state.marks.isEmpty()) return;
    auto& line=m_state.marks.last();
    if (line.kind!=Mark::Pen && line.points.size()==2) line.points.last()=point(position);
    else line.points.append(point(position));
    update();
}
void PenLayer::setCrop(QRectF rect) {
    const auto value=rect.toAlignedRect().intersected(QRect(QPoint(),m_size));
    if (value.isEmpty() || value==m_state.crop) return;
    record(); m_state.crop=value; emit changed();
}
void PenLayer::undo() {
    if (!canUndo()) return;
    m_future.append(m_state); m_state=m_past.takeLast(); emit changed(); update();
}
void PenLayer::redo() {
    if (!canRedo()) return;
    m_past.append(m_state); m_state=m_future.takeLast(); emit changed(); update();
}
void PenLayer::clear() {
    if (m_state.marks.isEmpty()) return;
    record(); m_state.marks.clear(); emit changed(); update();
}
QFuture<AnnotationResult> PenLayer::save(const QString& path,const QString& expectedKey,bool clipboard,
                                        bool permanent,const ClipTrashOperation& trash) {
    m_saving=true;
    const auto state=m_state;
    emit changed();
    return QtConcurrent::run([path,state,clipboard,expectedKey,permanent,trash]() -> AnnotationResult {
        if (expectedKey.isEmpty() || ThumbnailCache::keyFor(path)!=expectedKey)
            return {changedShot()};
        const auto original=clipboard?QByteArray():fingerprint(path);
        QImage pixels;
        {
            QImageReader reader(path); reader.setAutoTransform(true);
            if (!clipboard && reader.imageCount()>1) return {trText("Les images animées ne peuvent pas être remplacées.")};
            pixels=reader.read();
            if (pixels.isNull()) return {reader.errorString()};
        }
        if (!state.marks.isEmpty()) {
            pixels=pixels.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            QPainter p(&pixels); paintMarks(p,state.marks);
        }
        if (state.crop.isValid() && state.crop!=pixels.rect()) pixels=pixels.copy(state.crop.intersected(pixels.rect()));
        if (clipboard) return {{},pixels,{}};
        return replaceShot(path,expectedKey,original,pixels,permanent,trash);
    });
}
void PenLayer::finishSave(bool stored) {
    m_saving=false;
    emit changed();
    if (stored) emit saved();
}
}
