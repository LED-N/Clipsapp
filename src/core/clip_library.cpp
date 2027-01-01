#include "clip_library.h"
#include "core/i18n.h"
#include "game_identity.h"
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSaveFile>
#include <QFile>
#include <QSet>
#include <QThread>
#include <QUuid>
#include <algorithm>

namespace clipsapp {
namespace {
QString pathKey(const QString& path) {
    auto key = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
#ifdef Q_OS_WIN
    key = key.toCaseFolded();
#endif
    return key;
}
}
LibraryLabels::LibraryLabels(QString path) : m_path(std::move(path)) {}
bool LibraryLabels::load(QString& error) {
    QFile file(m_path); error.clear(); m_state = {}; m_readable = true;
    if (!file.exists()) return true;
    if (!file.open(QIODevice::ReadOnly) || file.size() > 4 * 1024 * 1024) { error = trText("Classement des clips illisible."); m_readable = false; return false; }
    QJsonParseError parse; const auto document = QJsonDocument::fromJson(file.readAll(), &parse);
    if (parse.error != QJsonParseError::NoError || !document.isObject() || document.object().value("version").toInt() != 1) { error = trText("Classement des clips illisible, fichier conservé."); m_readable = false; return false; }
    const auto games = document.object().value("games").toObject(); const auto favorites = document.object().value("favorites").toArray(); const auto shares = document.object().value("shares").toObject(); const auto origins = document.object().value("origins").toObject();
    if (games.size() > 10000 || favorites.size() > 10000 || shares.size() > 10000 || origins.size() > 10000) { error = trText("Trop de clips classés manuellement."); m_readable = false; return false; }
    for (auto it = games.begin(); it != games.end(); ++it) if (!it.value().toString().isEmpty()) m_state.games.insert(pathKey(it.key()), it.value().toString().left(80));
    for (auto it = origins.begin(); it != origins.end(); ++it) if (!it.value().toString().isEmpty()) m_state.origins.insert(pathKey(it.key()), it.value().toString());
    for (const auto& favorite : favorites) if (!favorite.toString().isEmpty()) m_state.favorites.insert(pathKey(favorite.toString()));
    for (auto it = shares.begin(); it != shares.end(); ++it) {
        const auto link = it.value().toObject(); if (link.value("source").toString().isEmpty()) continue;
        m_state.shares.insert(pathKey(it.key()), {link.value("source").toString(), link.value("limitBytes").toInteger()});
    }
    return true;
}
QString LibraryLabels::gameFor(const QString& clip, const QString& fallback) const { return m_state.games.value(pathKey(clip), fallback); }
bool LibraryLabels::setGame(const QString& clip, const QString& game, QString& error) {
    return setGames({clip}, game, error);
}
QStringList LibraryLabels::gameNames() const {
    auto names = m_state.games.values(); names.removeDuplicates(); names.sort(Qt::CaseInsensitive); return names;
}
bool LibraryLabels::write(State state, QString& error) {
    error.clear();
    if (!m_readable) { error = trText("Le fichier de classement est illisible. Il est conservé sans modification."); return false; }
    if (state.games.size() > 10000 || state.favorites.size() > 10000 || state.shares.size() > 10000 || state.origins.size() > 10000) { error = trText("Le classement manuel est limité à 10 000 clips."); return false; }
    if (!QDir().mkpath(QFileInfo(m_path).absolutePath())) { error = trText("Impossible de créer le dossier de classement."); return false; }
    QJsonObject games, shares, origins; for (auto it = state.games.cbegin(); it != state.games.cend(); ++it) games.insert(it.key(), it.value());
    auto favorites = state.favorites.values(); favorites.sort();
    for (auto it = state.shares.cbegin(); it != state.shares.cend(); ++it) shares.insert(it.key(), QJsonObject{{"source", it.value().source}, {"limitBytes", it.value().limitBytes}});
    for (auto it = state.origins.cbegin(); it != state.origins.cend(); ++it) origins.insert(it.key(), it.value());
    QJsonObject root{{"version", 1}, {"games", games}, {"favorites", QJsonArray::fromStringList(favorites)}, {"shares", shares}};
    if (!origins.isEmpty()) root.insert("origins", origins);
    QSaveFile file(m_path); const auto bytes = QJsonDocument(root).toJson();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) { error = file.errorString(); return false; }
    m_state = std::move(state); return true;
}
bool LibraryLabels::setGames(const QStringList& clips, const QString& game, QString& error) {
    auto state = m_state; const auto value = game.trimmed().left(80);
    for (const auto& clip : clips) {
        const auto key = pathKey(clip);
        if (value.isEmpty()) state.games.remove(key); else state.games.insert(key, value);
    }
    return write(std::move(state), error);
}
bool LibraryLabels::isFavorite(const QString& clip) const { return m_state.favorites.contains(pathKey(clip)); }
bool LibraryLabels::setFavorites(const QStringList& clips, bool favorite, QString& error) {
    auto state = m_state;
    for (const auto& clip : clips) { if (favorite) state.favorites.insert(pathKey(clip)); else state.favorites.remove(pathKey(clip)); }
    return write(std::move(state), error);
}
ShareLink LibraryLabels::shareLink(const QString& copy) const { return m_state.shares.value(pathKey(copy)); }
bool LibraryLabels::setShareLink(const QString& copy, const QString& source, qint64 limitBytes, QString& error) {
    auto state = m_state; state.shares.insert(pathKey(copy), {QFileInfo(source).absoluteFilePath(), limitBytes});
    return write(std::move(state), error);
}
QStringList LibraryLabels::shareCopies(const QString& source) const {
    QStringList copies; const auto key = pathKey(source);
    for (auto it = m_state.shares.cbegin(); it != m_state.shares.cend(); ++it) if (pathKey(it.value().source) == key) copies.append(it.key());
    return copies;
}
void LibraryLabels::carry(State& state, const QString& from, const QString& to) {
    const auto old = pathKey(from), now = pathKey(to); if (old == now) return;
    if (state.games.contains(old)) state.games.insert(now, state.games.take(old));
    if (state.favorites.remove(old)) state.favorites.insert(now);
    if (state.origins.contains(old)) state.origins.insert(now, state.origins.take(old));
    for (auto& link : state.shares) if (pathKey(link.source) == old) link.source = QFileInfo(to).absoluteFilePath();
}
bool LibraryLabels::moveClip(const QString& from, const QString& to, QString& error) {
    auto state = m_state; carry(state, from, to);
    return write(std::move(state), error);
}
bool LibraryLabels::file(const QList<Filed>& files, QString& error) {
    auto state = m_state;
    for (const auto& filed : files) {
        const auto now = pathKey(filed.to);
        // Moved for the first time: the folder it leaves is its origin. Back there, it has none any more.
        if (pathKey(filed.from) != now) { carry(state, filed.from, filed.to); if (!state.origins.contains(now)) state.origins.insert(now, QFileInfo(filed.from).absolutePath()); }
        if (state.origins.contains(now) && pathKey(state.origins.value(now)) == pathKey(QFileInfo(filed.to).absolutePath())) state.origins.remove(now);
        const auto game = filed.game.trimmed().left(80);
        if (game.isEmpty()) state.games.remove(now); else state.games.insert(now, game);
    }
    return write(std::move(state), error);
}
QString LibraryLabels::originOf(const QString& clip) const { return m_state.origins.value(pathKey(clip)); }
bool LibraryLabels::forget(const QStringList& clips, QString& error) {
    auto state = m_state;
    for (const auto& clip : clips) { const auto key = pathKey(clip); state.games.remove(key); state.favorites.remove(key); state.shares.remove(key); state.origins.remove(key); }
    return write(std::move(state), error);
}
QString formatBytes(qint64 bytes) {
    const auto locale = englishUi() ? QLocale(QLocale::English, QLocale::UnitedStates) : QLocale(QLocale::French, QLocale::France);
    if (bytes >= 0 && bytes < 1000) return locale.toString(bytes) + trText(" o");
    if (bytes >= 1000 && bytes < 999500) return locale.toString(bytes / 1000.0, 'f', bytes < 100000 ? 1 : 0) + trText(" ko");
    if (bytes >= 1000000000) return locale.toString(bytes / 1000000000.0, 'f', 1) + trText(" Go");
    return locale.toString(bytes / 1000000.0, 'f', bytes >= 100000000 ? 0 : 1) + trText(" Mo");
}
QString formatLimit(qint64 bytes) {
    if (bytes >= 1000000000 && bytes % 1000000000 == 0) return trText("%1 Go").arg(bytes / 1000000000);
    if (bytes % 1000000 == 0) return trText("%1 Mo").arg(bytes / 1000000);
    return formatBytes(bytes);
}
QString dateGroupTitle(const QDate& day, const QDate& today) {
    if (day == today) return trText("Aujourd’hui");
    const auto locale = englishUi() ? QLocale(QLocale::English, QLocale::UnitedStates) : QLocale(QLocale::French, QLocale::France);
    auto title = locale.toString(day, day.year() == today.year() ? trText("dddd d MMMM") : trText("dddd d MMMM yyyy"));
    if (day == today.addDays(-1)) return trText("Hier · ") + title;
    if (!title.isEmpty()) title[0] = title[0].toUpper();
    return title;
}
ClipRename renameClipFile(const QString& path, const QString& name) {
    const QFileInfo file(path); const auto wanted = name.trimmed();
    if (!file.isFile() || file.isSymLink()) return {{}, trText("Le clip n'est plus disponible.")};
    static const QRegularExpression forbidden(QStringLiteral("[<>:\"/\\\\|?*\\x00-\\x1f]"));
    if (wanted.isEmpty() || wanted.size() > 120 || wanted.contains(forbidden) || wanted.endsWith('.') || wanted.startsWith('.'))
        return {{}, trText("Ce nom ne peut pas servir de nom de fichier.")};
    if (wanted.endsWith(QStringLiteral(".discord"), Qt::CaseInsensitive)) return {{}, trText("Ce nom est réservé aux copies Discord.")};
    const auto target = file.absoluteDir().filePath(wanted + '.' + file.suffix());
    if (target == file.absoluteFilePath()) return {target, {}};
    // A change of letter case only is the same file on Windows, and still a valid rename.
    if (QFileInfo::exists(target) && pathKey(target) != pathKey(path)) return {{}, trText("Un autre clip porte déjà ce nom.")};
    QString error;
    for (int attempt = 0; attempt < 4; ++attempt) {
        QFile source(file.absoluteFilePath());
        if (source.rename(target)) return {target, {}};
        error = source.errorString();
        if (attempt < 3) QThread::msleep(75);
    }
    return {{}, trText("Impossible de renommer le clip : ") + error};
}
QString categoryFolder(const QString& root, const QString& game) {
    const auto name = safeGameFolder(game); const QDir library(root); const auto key = gameKey(name); QString other;
    // « dead by daylight » made by hand is the folder of « Dead by Daylight »: Windows sees one name.
    // « ARK_ Survival Ascended » or « EA SPORTS FC™ 27 », as the game was once named, is the folder of
    // « ARK Survival Ascended » and of « EA SPORTS FC 27 » too: the clips of a game stay together.
    for (const auto& folder : library.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden)) {
        if (folder.compare(name, Qt::CaseInsensitive) == 0) return QDir::cleanPath(library.absoluteFilePath(folder));
        if (other.isEmpty() && !key.isEmpty() && gameKey(folder) == key) other = folder;
    }
    return QDir::cleanPath(library.absoluteFilePath(other.isEmpty() ? name : other));
}
bool isInside(const QString& path, const QString& folder) {
    // A library at the root of a drive, « F:/ », already ends with its separator.
    auto key = pathKey(folder); if (!key.endsWith('/')) key += '/';
    return pathKey(path).startsWith(key) && pathKey(path) != key;
}
bool samePath(const QString& left, const QString& right) { return pathKey(left) == pathKey(right); }
FileMoves moveFiles(const QList<FileMove>& moves) {
    FileMoves result;
    for (const auto& move : moves) {
        const QFileInfo file(move.from); const QDir folder(move.to);
        if (!file.isFile() || file.isSymLink()) { result.errors.append(file.fileName() + trText(" : le fichier n'est plus disponible.")); continue; }
        if (samePath(file.absolutePath(), folder.absolutePath())) continue;
        if (!QDir().mkpath(folder.absolutePath())) { result.errors.append(file.fileName() + trText(" : impossible de créer le dossier « %1 ».").arg(folder.dirName())); continue; }
        // A name already taken in the folder: « Clip (2) », « Clip (3) »… never over another file.
        const auto named = [&](int number) { return folder.absoluteFilePath(number < 2 ? file.fileName() : QStringLiteral("%1 (%2)%3").arg(file.completeBaseName()).arg(number).arg(file.suffix().isEmpty() ? QString() : '.' + file.suffix())); };
        int number = 1; while (QFileInfo::exists(named(number)) && number < 1000) ++number;
        const auto target = named(number);
        if (QFileInfo::exists(target)) { result.errors.append(file.fileName() + trText(" : ce nom est déjà pris dans « %1 ».").arg(folder.dirName())); continue; }
        // A preview still closing its reader may hold the file a moment longer.
        QString error; bool done = false;
        for (int attempt = 0; attempt < 4 && !done; ++attempt) {
            QFile source(file.absoluteFilePath());
            done = source.rename(target);
            if (!done) { error = source.errorString(); if (attempt < 3) QThread::msleep(75); }
        }
        if (done) result.moved.append({file.absoluteFilePath(), QFileInfo(target).absoluteFilePath()});
        else result.errors.append(file.fileName() + " : " + error);
    }
    return result;
}
QString screenshotsDirectory(const QString& libraryPath) { return QDir(libraryPath).filePath(QStringLiteral("Screenshots")); }
bool isImageFile(const QString& path) { return QStringList{"png", "jpg", "jpeg", "webp", "bmp"}.contains(QFileInfo(path).suffix().toLower()); }
QString capturedFileName(const QString& gameFolder, const QString& suffix) {
    return QStringLiteral("%1-%2-%3.%4").arg(gameFolder, QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss-zzz")), QUuid::createUuid().toString(QUuid::Id128).left(8), suffix);
}
namespace {
void scanFiles(const QString& directory, LibraryScan* videos, LibraryScan* images,
               LibraryScan* shares, bool pictureFolder = false) {
    const QDir root(directory);
    if (!root.exists()) return;
    static const QStringList extensions{"mp4","mkv","webm","mov","avi"};
    const auto warning=trText("La bibliothèque est volumineuse. Affichage limité aux premiers fichiers trouvés.");
    QDirIterator it(directory, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    int visited=0;
    while (it.hasNext()) {
        it.next();
        if (++visited>50000) {
            for (auto* scan : {videos,images,shares}) if (scan) scan->warning=warning;
            break;
        }
        const auto info=it.fileInfo();
        const auto suffix=info.suffix().toLower();
        const bool video=extensions.contains(suffix);
        if (!video && (!images || !isImageFile(info.fileName()))) continue;
        const auto path=info.absoluteFilePath();
        auto relative=root.relativeFilePath(path);
        const bool screenshots=!pictureFolder && relative.startsWith(QStringLiteral("Screenshots/"),Qt::CaseInsensitive);
        LibraryScan* out=nullptr;
        if (video) {
            if (info.fileName().endsWith(".discord.mp4",Qt::CaseInsensitive)) out=shares;
            else if (!screenshots) out=videos;
        } else if (screenshots || pictureFolder) {
            out=images;
            if (screenshots) relative.remove(0,relative.indexOf('/')+1);
        }
        if (!out) continue;
        if (out->clips.size()>=10000) { out->warning=warning; continue; }
        const auto game=relative.contains('/')?relative.section('/',0,0):QStringLiteral("Non classé");
        out->clips.append({path, info.completeBaseName(), game, suffix.toUpper(), info.size(), info.lastModified()});
    }
    for (auto* out : {videos,images,shares}) if (out)
        std::sort(out->clips.begin(),out->clips.end(),[](const auto& a, const auto& b) { return a.modified>b.modified; });
}
}
void scanCollections(const QString& directory, LibraryScan& videos, LibraryScan& screenshots, LibraryScan& shares) {
    videos={}; screenshots={}; shares={};
    scanFiles(directory,&videos,&screenshots,&shares);
}
LibraryScan scanLibrary(const QString& directory, bool sharingOnly) {
    LibraryScan result;
    scanFiles(directory,sharingOnly?nullptr:&result,nullptr,sharingOnly?&result:nullptr);
    return result;
}
LibraryScan scanImages(const QString& directory) {
    LibraryScan result;
    scanFiles(directory,nullptr,&result,nullptr,true);
    return result;
}
ClipTrashOperation permanentDeletion() {
    return [](const QString& path, QString& error) {
        // A preview still closing its reader may hold the file a moment longer.
        for (int attempt = 0; attempt < 4; ++attempt) {
            QFile file(path);
            if (file.remove()) return true;
            error = file.errorString();
            if (!QFileInfo::exists(path)) break;
            if (attempt < 3) QThread::msleep(75);
        }
        return false;
    };
}
ClipTrashResult trashClips(const QStringList& paths, ClipTrashOperation operation) {
    ClipTrashResult result; QSet<QString> seen;
    if (!operation) operation = [](const QString& path, QString& error) {
        // A cancelled preview can still be closing its reader. Retry briefly
        // on the worker thread; never fall back to permanent deletion.
        for (int attempt = 0; attempt < 4; ++attempt) {
            QFile file(path);
            if (file.moveToTrash()) return true;
            error = file.errorString();
            if (!QFileInfo::exists(path)) break;
            if (attempt < 3) QThread::msleep(75);
        }
        return false;
    };
    for (const auto& path : paths) {
        const QFileInfo file(path); const auto key = pathKey(path);
        if (seen.contains(key)) continue;
        seen.insert(key);
        QString error;
        if (path.isEmpty() || !file.isFile() || file.isSymLink()) error = trText("Le clip n'est plus disponible ou n'est pas un fichier vidéo local.");
        else if (operation(file.absoluteFilePath(), error)) { result.removed.append(file.absoluteFilePath()); continue; }
        result.errors.append(file.fileName() + " : " + (error.isEmpty() ? trText("Impossible de supprimer le fichier.") : error));
    }
    return result;
}
}
