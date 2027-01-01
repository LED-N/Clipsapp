#include "update.h"
#include "core/i18n.h"
#include "install_package.h"
#include <QRegularExpression>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <algorithm>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QTemporaryFile>

namespace clipsapp {
namespace {
// Where a release lists its files: with its libraries since 0.8.3, beside the executable before.
const char* const manifestName = "runtime/manifest.txt";
const char* const earlierManifestName = "manifest.txt";
// A manifest lists the files of a release, one relative path per line. Anything else is not followed.
QSet<QString> readManifest(const QString& directory) {
    QSet<QString> files; QFile file(QDir(directory).filePath(manifestName));
    if (!file.exists()) file.setFileName(QDir(directory).filePath(earlierManifestName));
    if (!plainPath(file.fileName()) || !file.open(QIODevice::ReadOnly) || file.size()>1024*1024) return files;
    for (const auto& raw : file.readAll().split('\n')) {
        const auto path = QDir::fromNativeSeparators(QString::fromUtf8(raw).trimmed());
        if (path.isEmpty() || QDir::isAbsolutePath(path) || path.contains(QLatin1Char(':')) || path.split('/').contains(QStringLiteral("..")) || path.startsWith(QStringLiteral(".update"))) continue;
        if (QDir::cleanPath(path)!=path || path=="." || path.contains(QChar::Null)) continue;
        files.insert(path);
    }
    return files;
}
// The folders that held these files, deepest first, removed when nothing is left in them. A folder
// with anything else in it, the user's own files included, stays.
void removeEmptiedFolders(const QString& installDirectory, const QSet<QString>& files) {
    QSet<QString> folders;
    for (auto relative : files) while (relative.contains('/')) { relative = relative.section('/', 0, -2); folders.insert(relative); }
    auto ordered = folders.values(); std::sort(ordered.begin(), ordered.end(), [](const QString& left, const QString& right) { return left.count('/') > right.count('/'); });
    const QDir install(installDirectory);
    for (const auto& folder : ordered)
        if (plainPath(install.filePath(folder))) install.rmdir(folder);
}
struct Move { QString from, to; };
bool move(const QString& from, const QString& to, QList<Move>& done) {
    if (!plainPath(from) || !plainPath(to) || !QDir().mkpath(QFileInfo(to).absolutePath()) ||
        !QFile::rename(from,to)) return false;
    done.append({from, to}); return true;
}
}
QString updateAssetSuffix() {
#ifdef Q_OS_WIN
    return QStringLiteral("-windows-x64.zip");
#else
    return QStringLiteral("-linux-x64.tar.gz");
#endif
}
QUrl latestReleaseUrl(const QString& repository) {
    const auto parts = repository.trimmed().split('/'); if (parts.size() != 2 || parts[0].isEmpty() || parts[1].isEmpty()) return {};
    return QUrl(QStringLiteral("https://api.github.com/repos/%1/%2/releases/latest").arg(parts[0], parts[1]));
}
QVersionNumber versionOfTag(const QString& tag) {
    auto text = tag.trimmed(); if (text.startsWith('v', Qt::CaseInsensitive)) text.remove(0, 1);
    qsizetype suffix = 0; const auto version = QVersionNumber::fromString(text, &suffix);
    // "0.8.1-beta" is not 0.8.1: a tag with anything after its numbers is not a version to install.
    return suffix == text.size() ? version : QVersionNumber();
}
bool newerVersion(const QVersionNumber& candidate, const QVersionNumber& current) { return QVersionNumber::compare(candidate.normalized(), current.normalized()) > 0; }
std::optional<UpdateInfo> parseRelease(const QByteArray& json, const QString& assetSuffix, QString& error) {
    QJsonParseError problem; const auto document = QJsonDocument::fromJson(json, &problem);
    if (!document.isObject()) { error = trText("Réponse de GitHub illisible."); return {}; }
    const auto release = document.object();
    if (release.value("draft").toBool() || release.value("prerelease").toBool()) { error = trText("La dernière publication n'est pas une version finale."); return {}; }
    UpdateInfo info; info.version = versionOfTag(release.value("tag_name").toString());
    if (info.version.isNull()) { error = trText("La dernière publication n'a pas de numéro de version."); return {}; }
    info.title = release.value("name").toString().trimmed(); info.notes = release.value("body").toString().trimmed(); info.page = QUrl(release.value("html_url").toString());
    for (const auto& value : release.value("assets").toArray()) {
        const auto asset = value.toObject(); const auto name = asset.value("name").toString();
        if (!name.endsWith(assetSuffix, Qt::CaseInsensitive) || asset.value("state").toString(QStringLiteral("uploaded")) != QStringLiteral("uploaded")) continue;
        info.fileName = QFileInfo(name).fileName(); info.download = QUrl(asset.value("browser_download_url").toString()); info.bytes = asset.value("size").toInteger();
        const auto digest = asset.value("digest").toString(); if (digest.startsWith(QStringLiteral("sha256:"))) info.sha256 = digest.mid(7).toLatin1().toLower();
        break;
    }
    if (!info.download.isValid() || info.fileName.isEmpty() || info.bytes <= 0) { error = trText("La version %1 n'a pas d'archive pour ce système.").arg(info.version.toString()); return {}; }
    return info;
}
bool trustedDownload(const QUrl& download, const QString& repository) {
    return download.scheme() == QStringLiteral("https") && download.host().compare(QStringLiteral("github.com"), Qt::CaseInsensitive) == 0
        && !repository.isEmpty() && download.path().startsWith(QStringLiteral("/%1/releases/download/").arg(repository), Qt::CaseInsensitive);
}
QString updateWorkDirectory(const QString& installDirectory) { return QDir(installDirectory).filePath(QStringLiteral(".update")); }
bool canUpdateInPlace(const QString& installDirectory) {
    // Asking the file system is the only sure answer: a folder under Program Files says yes and then refuses.
    QTemporaryFile probe(QDir(installDirectory).filePath(QStringLiteral(".update-check-XXXXXX"))); return probe.open();
}
QString stagedRoot(const QString& unpackedDirectory, const QString& executableName) {
    const QDir directory(unpackedDirectory); if (directory.exists(executableName)) return directory.absolutePath();
    const auto inner = directory.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (inner.size() == 1 && QDir(directory.filePath(inner.first())).exists(executableName)) return directory.filePath(inner.first());
    return {};
}
bool applyUpdate(const QString& stagedDirectory, const QString& installDirectory, const QString& executableName, QString& error) {
    const QDir staged(stagedDirectory), install(installDirectory);
    if (stagedDirectory.isEmpty() || !staged.exists(executableName)) { error = trText("L'archive ne contient pas %1.").arg(executableName); return false; }
    if (!plainPath(staged.absolutePath()) || !plainPath(install.absolutePath()) ||
        !plainPath(updateWorkDirectory(installDirectory)) || containsPath(staged.absolutePath(),install.absolutePath())) {
        error=trText("Dossier de mise à jour incompatible."); return false;
    }
    // What the version in place shipped, read before anything moves: the new list may take its place.
    const auto previous = readManifest(install.absolutePath());
    QStringList incoming; QDirIterator walk(staged.absolutePath(), QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (walk.hasNext()) { const auto relative = staged.relativeFilePath(walk.next()); if (!relative.startsWith(QStringLiteral(".update"))) incoming.append(relative); }
    const QDir aside(QDir(updateWorkDirectory(installDirectory)).filePath(QStringLiteral("old-%1").arg(QDateTime::currentMSecsSinceEpoch())));
    if (!plainPath(aside.path()) || aside.exists()) {error=trText("Destination de mise à jour indisponible.");return false;}
    // Old releases tracked their own files in the manifest too. A user
    // file at the same path as a newly shipped dependency must survive.
    for (const auto& relative:incoming) {
        const auto target=install.filePath(relative);
        if (!plainPath(staged.filePath(relative)) || !plainPath(target) ||
            (QFileInfo::exists(target) && !previous.contains(relative))) {
            error=trText("Un fichier existant empêche la mise à jour. ")+relative; return false;
        }
    }
    QList<Move> done;
    const auto undo = [&](const QString& what) {
        bool restored=true;
        for (auto step = done.crbegin(); step != done.crend(); ++step) restored&=QFile::rename(step->to,step->from);
        if (!restored) {
            error=trText("Restauration incomplète. Les fichiers sont dans ")+QDir::toNativeSeparators(aside.path());
            return false;
        }
        removeEmptiedFolders(aside.path(),previous);
        QDir().rmdir(aside.path());
        error = trText("%1 n'a pas pu être remplacé. La version actuelle est restée en place.").arg(QDir::toNativeSeparators(what)); return false;
    };
    for (const auto& relative : incoming) {
        const auto target = install.filePath(relative);
        if (QFileInfo::exists(target) && !move(target, aside.filePath(relative), done)) return undo(relative);
        if (!move(staged.filePath(relative), target, done)) return undo(relative);
    }
    // Files the previous version shipped and this one no longer does are set aside too. Anything else in the folder is not ours to touch.
    QSet<QString> kept; for (const auto& relative : incoming) kept.insert(relative.toLower());
    for (const auto& relative : previous) {
        if (kept.contains(relative.toLower()) || !QFileInfo(install.filePath(relative)).isFile()) continue;
        if (!move(install.filePath(relative), aside.filePath(relative), done)) return undo(relative);
    }
    // A version that arranges its files otherwise leaves no empty folder behind.
    removeEmptiedFolders(install.absolutePath(), previous);
    return true;
}
void clearUpdateLeftovers(const QString& installDirectory,const QString& library) {
    const QDir work(updateWorkDirectory(installDirectory));
    if (!work.exists() || !plainPath(work.path()) || containsPath(work.path(),library)) return;
    // Never delete .update recursively. An older portable installation
    // may share its folder with personal files. Accept only old application
    // paths from a manifest, and keep directories that contain anything else.
    static const QRegularExpression stamp("^old-[0-9]{1,16}\\z");
    static const QRegularExpression flat(
        "^(?:(?:[A-Za-z0-9_+-]+/)*[A-Za-z0-9_+.-]+\\.dll|ffmpeg\\.exe|deep-filter\\.exe|"
        "third_party/licenses/[A-Za-z0-9_+.-]+\\.(?:txt|json)|THIRD_PARTY\\.md|README\\.md|CHANGELOG\\.md)\\z");
    for (const auto& name:work.entryList(QDir::Dirs|QDir::NoSymLinks|QDir::NoDotAndDotDot)) {
        const QDir old(work.filePath(name));
        if (!stamp.match(name).hasMatch() || !plainPath(old.path())) continue;
        const auto list=readManifest(old.path());
        const QString manifest=old.exists(manifestName)?manifestName:earlierManifestName;
        if (!list.contains(manifest)) continue;
        QSet<QString> owned;
        bool clean=true;
        for (const auto& file:list) {
            if (file==manifest) continue;
            if (!installFileName(file,"Clipsapp") && file!="Desinstaller Clipsapp.bat" &&
                !(manifest==earlierManifestName && !file.contains("..") && flat.match(file).hasMatch())) continue;
            const auto path=old.filePath(file);
            if (!plainPath(path)) {clean=false; continue;}
            owned.insert(file);
            if (QFileInfo::exists(path) && !QFile::remove(path)) clean=false;
        }
        if (clean && plainPath(old.filePath(manifest))) QFile::remove(old.filePath(manifest));
        owned.insert(manifest);
        removeEmptiedFolders(old.path(),owned);
        removeEmptiedFolders(installDirectory,owned);
        QDir().rmdir(old.path());
    }
    // Older versions unpacked releases into new/. Prune empty folders
    // left by a successful move. New downloads use private temporary dirs.
    const QDir unpacked(work.filePath("new"));
    if (unpacked.exists() && plainPath(unpacked.path())) {
        auto files=readManifest(installDirectory);
        removeEmptiedFolders(unpacked.path(),files);
        for (const auto& group:unpacked.entryList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks)) {
            const auto inner=unpacked.filePath(group);
            if (plainPath(inner)) { removeEmptiedFolders(inner,files); QDir().rmdir(inner); }
        }
        QDir().rmdir(unpacked.path());
    }
    if (plainPath(work.filePath("download"))) work.rmdir("download");
    QDir().rmdir(work.path());
}
bool publishedCopy(const QString& installDirectory) { return QFile::exists(QDir(installDirectory).filePath(manifestName)) || QFile::exists(QDir(installDirectory).filePath(earlierManifestName)); }
}
