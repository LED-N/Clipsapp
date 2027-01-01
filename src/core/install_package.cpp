#include "install_package.h"
#include "core/i18n.h"
#include "update.h"
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace clipsapp {
namespace {
QString normalized(const QString& input) {
    auto path=QDir::cleanPath(QDir::fromNativeSeparators(input));
#ifdef Q_OS_WIN
    path=path.toCaseFolded();
#endif
    return path;
}
bool link(const QFileInfo& info) {
#ifdef Q_OS_WIN
    const auto path=QDir::toNativeSeparators(info.absoluteFilePath()).toStdWString();
    const auto flags=GetFileAttributesW(path.c_str());
    if (flags!=INVALID_FILE_ATTRIBUTES) return flags&FILE_ATTRIBUTE_REPARSE_POINT;
    const auto status=GetLastError();
    return status!=ERROR_FILE_NOT_FOUND && status!=ERROR_PATH_NOT_FOUND;
#else
    return info.isSymbolicLink();
#endif
}
}
bool plainPath(const QString& path) {
    if (path.isEmpty() || !QDir::isAbsolutePath(path) || path.contains(QChar::Null)) return false;
    QString part=QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef Q_OS_WIN
    if (part.size()<3 || part[1]!=':' || part[2]!='/' || !part[0].isLetter() || part.indexOf(':',2)!=-1)
        return false;
#endif
    // Include the parent chain. A plain file inside a junction is not a
    // safe target, and a dangling junction does not necessarily "exist".
    for (;;) {
        const QFileInfo info(part);
        if (link(info)) return false;
        const QString up=info.absolutePath();
        if (part==up || info.isRoot()) return true;
        part=up;
    }
}
bool containsPath(const QString& directory,const QString& path) {
    if (directory.isEmpty() || path.isEmpty()) return false;
    const auto a=normalized(directory), b=normalized(path);
    return a==b || b.startsWith(a.endsWith('/')?a:a+'/');
}
bool installFileName(const QString& file,const QString& appKey) {
    if (file==appKey+".exe" || file==InstallPackage::remover() ||
        file==InstallPackage::catalogue() || file==InstallPackage::manifest()) return true;
    static const QRegularExpression runtime(QStringLiteral(
        "^runtime/(?:(?:[A-Za-z0-9_+-]+/)*[A-Za-z0-9_+.-]+\\.dll|ffmpeg\\.exe|deep-filter\\.exe|"
        "qml/(?:[A-Za-z0-9_+-]+/)+(?:qmldir|plugins\\.qmltypes)|"
        "licenses/[A-Za-z0-9_+.-]+\\.(?:txt|json)|THIRD_PARTY\\.md|runtime\\.manifest)\\z"));
    return !file.contains("..") && runtime.match(file).hasMatch();
}
QByteArray fileDigest(const QString& path) {
    QFile f(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return f.open(QIODevice::ReadOnly) && hash.addData(&f) ? hash.result().toHex() : QByteArray();
}
bool inspectPackage(const QString& directory,const QString& key,InstallPackage& result,QString& error,
                    bool exact,const std::function<void(int)>& progress) {
    const auto fail=[&error](const QString& why) { error=why; return false; };
    if (key!="Clipsapp" || !plainPath(directory) || QDir(directory).isRoot())
        return fail(trText("Dossier d’installation non pris en charge."));
    const QDir folder(directory);
    const auto catalogue=folder.filePath(InstallPackage::catalogue());
    QFile in(catalogue);
    if (!plainPath(catalogue) || !in.open(QIODevice::ReadOnly) || in.size()<=0 || in.size()>1024*1024)
        return fail(trText("Catalogue de la distribution introuvable."));
    const auto data=in.readAll();
    const auto document=QJsonDocument::fromJson(data).object();
    const auto files=document.value("files").toObject();
    InstallPackage checked;
    checked.root=folder.absolutePath();
    checked.key=key;
    checked.version=document.value("version").toString();
    if (document.value("schema").toInt()!=1 || document.value("key").toString()!=key ||
        versionOfTag(checked.version).isNull() || files.isEmpty() || files.size()>1024 ||
        files.contains(checked.catalogue()))
        return fail(trText("Cette distribution ne correspond pas à cette édition de Clipsapp."));
    checked.files.insert(checked.catalogue(),QCryptographicHash::hash(data,QCryptographicHash::Sha256).toHex());
    checked.bytes=data.size();
    QSet<QString> names{checked.catalogue().toCaseFolded()};
    for (auto it=files.constBegin();it!=files.constEnd();++it) {
        const auto relative=it.key();
        const auto path=folder.filePath(relative);
        const auto expected=it.value().toString().toLatin1();
        if (!installFileName(relative,key) || names.contains(relative.toCaseFolded()) ||
            expected.size()!=64 || !plainPath(path) || !QFileInfo(path).isFile() || fileDigest(path)!=expected)
            return fail(trText("Fichier manquant, modifié ou inattendu dans la distribution. ")+relative.left(96));
        names.insert(relative.toCaseFolded());
        checked.files.insert(relative,expected);
        checked.bytes+=QFileInfo(path).size();
        if (progress) progress(int(100*names.size()/(files.size()+1)));
    }
    const QStringList required{checked.program(),checked.remover(),checked.manifest(),"runtime/Qt6Core.dll",
                               "runtime/Qt6Quick.dll","runtime/ffmpeg.exe","runtime/platforms/qwindows.dll"};
    for (const auto& file:required) if (!checked.files.contains(file)) return fail(trText("Distribution incomplète. ")+file);
    QFile manifest(folder.filePath(checked.manifest()));
    if (manifest.size()>1024*1024 || !manifest.open(QIODevice::ReadOnly|QIODevice::Text))
        return fail(trText("Liste des fichiers absente."));
    const auto lines=QString::fromUtf8(manifest.readAll()).split('\n',Qt::SkipEmptyParts);
    if (lines.size()!=checked.files.size() || QSet<QString>(lines.begin(),lines.end())!=QSet<QString>(checked.files.keyBegin(),checked.files.keyEnd()))
        return fail(trText("La liste des fichiers et le catalogue ne correspondent pas."));
    if (exact) {
        QDirIterator entries(checked.root,QDir::AllEntries|QDir::Hidden|QDir::System|QDir::NoDotAndDotDot,QDirIterator::Subdirectories);
        while (entries.hasNext()) {
            const auto path=entries.next();
            if (link(entries.fileInfo()) || (!entries.fileInfo().isDir() && !checked.files.contains(folder.relativeFilePath(path))))
                return fail(trText("Un fichier inconnu est présent dans la mise à jour."));
        }
    }
    result=std::move(checked);
    error.clear();
    return true;
}
}
