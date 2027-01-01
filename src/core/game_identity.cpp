#include "game_identity.h"
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
namespace clipsapp {
namespace {
// Programs that fill a screen without being games, by their file name in small letters. A game is
// recognised by what proves it is one; this list only spares the cases where the proof would lie:
// a launcher installed among the games, a player or a browser in full screen.
bool notAGame(const QString& file) {
    static const QSet<QString> programs{
        "clipsapp", "clipsapplab", "clipsappperf", "clipsappperfstudio", "explorer", "applicationframehost", "searchhost", "shellexperiencehost", "startmenuexperiencehost", "textinputhost", "systemsettings", "taskmgr", "lockapp", "dwm",
        "windowsterminal", "powershell", "pwsh", "cmd", "conhost", "notepad", "notepad++", "mspaint", "snippingtool", "screenclippinghost", "photos", "mstsc",
        "chrome", "firefox", "msedge", "msedgewebview2", "brave", "opera", "opera_gx", "vivaldi", "arc", "zen", "librewolf", "waterfox", "thorium", "iexplore",
        "vlc", "mpv", "mpc-hc", "mpc-hc64", "mpc-be", "mpc-be64", "potplayer", "potplayermini", "potplayermini64", "wmplayer", "spotify", "video.ui", "microsoft.media.player",
        "discord", "discordptb", "discordcanary", "slack", "teams", "ms-teams", "zoom", "telegram", "whatsapp", "signal", "claude", "chatgpt",
        "steam", "steamwebhelper", "epicgameslauncher", "epicwebhelper", "battle.net", "eadesktop", "ealauncher", "origin", "upc", "ubisoftconnect", "galaxyclient", "riotclientux", "riotclientservices", "riotclientuxrender", "leagueclientux", "leagueclient", "xboxpcapp", "gamebar",
        "obs64", "obs32", "streamlabs obs", "medal", "devenv", "code", "cursor", "rider64", "idea64", "blender", "photoshop", "winword", "excel", "powerpnt", "onenote", "outlook",
    };
    return programs.contains(file);
}
// The parts of a file name that tell a launcher, a helper or an overlay from the game they come with.
bool besideAGame(const QString& file) {
    static const QRegularExpression words(QStringLiteral("launcher|bootstrap|install|setup|updater|crashreport|crashhandler|crashpad|overlay|helper|anticheat|redist|unrealeditor"));
    return words.match(file).hasMatch();
}
}
QString safeGameFolder(QString name) {
    name.replace(QRegularExpression("[<>:\"/\\\\|?*\\x00-\\x1f]"), "_");
    name = name.left(80).trimmed(); while (name.endsWith('.') || name.endsWith(' ')) name.chop(1);
    if (name.isEmpty() || name == "." || name == "..") name = "Clips";
    if (QRegularExpression("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\\.|$)", QRegularExpression::CaseInsensitiveOption).match(name).hasMatch()) name.prepend('_');
    return name;
}
QString cleanGameName(QString name) {
    static const QRegularExpression marks(QStringLiteral("[\\x{2122}\\x{00AE}\\x{00A9}]")), colon(QStringLiteral("\\s*:\\s+"));
    name.remove(marks); name.replace(colon, QStringLiteral(" "));
    return name.simplified();
}
QString gameKey(const QString& name) {
    QString key; for (const auto letter : name) if (letter.isLetterOrNumber()) key.append(letter.toCaseFolded());
    return key;
}
QString programKey(const QString& path) {
    // « version-2c6fd5e09aaf4cfa », « app-1.0.9269 », « 1.21.4 », « v2.3 », or a long hexadecimal name.
    static const QRegularExpression version(QStringLiteral("^(?:version-[0-9a-f]+|app-[0-9][0-9.]*|v?[0-9]+(?:[._][0-9]+)+(?:[-_.][0-9a-z]+)*|[0-9a-f]{12,})$"));
    auto parts = QDir::cleanPath(QDir::fromNativeSeparators(path)).toCaseFolded().split('/');
    for (int index = 0; index + 1 < parts.size(); ++index) if (version.match(parts[index]).hasMatch()) parts[index] = QStringLiteral("*");
    return parts.join('/');
}
bool installedAsGame(const QString& executable) {
    const auto path = QDir::fromNativeSeparators(executable).toCaseFolded(); const auto file = QFileInfo(path).completeBaseName();
    if (file.isEmpty() || notAGame(file) || besideAGame(file)) return false;
    // The games of Unreal Engine are shipped under this name.
    if (file.endsWith(QLatin1String("-shipping"))) return true;
    static const QStringList places{"/steamapps/common/", "/xboxgames/", "/epic games/", "/riot games/", "/ubisoft game launcher/games/", "/ea games/", "/origin games/", "/gog games/", "/gog galaxy/games/",
                                    "/rockstar games/", "/roblox/versions/", "/minecraft launcher/", "/.minecraft/", "/hoyoplay/games/", "/battle.net/games/", "/wargaming.net/"};
    for (const auto& place : places) if (path.contains(place)) return true;
    return false;
}
QString steamManifestName(const QString& manifest, const QString& installFolder) {
    static const QRegularExpression folder(QStringLiteral("\"installdir\"\\s+\"([^\"]*)\"")), name(QStringLiteral("\"name\"\\s+\"((?:[^\"\\\\]|\\\\.)*)\""));
    const auto installed = folder.match(manifest); if (!installed.hasMatch() || installed.captured(1).compare(installFolder, Qt::CaseInsensitive) != 0) return {};
    auto found = name.match(manifest).captured(1); found.replace(QStringLiteral("\\\""), QStringLiteral("\"")).replace(QStringLiteral("\\\\"), QStringLiteral("\\"));
    return cleanGameName(found);
}
QString gameNameFromApplication(const QString& executable, const QString& title, const QString& product) {
    const auto path = QString(executable).replace('\\', '/'); const auto file = QFileInfo(path).completeBaseName(); const auto program = file.toCaseFolded();
    if (file.isEmpty() || notAGame(program)) return {};
    const auto match = QRegularExpression("/steamapps/common/([^/]+)/", QRegularExpression::CaseInsensitiveOption).match(path);
    if (match.hasMatch()) return cleanGameName(match.captured(1)).left(80);
    auto name = product.trimmed();
    // Prefer the installer's mixed-case spelling only when the entire product name agrees.
    const auto folder = QFileInfo(path).dir().dirName();
    if (!name.isEmpty() && folder.compare(name, Qt::CaseInsensitive) == 0
        && folder != folder.toLower() && folder != folder.toUpper()) name = folder;
    // A game in Java is the Java of its publisher for Windows: only its window says which game it is.
    const bool java = program == QLatin1String("javaw") || program == QLatin1String("java");
    if (name.isEmpty() || java || name.contains("Unreal", Qt::CaseInsensitive) || name.startsWith("UE4", Qt::CaseInsensitive) || name.startsWith("UE5", Qt::CaseInsensitive)) name = title.trimmed();
    // « Minecraft 1.21.4 », « Minecraft* 1.21.4 - Multiplayer (3rd-party Server) »: one game, whatever its version.
    if (java && name.startsWith(QLatin1String("Minecraft"), Qt::CaseInsensitive)) name = QStringLiteral("Minecraft");
    if (name.isEmpty()) name = file;
    name.remove(QRegularExpression("\\s*[-·]\\s*(?:DirectX|DX|Vulkan).*?$", QRegularExpression::CaseInsensitiveOption));
    return cleanGameName(name).left(80);
}
}
