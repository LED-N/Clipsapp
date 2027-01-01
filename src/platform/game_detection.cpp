#include "game_detection.h"
#include "core/i18n.h"
#include "core/game_identity.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <atomic>
#include <algorithm>
#include <functional>
#ifdef Q_OS_WIN
#include "platform/windows_monitors.h"
#include "platform/windows_process.h"
#include <windows.h>
#include <tlhelp32.h>
#include <vector>
#endif
namespace clipsapp {
namespace {
QMutex knowledge;
// The programs the user follows for the automatic replay: games by their own word.
QSet<QString> declared;
// Counts the times that list changed: what was concluded of a program before is asked again.
std::atomic_int declarations{0};
#ifdef Q_OS_WIN
// Reuse the same bounded-frequency read for capture recognition and for
// icons. No installation scan and no application list written to disk.
struct KnownGames {
    QStringList paths;
    QSet<QString> keys;
};
KnownGames knownGames() {
    static QMutex mutex;
    static qint64 readAt=0;
    static KnownGames cached;
    QMutexLocker lock(&mutex);
    const auto now=QDateTime::currentMSecsSinceEpoch();
    if (!readAt || now<readAt || now-readAt>60000) {
        KnownGames found;
        QSettings store(QStringLiteral("HKEY_CURRENT_USER\\System\\GameConfigStore\\Children"),QSettings::NativeFormat);
        for (const auto& child:store.childGroups()) {
            const auto path=store.value(child+QStringLiteral("/MatchedExeFullPath")).toString();
            if (path.isEmpty()) continue;
            found.keys.insert(programKey(path));
            found.paths.append(path);
        }
        cached=std::move(found);
        readAt=now;
    }
    return cached;
}
#endif
}
void declareGames(const QStringList& executables) {
    QSet<QString> keys; for (const auto& path : executables) keys.insert(programKey(path));
    QMutexLocker lock(&knowledge); if (declared != keys) { declared = keys; ++declarations; }
}
GameFacts gameFacts(const QString& executable, const QString& epicManifests) {
    GameFacts facts; const auto path = QDir::cleanPath(QDir::fromNativeSeparators(executable)); const auto key = programKey(path);
    { QMutexLocker lock(&knowledge); if (declared.contains(key)) { facts.game = true; facts.proof = trText("jeu suivi pour le replay automatique"); } }
    // Steam: the manifest of the library names the game installed in this folder of « steamapps/common ».
    static const QRegularExpression steam(QStringLiteral("^(.*/steamapps)/common/([^/]+)/"), QRegularExpression::CaseInsensitiveOption);
    if (const auto found = steam.match(path); found.hasMatch()) {
        facts.game = true; facts.proof = trText("installé par Steam");
        const QDir library(found.captured(1));
        for (const auto& manifest : library.entryList({QStringLiteral("appmanifest_*.acf")}, QDir::Files)) {
            QFile file(library.filePath(manifest)); if (!file.open(QIODevice::ReadOnly) || file.size() > 1048576) continue;
            if (const auto name = steamManifestName(QString::fromUtf8(file.readAll()), found.captured(2)); !name.isEmpty()) { facts.name = name; break; }
        }
        return facts;
    }
    // Epic: one manifest per thing installed. The one launched by this very program names it; otherwise
    // the game installed in the folder the program is in (Fortnite and its editor share theirs).
    if (!epicManifests.isEmpty()) {
        const QDir manifests(epicManifests); const auto folded = path.toCaseFolded(); QString inFolder;
        for (const auto& item : manifests.entryList({QStringLiteral("*.item")}, QDir::Files)) {
            QFile file(manifests.filePath(item)); if (!file.open(QIODevice::ReadOnly) || file.size() > 4194304) continue;
            const auto manifest = QJsonDocument::fromJson(file.readAll()).object();
            auto location = QDir::cleanPath(QDir::fromNativeSeparators(manifest.value(QStringLiteral("InstallLocation")).toString())).toCaseFolded(); if (location.isEmpty() || location == QLatin1String(".")) continue;
            if (!location.endsWith('/')) location += '/';
            if (!folded.startsWith(location)) continue;
            bool listed = false; const auto categories = manifest.value(QStringLiteral("AppCategories")).toArray();
            for (const auto& category : categories) if (category.toString() == QLatin1String("games")) listed = true;
            const auto name = cleanGameName(manifest.value(QStringLiteral("DisplayName")).toString());
            if (QFileInfo(manifest.value(QStringLiteral("LaunchExecutable")).toString()).fileName().compare(QFileInfo(path).fileName(), Qt::CaseInsensitive) == 0) {
                // What Epic itself does not call a game (an editor, a tool) is not one, wherever it is installed.
                facts.name = name; facts.game = listed; facts.proof = listed ? trText("installé par Epic Games") : QString(); facts.settled = true; return facts;
            }
            if (listed && inFolder.isEmpty()) inFolder = name;
        }
        if (!inFolder.isEmpty()) { facts.name = inFolder; facts.game = true; facts.proof = trText("installé par Epic Games"); return facts; }
    }
    if (facts.game) return facts;
    if (installedAsGame(path)) { facts.game = true; facts.proof = trText("installé comme un jeu"); return facts; }
    // The files a game engine or a store leaves beside the program of a game.
    const QFileInfo program(path); const QDir folder(program.absolutePath());
    for (const auto* beside : {"UnityPlayer.dll", "GameAssembly.dll", "steam_api64.dll", "steam_api.dll", "EOSSDK-Win64-Shipping.dll", "Galaxy64.dll"})
        if (folder.exists(QString::fromLatin1(beside))) { facts.game = true; facts.proof = trText("moteur ou magasin de jeux à côté du programme (%1)").arg(QString::fromLatin1(beside)); return facts; }
    if (QFileInfo(folder.filePath(program.completeBaseName() + QStringLiteral("_Data"))).isDir()) { facts.game = true; facts.proof = trText("jeu Unity"); return facts; }
#ifdef Q_OS_WIN
    if (knownGames().keys.contains(key)) { facts.game = true; facts.proof = trText("reconnu comme un jeu par Windows"); }
#endif
    return facts;
}
QString versionProductName(const wchar_t* value, qsizetype count) {
    if (!value || count <= 0) return {};
    qsizetype used = 0;
    while (used < count && value[used] != L'\0') ++used;
    return QString::fromWCharArray(value, used).trimmed();
}
#ifdef Q_OS_WIN
namespace {
QString productName(const QString& path) {
    DWORD unused = 0; const auto* name = reinterpret_cast<LPCWSTR>(path.utf16()); const auto size = GetFileVersionInfoSizeW(name, &unused);
    if (!size || size > 1024 * 1024) return {};
    std::vector<char> data(size); if (!GetFileVersionInfoW(name, 0, size, data.data())) return {};
    struct Translation { WORD language, page; }; Translation* translations = nullptr; UINT bytes = 0;
    if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&translations), &bytes)) return {};
    for (UINT i = 0; i < bytes / sizeof(Translation); ++i) {
        const auto key = QString("\\StringFileInfo\\%1%2\\ProductName").arg(translations[i].language, 4, 16, QLatin1Char('0')).arg(translations[i].page, 4, 16, QLatin1Char('0'));
        wchar_t* value = nullptr; UINT length = 0;
        if (!VerQueryValueW(data.data(), reinterpret_cast<LPCWSTR>(key.utf16()), reinterpret_cast<void**>(&value), &length) || !value) continue;
        const auto start = reinterpret_cast<quintptr>(data.data()), address = reinterpret_cast<quintptr>(value);
        if (address < start || address - start >= size || length > (size - (address - start)) / sizeof(wchar_t)) continue;
        if (const auto product = versionProductName(value, length); !product.isEmpty()) return product;
    }
    return {};
}
// What is known of a program is asked once: its product name, and what proves it is a game.
struct Program { QString product; GameFacts facts; bool system = false; };
Program programOf(const QString& path) {
    static QHash<QString, Program> programs; static QMutex mutex; static int asked = 0;
    const auto key = path.toCaseFolded();
    {
        QMutexLocker lock(&mutex);
        if (const int now = declarations; now != asked) { asked = now; programs.clear(); }
        if (const auto known = programs.constFind(key); known != programs.constEnd()) return *known;
    }
    Program program; program.product = productName(path);
    wchar_t windows[MAX_PATH]; const UINT length = GetWindowsDirectoryW(windows, MAX_PATH);
    program.system = length && QDir::fromNativeSeparators(path).startsWith(QDir::fromNativeSeparators(QString::fromWCharArray(windows, int(length))) + '/', Qt::CaseInsensitive);
    if (!program.system) program.facts = gameFacts(path, QDir(qEnvironmentVariable("ProgramData", QStringLiteral("C:/ProgramData"))).filePath(QStringLiteral("Epic/EpicGamesLauncher/Data/Manifests")));
    QMutexLocker lock(&mutex); if (programs.size() >= 64) programs.clear();
    programs.insert(key, program); return program;
}
}
#endif
QHash<QString,QString> gameIconSources(const QSet<QString>& titles,const QStringList& candidates) {
    QHash<QString,QString> result;
#ifdef Q_OS_WIN
    if (titles.isEmpty()) return result;
    for (const auto& candidate:candidates) {
        const auto path=QDir::toNativeSeparators(candidate);
        if (path.size()<7 || !path.at(0).isLetter() || path.at(1)!=':' || path.at(2)!='\\' ||
            !path.endsWith(".exe",Qt::CaseInsensitive)) continue;
        const QFileInfo file(path);
        const auto stem=gameKey(file.completeBaseName());
        const auto simple=gameKey(gameNameFromApplication(path,{}));
        if (simple.isEmpty()) continue;
        // Don't open unrelated executables. A client such as RobloxPlayerBeta
        // is accepted on a prefix only if its version resource confirms the
        // exact product name. In particular a sequel is not its predecessor.
        const bool exact=titles.contains(simple);
        if (!exact && std::none_of(titles.cbegin(),titles.cend(),[&](const QString& name){
            return name.size()>=4 && stem.startsWith(name);
        })) continue;
        if (GetDriveTypeW(path.left(3).toStdWString().c_str())!=DRIVE_FIXED || !file.isFile()) continue;
        const auto key=exact?simple:gameKey(gameNameFromApplication(path,{},productName(path)));
        if (!key.isEmpty() && titles.contains(key)) result.insert(key,path);
        if (result.size()==titles.size()) break;
    }
#else
    Q_UNUSED(titles); Q_UNUSED(candidates)
#endif
    return result;
}
QHash<QString,QString> gameIconSources(const QSet<QString>& titles) {
#ifdef Q_OS_WIN
    if (!titles.isEmpty()) return gameIconSources(titles,knownGames().paths);
#else
    Q_UNUSED(titles)
#endif
    return {};
}
QString detectCapturedGame(const QString& videoTarget, QString* executable, QString* why) {
#ifdef Q_OS_WIN
    QString path, title; bool chosen = false, wholeScreen = false;
    if (videoTarget.startsWith("window:")) {
        // A window the user chose to capture is named whatever it is.
        const int split = videoTarget.indexOf('|', 7); if (split < 0) return {};
        path = videoTarget.mid(7, split - 7); title = videoTarget.mid(split + 1); chosen = true;
    } else if (videoTarget.startsWith("screen:")) {
        const auto window = GetForegroundWindow(); if (!window || !IsWindowVisible(window) || IsIconic(window)) return {};
        DWORD pid = 0; GetWindowThreadProcessId(window, &pid); if (pid == GetCurrentProcessId()) return {};
        // The window of the game fills the screen being captured: the one chosen, or the one that stands in for it while it is gone.
        const auto screens = captureCandidates(videoTarget, windowsMonitors()); MONITORINFOEXW monitor{}; monitor.cbSize = sizeof(monitor);
        if (screens.isEmpty() || MonitorFromWindow(window, MONITOR_DEFAULTTONULL) != screens.first().handle || !GetMonitorInfoW(static_cast<HMONITOR>(screens.first().handle), &monitor)) return {};
        RECT rect{}; if (!GetWindowRect(window, &rect)) return {};
        const LONG width = monitor.rcMonitor.right - monitor.rcMonitor.left, height = monitor.rcMonitor.bottom - monitor.rcMonitor.top;
        if (rect.right - rect.left < width * .6 || rect.bottom - rect.top < height * .6) return {};
        // In full screen as games are: over the whole screen, taskbar included, without a title bar.
        wholeScreen = rect.left <= monitor.rcMonitor.left && rect.top <= monitor.rcMonitor.top && rect.right >= monitor.rcMonitor.right && rect.bottom >= monitor.rcMonitor.bottom
            && (GetWindowLongPtrW(window, GWL_STYLE) & WS_CAPTION) != WS_CAPTION;
        path = processPath(pid); if (path.isEmpty()) return {};
        wchar_t caption[1024]; const int count = GetWindowTextW(window, caption, 1024); title = QString::fromWCharArray(caption, count);
    } else return {};
    const auto program = programOf(path);
    auto name = gameNameFromApplication(path, title, program.product); if (name.isEmpty()) return {};
    // On a screen, a program is a game by what proves it; without proof, only in true full screen, and
    // never a program of Windows nor one its store says is not a game. A large window alone proves nothing:
    // it made a « game » of every program left open over a clip.
    if (!chosen && !program.facts.game && (!wholeScreen || program.system || program.facts.settled)) return {};
    if (!program.facts.name.isEmpty()) name = program.facts.name.left(80);
    if (executable) *executable = path;
    if (why) *why = chosen ? trText("fenêtre choisie") : program.facts.game ? program.facts.proof : trText("en plein écran, sans autre preuve");
    return name;
#else
    Q_UNUSED(videoTarget); Q_UNUSED(executable); Q_UNUSED(why); return {};
#endif
}
namespace {
QString processIdentity(const QString& path) { return QDir::cleanPath(QDir::fromNativeSeparators(path)).toCaseFolded(); }
// Every process whose executable is one of these, with its identifier and how it was recognised.
// "exact": by its full path alone; otherwise a folder that only names a version may differ.
void eachProcess(const QStringList& executables, bool exact, const std::function<void(qint64, const QString&)>& found) {
    const auto identity = [exact](const QString& path) { return exact ? processIdentity(path) : programKey(path); };
    QSet<QString> wanted, names;
    for (const auto& path : executables) { wanted.insert(identity(path)); names.insert(QFileInfo(processIdentity(path)).fileName()); }
    if (wanted.isEmpty()) return;
#ifdef Q_OS_WIN
    // The list of processes only gives their file names; the full path is asked for those that match.
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W entry{}; entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) do {
        if (!names.contains(QString::fromWCharArray(entry.szExeFile).toCaseFolded())) continue;
        const auto executable = processPath(entry.th32ProcessID); if (executable.isEmpty()) continue;
        const auto path = identity(executable);
        if (wanted.contains(path)) found(qint64(entry.th32ProcessID), path);
    } while (Process32NextW(snapshot, &entry));
    CloseHandle(snapshot);
#else
    for (const auto& process : QDir(QStringLiteral("/proc")).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool number = false; const auto pid = process.fileName().toLongLong(&number); if (!number) continue;
        const auto path = identity(QFileInfo(process.filePath() + QStringLiteral("/exe")).symLinkTarget());
        if (wanted.contains(path)) found(pid, path);
    }
#endif
}
}
QStringList runningPrograms(const QStringList& executables) {
    QHash<QString, QString> written; for (const auto& path : executables) written.insert(programKey(path), path);
    QStringList running;
    eachProcess(executables, false, [&](qint64, const QString& path) { const auto original = written.value(path); if (!running.contains(original)) running.append(original); });
    return running;
}
QList<qint64> programProcesses(const QString& executable) {
    QList<qint64> processes; eachProcess({executable}, true, [&](qint64 pid, const QString&) { processes.append(pid); }); return processes;
}
}
