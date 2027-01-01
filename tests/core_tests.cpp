#include "core/variant.h"
#include <QtTest>
#ifdef Q_OS_WIN
#include "platform/windows_monitors.h"
#endif
#include "core/capture_pace.h"
#include "capture/frame_retry.h"
#include "capture/frame_queue.h"
#include "core/diagnostic.h"
#include <QDate>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include "core/config_store.h"
#include "core/clip_library.h"
#include "core/replay_buffer.h"
#include "core/audio_routing.h"
#include "core/game_identity.h"
#include "core/update.h"
#include "media/clip_edit.h"
#include "platform/start_menu.h"
#include "core/app_log.h"
#include "core/auto_replay.h"
#include "platform/crash_report.h"
#include "platform/folder_watch.h"
#include "platform/game_detection.h"
#include "platform/login_start.h"
#include "platform/uninstall.h"
#include <QSettings>
#include <QSignalSpy>
#include <QUuid>

using namespace clipsapp;
#ifdef Q_OS_WIN
namespace {
// A distinct mock Run key per test. Never touch the real autostart key or
// another test's values, even when separate builds run concurrently.
struct LoginFixture {
    const QString key = "Clipsapp-tests-" + QUuid::createUuid().toString(QUuid::Id128);
    const QString location = "HKEY_CURRENT_USER\\Software\\" + key + "\\Run";
    ~LoginFixture() { QSettings("HKEY_CURRENT_USER\\Software", QSettings::NativeFormat).remove(key); }
};
}
#endif
class CoreTests final : public QObject {
    Q_OBJECT
private slots:
    void frameQueueBoundsMemoryAndDrainsInOrder() {
        FrameQueue<int> queue;
        int first = 1, second = 2, third = 3, item = 0;
        QVERIFY(queue.push(first));
        QVERIFY(queue.push(second));
        QVERIFY(queue.push(third));
        QCOMPARE(third, 1);
        queue.finish();
        QVERIFY(!queue.push(first));
        QVERIFY(queue.take(item)); QCOMPARE(item, 2);
        QVERIFY(queue.take(item)); QCOMPARE(item, 3);
        QVERIFY(!queue.take(item));
        CapturePace before, after;
        after.queued = 130; after.queueUs = 1300; after.queueLate = 1;
        after.queueDrops = 3; after.sourceMisses = 2; after.lost = 5;
        before.merge(after);
        QCOMPARE(before.queued,130); QCOMPARE(before.queueUs,1300);
        QCOMPARE(before.queueLate,1); QCOMPARE(before.queueDrops,3); QCOMPARE(before.sourceMisses,2);
        QVERIFY(paceVerdict(before).contains("file vidéo"));
    }
    void frameRetryOnlyWaitsWithHeadroom() {
        FrameRetry disabled(144, false), low(30, true), trial(144, true);
        FrameRetry sixty(60, true);
        for (int i=0; i<3; ++i) sixty.submitted(true,false,2000);
        QCOMPARE(sixty.waitUs(200),350);
        sixty.completed(false,600);
        QCOMPARE(sixty.waitUs(100),0);
        for (auto* controller : {&disabled, &low, &trial}) {
            QCOMPARE(controller->waitUs(0),0);
            for (int i=0; i<3; ++i) controller->submitted(true,false,1200);
        }
        QCOMPARE(disabled.waitUs(0),0); QCOMPARE(low.waitUs(0),0);
        QCOMPARE(trial.waitUs(200),350); QCOMPARE(trial.waitUs(700),150);
        QCOMPARE(trial.waitUs(850),0);
        trial.completed(false,600);
        for (int i=0; i<7; ++i) { trial.submitted(true,false,800); QCOMPARE(trial.waitUs(0),0); }
        trial.submitted(true,false,800); QCOMPARE(trial.waitUs(0),350);
        trial.submitted(true,true,800);
        for (int i=0; i<29; ++i) { trial.submitted(true,false,1000); QCOMPARE(trial.waitUs(0),0); }
        trial.submitted(true,false,1000); QCOMPARE(trial.waitUs(0),350);
        trial.submitted(true,false,6000); QCOMPARE(trial.waitUs(0),0);
    }
    void distinguishesRepeatedImagesFromMissedDeadlines() {
        CapturePace pace;
        for (int i=0; i<144; ++i) pace.add(144,0,20,50,5,0,i%6==5);
        QCOMPARE(pace.fps(144),144.);
        QCOMPARE(pace.freshFps(144),120.);
        QCOMPARE(pace.lost,0);
        QVERIFY(paceVerdict(pace).isEmpty());
        // A high cost that lost nothing must not outweigh an actual late wake.
        pace.add(144,0,0,9500,0,0,false);
        CapturePace late;
        late.add(144,18000,0,0,0,2,false);
        pace.merge(late);
        QVERIFY(paceVerdict(pace).contains("réveillé"));
        QCOMPARE(pace.missed[CapturePace::Wake],2);
        QCOMPARE(pace.missed[CapturePace::Encode],0);
        CapturePace rare; rare.images = 9999; rare.lost = 1;
        QVERIFY(paceSummary(rare).contains("0,010 %"));
    }
    void videoPagesStayReadableAfterRotationAndClear() {
        VideoPages pages;
        ReplayBuffer buffer(60000000, 32000000);
        QList<QByteArray> expected;
        for (int i=0; i<38; ++i) {
            EncodedPacket packet;
            packet.ptsUs = packet.dtsUs = i*10000;
            packet.durationUs = 10000; packet.keyframe = i == 0;
            const QByteArray bytes(i == 12 ? 540000 : i == 14 ? 1048576 : i == 16 ? 1048577 : 100003 + i*2001, char(i+1));
            pages.store(packet,bytes.constData(),int(bytes.size()));
            QCOMPARE(packet.bytes(),bytes.size());
            if (i==16) QVERIFY(!packet.file); else QVERIFY(packet.file);
            buffer.push(packet); expected.append(bytes);
        }
        auto pinned = buffer;
        pages.clear(); buffer.clear();
        const auto snapshot = pinned.snapshot();
        QCOMPARE(snapshot.packets.size(),expected.size());
        for (int i=0; i<expected.size(); ++i) {
            const auto& packet = snapshot.packets.at(i);
            QByteArray destination(packet.bytes(),Qt::Uninitialized);
            packet.copyTo(destination.data());
            QCOMPARE(destination,expected.at(i));
            QCOMPARE(packet.payload(),expected.at(i));
        }
    }
    // The bookmarks keep a shortcut of their own; a trial copy starts from the settings of Clipsapp.
    void bookmarksKeepTheirOwnShortcutAndATrialCopyStartsFromTheSettingsOfClipsapp() {
        QVERIFY(!lab()); QCOMPARE(appName(), QStringLiteral("Clipsapp")); QCOMPARE(appKey(), QStringLiteral("Clipsapp"));
        auto config = AppConfig::defaults(); QVERIFY2(config.validationErrors().isEmpty(), qPrintable(config.validationErrors().join(QLatin1Char(' '))));
        // A key another action already has cannot set bookmarks too.
        config.bookmarkHotkey = config.recordHotkey; QVERIFY(!config.validationErrors().isEmpty()); config.bookmarkHotkey = "Ctrl+Alt+F8"; QVERIFY(config.validationErrors().isEmpty());
        auto json = config.toJson(); QCOMPARE(json.value("bookmarks").toObject().value("hotkey").toString(), QStringLiteral("Ctrl+Alt+F8"));
        // Settings that never heard of bookmarks give them the first of their keys that is free.
        json.remove("bookmarks"); auto recording = json.value("recording").toObject(); recording.insert("hotkey", "Ctrl+Alt+F8"); json.insert("recording", recording);
        AppConfig read; QString error; QVERIFY2(AppConfig::fromJson(json, read, error), qPrintable(error)); QCOMPARE(read.bookmarkHotkey, QStringLiteral("Ctrl+Alt+F7"));
        // A folder of settings that has none takes those of another, without what ties a copy to the system.
        QTemporaryDir from, to; QVERIFY(from.isValid() && to.isValid());
        config.launchAtLogin = true; config.startMenuShortcut = true; config.autoReplay = "launch"; config.playbackVolume = 37; QVERIFY2(ConfigStore(from.path()).save(config, error), qPrintable(error));
        { QFile tags(QDir(from.path()).filePath("library-tags.json")); QVERIFY(tags.open(QIODevice::WriteOnly)); tags.write("{}"); }
        QVERIFY(seedSettings(from.path(), to.path())); QVERIFY(QFile::exists(QDir(to.path()).filePath("library-tags.json")));
        AppConfig seeded; QVERIFY2(ConfigStore(to.path()).load(seeded, error), qPrintable(error));
        QCOMPARE(seeded.playbackVolume, 37); QVERIFY(!seeded.launchAtLogin); QVERIFY(!seeded.startMenuShortcut); QCOMPARE(seeded.autoReplay, QStringLiteral("off"));
        // Once it has its own, they are left alone; and nothing is made up where there is nothing to take.
        QVERIFY(!seedSettings(from.path(), to.path())); QTemporaryDir empty, fresh; QVERIFY(!seedSettings(empty.path(), fresh.path())); QVERIFY(!QFile::exists(ConfigStore(fresh.path()).filePath()));
    }
    void gameProductNamesKeepTheirLastCharacter() {
        const wchar_t raw[] = {L'X', L'2'};
        QCOMPARE(versionProductName(raw, 2), QString("X2"));
        QCOMPARE(versionProductName(raw, 1), QString("X"));
        QCOMPARE(versionProductName(L"X2", 3), QString("X2"));
        QCOMPARE(versionProductName(L"X2\0other", 8), QString("X2"));
        QCOMPARE(versionProductName(L"Jeu \u00c9", 5), QStringLiteral("Jeu \u00c9"));
        QVERIFY(versionProductName(nullptr, 0).isEmpty());
        const auto product = versionProductName(L"Escape From Tarkov", 18);
        QCOMPARE(product, QString("Escape From Tarkov"));
        QCOMPARE(gameNameFromApplication("E:/Games/Escape from Tarkov/EscapeFromTarkov.exe", {}, product), QString("Escape from Tarkov"));
        QCOMPARE(gameNameFromApplication("D:/Games/Other/Game.exe", {}, product), product);
        QCOMPARE(gameNameFromApplication("D:/Games/game name/game.exe", {}, "Game Name"), QString("Game Name"));
    }
    void gameIdentityUsesLocalNamesAndSafeWindowsFolders() {
        QCOMPARE(gameNameFromApplication("D:/Steam/steamapps/common/ARC Raiders/Game/Binaries/Win64/Game-Win64-Shipping.exe", "Unreal", "UE5Game"), QString("ARC Raiders"));
        QCOMPARE(gameNameFromApplication("D:/Games/Custom.exe", "Ma partie · DX12", "Unreal Engine"), QString("Ma partie"));
        QVERIFY(gameNameFromApplication("C:/Discord/Discord.exe", "Discord").isEmpty());
        // The programs that made folders of their own in a library of clips are no games; nor are browsers under another name.
        for (const auto* program : {"C:/Program Files/Notepad++/notepad++.exe", "C:/Users/x/AppData/Local/AnthropicClaude/claude.exe", "C:/Users/x/AppData/Local/imput/Helium/Application/chrome.exe", "C:/Windows/SystemSettings.exe", "C:/Riot Games/Riot Client/UX/RiotClientUx.exe"})
            QVERIFY2(gameNameFromApplication(program, "Fenêtre", "Produit").isEmpty(), program);
        // The marks of a publisher and a colon never reach a folder; a game in Java is named by its window.
        QCOMPARE(gameNameFromApplication("D:/Games/FC27.exe", "", QString::fromUtf8("EA SPORTS FC\u2122 27")), QString("EA SPORTS FC 27"));
        QCOMPARE(gameNameFromApplication("D:/Games/ark.exe", "ARK: Survival Ascended", ""), QString("ARK Survival Ascended"));
        QCOMPARE(gameNameFromApplication("C:/Program Files (x86)/Minecraft Launcher/runtime/java-runtime-delta/bin/javaw.exe", "Minecraft* 1.21.4 - Multiplayer (3rd-party Server)", "OpenJDK Platform binary"), QString("Minecraft"));
        QCOMPARE(cleanGameName(QString::fromUtf8("Tom Clancy's Rainbow Six\u00AE Siege")), QString("Tom Clancy's Rainbow Six Siege")); QCOMPARE(cleanGameName("  Dead   by Daylight "), QString("Dead by Daylight"));
        QCOMPARE(gameKey("ARK_ Survival Ascended"), gameKey("ARK: Survival ascended")); QVERIFY(gameKey("ARC Raiders") != gameKey("ARK Raiders")); QVERIFY(gameKey("::: ").isEmpty());
        // A program is followed from one update to the next: the folder of a version does not count, the others do.
        QCOMPARE(programKey("C:\\Program Files\\Roblox\\Versions\\version-2c6fd5e09aaf4cfa\\RobloxPlayerBeta.exe"), programKey("c:/program files/roblox/versions/version-8d7a1009c17e4ff8/RobloxPlayerBeta.exe"));
        QCOMPARE(programKey("D:/Games/Launcher/app-1.0.9269/Game.exe"), programKey("D:/Games/Launcher/app-1.0.9301/Game.exe")); QCOMPARE(programKey("D:/Jeu/1.21.4/jeu.exe"), programKey("D:/Jeu/1.22/jeu.exe"));
        QVERIFY(programKey("D:/Steam/steamapps/common/Half-Life 2/hl2.exe") != programKey("D:/Steam/steamapps/common/Portal 2/hl2.exe")); QVERIFY(programKey("D:/Jeu/2077/jeu.exe") != programKey("D:/Jeu/2078/jeu.exe"));
        QCOMPARE(programKey("D:/Jeu/version-12ab/"), QString("d:/jeu/version-12ab"));
        // Where and how a program is installed says it is a game; a launcher or an overlay beside one is not.
        for (const auto* game : {"E:/SteamLibrary/steamapps/common/Dead by Daylight/DeadByDaylight.exe", "E:/Epic Games/Fortnite/FortniteGame/Binaries/Win64/FortniteClient-Win64-Shipping.exe", "C:/XboxGames/Forza Horizon 5/Content/ForzaHorizon5.exe", "C:/Riot Games/VALORANT/live/VALORANT.exe",
                                 "D:/Ailleurs/Jeu/Binaries/Win64/Jeu-Win64-Shipping.exe", "C:/Program Files/Roblox/Versions/version-2c6f/RobloxPlayerBeta.exe", "C:/Program Files (x86)/Minecraft Launcher/runtime/java-runtime-delta/bin/javaw.exe"})
            QVERIFY2(installedAsGame(game), game);
        for (const auto* other : {"C:/Program Files/Notepad++/notepad++.exe", "C:/Program Files/Epic Games/Launcher/Portal/Binaries/Win64/EpicGamesLauncher.exe", "C:/Program Files (x86)/Epic Games/Epic Online Services/EOSOverlayRenderer-Win64-Shipping.exe",
                                  "E:/Epic Games/Fortnite/FortniteGame/Binaries/Win64/FortniteLauncher.exe", "E:/Epic Games/Fortnite/FortniteGame/Binaries/Win64/UnrealEditorFortnite-Win64-Shipping.exe", "C:/Rockstar Games/Launcher/Launcher.exe", "D:/Outils/Montage.exe"})
            QVERIFY2(!installedAsGame(other), other);
        // The manifest of Steam names the game of its own folder, and of no other.
        const QString manifest = QString::fromUtf8("\"AppState\"\n{\n\t\"appid\"\t\t\"730\"\n\t\"name\"\t\t\"Counter-Strike 2\"\n\t\"StateFlags\"\t\t\"4\"\n\t\"installdir\"\t\t\"Counter-Strike Global Offensive\"\n}\n");
        QCOMPARE(steamManifestName(manifest, "counter-strike global offensive"), QString("Counter-Strike 2")); QVERIFY(steamManifestName(manifest, "Portal 2").isEmpty()); QVERIFY(steamManifestName("", "Portal 2").isEmpty());
        QCOMPARE(safeGameFolder("../ARC: Raiders. "), QString(".._ARC_ Raiders")); QCOMPARE(safeGameFolder("CON"), QString("_CON")); QCOMPARE(safeGameFolder(".."), QString("Clips"));
        auto config = AppConfig::defaults(); config.profiles.first().gameName = "ARC Raiders"; config.profiles.first().detectGame = false;
        AppConfig loaded; QString error;
        auto legacy = config.toJson(); legacy.remove("gameFilingVersion");
        QVERIFY(AppConfig::fromJson(legacy, loaded, error));
        QVERIFY(loaded.profiles.first().gameName.isEmpty()); QVERIFY(loaded.profiles.first().detectGame);
        QVERIFY(AppConfig::fromJson(config.toJson(), loaded, error));
        QCOMPARE(loaded.profiles.first().gameName,QString("ARC Raiders")); QVERIFY(!loaded.profiles.first().detectGame);
    }
    void manualLibraryClassificationSurvivesRestartWithoutChangingTheClip() {
        QTemporaryDir directory; const auto clip = directory.filePath("import.mp4"); QFile file(clip); QVERIFY(file.open(QIODevice::WriteOnly)); file.write("original"); file.close();
        const auto path = directory.filePath("config/library-tags.json"); LibraryLabels labels(path); QString error; QVERIFY(labels.load(error));
        QVERIFY(labels.setGame(clip, "ARC Raiders", error)); LibraryLabels reloaded(path); QVERIFY(reloaded.load(error)); QCOMPARE(reloaded.gameFor(clip, "Non classé"), QString("ARC Raiders"));
        QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), QByteArray("original")); file.close();
        QVERIFY(reloaded.setGame(clip, "", error)); QCOMPARE(reloaded.gameFor(clip, "Mon dossier"), QString("Mon dossier"));
        QFile corrupt(path); QVERIFY(corrupt.open(QIODevice::WriteOnly)); corrupt.write("broken"); corrupt.close(); QVERIFY(!reloaded.load(error)); QVERIFY(!reloaded.setGame(clip, "Autre jeu", error)); QVERIFY(corrupt.open(QIODevice::ReadOnly)); QCOMPARE(corrupt.readAll(), QByteArray("broken"));
    }
    void favouritesShareLinksAndRenamesFollowTheClipAndSurviveRestart() {
        QTemporaryDir directory; const auto clip = directory.filePath("Jeu/Clip.mp4"), copy = directory.filePath("Partage Discord/Clip-0123456789.discord.mp4"); QVERIFY(QDir().mkpath(directory.filePath("Jeu")));
        QFile file(clip); QVERIFY(file.open(QIODevice::WriteOnly)); file.write("original"); file.close();
        const auto path = directory.filePath("config/library-tags.json"); LibraryLabels labels(path); QString error; QVERIFY(labels.load(error));
        QVERIFY(!labels.isFavorite(clip)); QVERIFY(labels.setFavorites({clip}, true, error)); QVERIFY(labels.setGame(clip, "ARC Raiders", error)); QVERIFY(labels.setShareLink(copy, clip, 20000000, error));
        LibraryLabels reloaded(path); QVERIFY(reloaded.load(error)); QVERIFY(reloaded.isFavorite(clip)); QCOMPARE(reloaded.gameFor(clip, {}), QString("ARC Raiders"));
        QCOMPARE(reloaded.shareLink(copy).source, QFileInfo(clip).absoluteFilePath()); QCOMPARE(reloaded.shareLink(copy).limitBytes, qint64(20000000)); QCOMPARE(reloaded.shareCopies(clip).size(), 1); QVERIFY(reloaded.shareLink(clip).source.isEmpty());
        // Renaming keeps the folder and the extension, refuses what is no file name, and never replaces another clip.
        QVERIFY(!renameClipFile(clip, "a/b").error.isEmpty()); QVERIFY(!renameClipFile(clip, "  ").error.isEmpty()); QVERIFY(!renameClipFile(clip, "Copie.discord").error.isEmpty()); QVERIFY(!renameClipFile(directory.filePath("absent.mp4"), "x").error.isEmpty());
        QFile other(directory.filePath("Jeu/Pris.mp4")); QVERIFY(other.open(QIODevice::WriteOnly)); other.write("autre"); other.close();
        QVERIFY(!renameClipFile(clip, "Pris").error.isEmpty()); QVERIFY(QFile::exists(clip)); QCOMPARE(renameClipFile(clip, "Clip").path, QFileInfo(clip).absoluteFilePath());
        const auto renamed = renameClipFile(clip, QStringLiteral(" Clutch été 1v3 ")); QVERIFY2(renamed.error.isEmpty(), qPrintable(renamed.error)); QCOMPARE(renamed.path, directory.filePath(QStringLiteral("Jeu/Clutch été 1v3.mp4")));
        QVERIFY(!QFile::exists(clip)); QFile moved(renamed.path); QVERIFY(moved.open(QIODevice::ReadOnly)); QCOMPARE(moved.readAll(), QByteArray("original")); moved.close();
        QVERIFY(reloaded.moveClip(clip, renamed.path, error)); QVERIFY(reloaded.isFavorite(renamed.path)); QVERIFY(!reloaded.isFavorite(clip)); QCOMPARE(reloaded.gameFor(renamed.path, {}), QString("ARC Raiders")); QCOMPARE(reloaded.shareLink(copy).source, renamed.path);
        // Forgetting a clip drops its marks; forgetting a copy drops its link. A copy outlives its original.
        QVERIFY(reloaded.forget({renamed.path}, error)); QVERIFY(!reloaded.isFavorite(renamed.path)); QCOMPARE(reloaded.gameFor(renamed.path, "Jeu"), QString("Jeu")); QCOMPARE(reloaded.shareLink(copy).source, renamed.path);
        QVERIFY(reloaded.forget({copy}, error)); QVERIFY(reloaded.shareLink(copy).source.isEmpty());
        // A file written by an earlier version, with games only, still loads.
        QFile old(path); QVERIFY(old.open(QIODevice::WriteOnly | QIODevice::Truncate)); old.write(R"({"version":1,"games":{"c:/clips/a.mp4":"Valorant"}})"); old.close();
        LibraryLabels earlier(path); QVERIFY(earlier.load(error)); QCOMPARE(earlier.gameFor("c:/clips/a.mp4", {}), QString("Valorant")); QVERIFY(!earlier.isFavorite("c:/clips/a.mp4"));
    }
    void sizesLimitsAndDateGroupsReadTheWayTheInterfaceWritesThem() {
        QCOMPARE(formatBytes(953),QStringLiteral("953 o"));
        QCOMPARE(formatBytes(32900),QStringLiteral("32,9 ko"));
        QCOMPARE(formatBytes(312300),QStringLiteral("312 ko"));
        QCOMPARE(formatBytes(999999),QStringLiteral("1,0 Mo"));
        QCOMPARE(formatBytes(15800000), QStringLiteral("15,8 Mo")); QCOMPARE(formatBytes(188000000), QStringLiteral("188 Mo")); QCOMPARE(formatBytes(14200000000LL), QStringLiteral("14,2 Go"));
        QCOMPARE(formatLimit(20000000), QStringLiteral("20 Mo")); QCOMPARE(formatLimit(1000000000), QStringLiteral("1 Go")); QCOMPARE(formatLimit(12500000), QStringLiteral("12,5 Mo"));
        const QDate today(2026, 10, 12);
        QCOMPARE(dateGroupTitle(today, today), QStringLiteral("Aujourd’hui")); QCOMPARE(dateGroupTitle(today.addDays(-1), today), QStringLiteral("Hier · dimanche 11 octobre"));
        QCOMPARE(dateGroupTitle(QDate(2026, 10, 10), today), QStringLiteral("Samedi 10 octobre")); QCOMPARE(dateGroupTitle(QDate(2025, 3, 12), today), QStringLiteral("Mercredi 12 mars 2025"));
    }
    void replayBufferStaysBoundedAcrossManyCompleteWindows() {
        ReplayBuffer buffer(60000000, 8 * 1024 * 1024); qint64 maximum = 0;
        for (int frame = 0; frame < 30 * 600; ++frame) {
            const qint64 us = qint64(frame) * 1000000 / 30;
            buffer.push({0, us, us, 33334, frame % 60 == 0, QByteArray(1024 + frame % 500, 'v')});
            buffer.push({1, us - 50000, us - 50000, 33334, true, QByteArray(160, 'a')});
            QVERIFY(buffer.seconds() <= 62.001); QVERIFY(buffer.bytes() <= 8 * 1024 * 1024); maximum = std::max(maximum, buffer.bytes());
        }
        QVERIFY(maximum < 4 * 1024 * 1024); buffer.clear(); QCOMPARE(buffer.bytes(), qint64(0)); QCOMPARE(buffer.seconds(), 0.0);
    }
    void libraryBatchClassificationIsPersistentAndAtomic() {
        QTemporaryDir directory; const auto path = directory.filePath("library-tags.json");
        const QStringList clips{directory.filePath("one.mp4"), directory.filePath("two.mp4")};
        LibraryLabels labels(path); QString error; QVERIFY(labels.load(error));
        QVERIFY(labels.setGames(clips, "FIFA 27", error));
        LibraryLabels reloaded(path); QVERIFY(reloaded.load(error));
        for (const auto& clip : clips) QCOMPARE(reloaded.gameFor(clip, "Non classé"), QString("FIFA 27"));
        QCOMPARE(reloaded.gameNames(), QStringList{"FIFA 27"});
        QVERIFY(reloaded.setGame(clips.first(), {}, error)); QCOMPARE(reloaded.gameFor(clips.first(), "Dossier"), QString("Dossier"));
        QCOMPARE(reloaded.gameFor(clips.last(), "Dossier"), QString("FIFA 27"));
        QFile corrupt(path); QVERIFY(corrupt.open(QIODevice::WriteOnly)); corrupt.write("broken"); corrupt.close();
        QVERIFY(!reloaded.load(error)); QVERIFY(!reloaded.setGames(clips, "Autre", error));
        QVERIFY(corrupt.open(QIODevice::ReadOnly)); QCOMPARE(corrupt.readAll(), QByteArray("broken"));
    }
    void classifiedFilesGoToTheFolderOfTheirGameAndRememberWhereTheyCameFrom() {
        QTemporaryDir directory; const auto root = directory.filePath("Clips"); QVERIFY(QDir().mkpath(root + "/Clips")); QVERIFY(QDir().mkpath(root + "/dead by daylight"));
        const auto write = [](const QString& path, const QByteArray& bytes) { QFile file(path); return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(); };
        const auto alpha = root + "/Clips/Alpha.mp4", bravo = root + "/Bravo.mp4", taken = root + "/dead by daylight/Bravo.mp4", delta = root + "/Clips/Delta.mp4";
        QVERIFY(write(alpha, "alpha")); QVERIFY(write(bravo, "bravo")); QVERIFY(write(taken, "taken")); QVERIFY(write(delta, "delta"));
        // A folder made by hand under another letter case is the game's; a missing one is named safely, not yet created.
        QCOMPARE(categoryFolder(root, "Dead by Daylight"), QDir::cleanPath(root + "/dead by daylight"));
        QCOMPARE(categoryFolder(root, "Grand Theft Auto VI"), QDir::cleanPath(root + "/Grand Theft Auto VI")); QVERIFY(!QFileInfo::exists(root + "/Grand Theft Auto VI"));
        QCOMPARE(categoryFolder(root, "ARC: Raiders"), QDir::cleanPath(root + "/ARC_ Raiders"));
        QVERIFY(isInside(alpha, root)); QVERIFY(isInside(alpha, root + "/clips")); QVERIFY(!isInside(alpha, root + "/Clip")); QVERIFY(!isInside(root, root)); QVERIFY(samePath(root + "/CLIPS/alpha.mp4", alpha));
        // The game's folder is created; a name taken there gets « (2) »; a file already in its folder or gone is said, never lost.
        const auto moves = moveFiles({{alpha, categoryFolder(root, "Grand Theft Auto VI")}, {bravo, categoryFolder(root, "Dead by Daylight")}, {delta, root + "/Clips"}, {root + "/absent.mp4", root + "/Autre"}});
        QCOMPARE(moves.moved.size(), 2); QCOMPARE(moves.errors.size(), 1); QVERIFY(moves.errors.first().startsWith("absent.mp4"));
        QCOMPARE(moves.moved[0].to, QDir::cleanPath(root + "/Grand Theft Auto VI/Alpha.mp4")); QCOMPARE(moves.moved[1].to, QDir::cleanPath(root + "/dead by daylight/Bravo (2).mp4"));
        QVERIFY(!QFile::exists(alpha)); QVERIFY(!QFile::exists(bravo)); QVERIFY(QFile::exists(delta)); QVERIFY(!QFileInfo::exists(root + "/Autre"));
        { QFile file(moves.moved[1].to); QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), QByteArray("bravo")); }
        { QFile file(taken); QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), QByteArray("taken")); }
        // The labels follow: the game chosen, the marks of the file, and the folder it left, kept after a restart.
        const auto path = directory.filePath("config/library-tags.json"); LibraryLabels labels(path); QString error; QVERIFY(labels.load(error));
        QVERIFY(labels.setFavorites({alpha}, true, error));
        QVERIFY(labels.file({{alpha, moves.moved[0].to, "Grand Theft Auto VI"}, {delta, delta, "Valorant"}}, error));
        LibraryLabels reloaded(path); QVERIFY(reloaded.load(error));
        QCOMPARE(reloaded.gameFor(moves.moved[0].to, {}), QString("Grand Theft Auto VI")); QVERIFY(reloaded.isFavorite(moves.moved[0].to)); QVERIFY(!reloaded.isFavorite(alpha));
        QCOMPARE(QDir::cleanPath(reloaded.originOf(moves.moved[0].to)), QDir::cleanPath(root + "/Clips")); QVERIFY(reloaded.originOf(delta).isEmpty()); QCOMPARE(reloaded.gameFor(delta, {}), QString("Valorant"));
        // Moved again, it keeps its first origin; back there, unclassified, it has neither label nor origin.
        const auto again = moveFiles({{moves.moved[0].to, root + "/Valorant"}}); QCOMPARE(again.moved.size(), 1);
        QVERIFY(reloaded.file({{moves.moved[0].to, again.moved[0].to, "Valorant"}}, error)); QCOMPARE(QDir::cleanPath(reloaded.originOf(again.moved[0].to)), QDir::cleanPath(root + "/Clips"));
        const auto back = moveFiles({{again.moved[0].to, reloaded.originOf(again.moved[0].to)}}); QCOMPARE(back.moved.size(), 1); QCOMPARE(back.moved[0].to, QDir::cleanPath(alpha));
        QVERIFY(reloaded.file({{again.moved[0].to, back.moved[0].to, {}}}, error)); QVERIFY(reloaded.originOf(alpha).isEmpty()); QCOMPARE(reloaded.gameFor(alpha, "Clips"), QString("Clips")); QVERIFY(reloaded.isFavorite(alpha));
    }
    void batchDeletionPreservesFailuresAndOnlyProcessesSelectedFilesOnce() {
        QTemporaryDir directory; const auto one = directory.filePath("one.mp4"), two = directory.filePath("two.mp4"), other = directory.filePath("other.mp4");
        for (const auto& path : {one, two, other}) { QFile file(path); QVERIFY(file.open(QIODevice::WriteOnly)); file.write("original"); }
        QStringList attempted;
        const auto result = trashClips({one, two, one, directory.path()}, [&](const QString& path, QString& error) {
            attempted.append(path); if (path == two) { error = "locked"; return false; }
            return QFile::rename(path, path + ".test-trash");
        });
        QCOMPARE(attempted, QStringList({one, two})); QCOMPARE(result.removed, QStringList{one}); QCOMPARE(result.errors.size(), 2);
        QVERIFY(!QFile::exists(one)); QVERIFY(QFile::exists(one + ".test-trash"));
        for (const auto& path : {two, other}) { QFile file(path); QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), QByteArray("original")); }
    }
    void automaticAudioExclusionsPersistAndFollowSeparateTracks() {
        auto config = AppConfig::defaults(); auto& profile = config.profiles.first(); auto& game = profile.sources[1];
        QCOMPARE(game.kind, SourceKind::ApplicationMix); QVERIFY(game.enabled);
        game.excludedApplications = {"C:/Music/Player.exe"}; profile.sources[2].targetId = "C:/Discord/Discord.exe"; profile.sources[2].enabled = true;
        auto exclusions = applicationExclusions(game, profile); QCOMPARE(exclusions.size(), 2); QVERIFY(exclusions.contains("c:/discord/discord.exe"));
        profile.sources[2].trackId = game.trackId; QCOMPARE(applicationExclusions(game, profile).size(), 2);
        profile.sources[2].trackId = profile.tracks[2].id; game.excludeSeparateApplications = false; QCOMPARE(applicationExclusions(game, profile).size(), 1);
        AppConfig loaded; QString error; QVERIFY2(AppConfig::fromJson(config.toJson(), loaded, error), qPrintable(error));
        QCOMPARE(loaded.profiles.first().sources[1].excludedApplications, game.excludedApplications); QVERIFY(!loaded.profiles.first().sources[1].excludeSeparateApplications);
        // Old profiles keep the global choice. An explicit exception is scoped
        // to the selected application and survives writing the profile.
        QVERIFY(!loaded.profiles.first().sources[2].excludeFromMix.has_value());
        auto& app=profile.sources[2];
        app.excludeFromMix=true; QCOMPARE(applicationExclusions(game,profile).size(),2);
        app.enabled=false; QCOMPARE(applicationExclusions(game,profile).size(),1);
        app.enabled=true; game.excludeSeparateApplications=true;
        app.excludeFromMix=false; QCOMPARE(applicationExclusions(game,profile).size(),1);
        QVERIFY2(AppConfig::fromJson(config.toJson(),loaded,error),qPrintable(error));
        QVERIFY(loaded.profiles.first().sources[2].excludeFromMix.has_value());
        QVERIFY(!*loaded.profiles.first().sources[2].excludeFromMix);
        QCOMPARE(applicationExclusions(loaded.profiles.first().sources[1],loaded.profiles.first()).size(),1);
        game.excludedApplications.append("c:/discord/Discord.exe");
        QCOMPARE(applicationExclusions(game,profile).size(),2);
        app.excludeFromMix.reset();
        QCOMPARE(applicationExclusions(game,profile).size(),2);
    }
    void legacyGameSourceMigratesOnceWithoutChangingOtherSources() {
        auto config = AppConfig::defaults(); config.profiles.first().sources[1].kind = SourceKind::Application;
        config.profiles.first().sources[1].targetId = "C:/Game.exe"; config.profiles.first().sources[1].enabled = false;
        auto json = config.toJson(); json.remove("audioRoutingVersion"); AppConfig loaded; QString error;
        QVERIFY(AppConfig::fromJson(json, loaded, error)); QCOMPARE(loaded.profiles.first().sources[1].kind, SourceKind::ApplicationMix); QVERIFY(loaded.profiles.first().sources[1].enabled);
        loaded.profiles.first().sources[1].kind = SourceKind::Application;
        auto saved = loaded.toJson(); QVERIFY(AppConfig::fromJson(saved, config, error)); QCOMPARE(config.profiles.first().sources[1].kind, SourceKind::Application);
    }
    void audioTreesExcludeSelectedAppsDescendantsAndThePlayerWithoutDoubleCapture() {
        QList<AudioProcess> processes{{10, 1, "C:/Game.exe"}, {11, 10, "C:/GameWorker.exe"}, {20, 1, "C:/Discord/Discord.exe"}, {21, 20, "C:/Helper.exe"}, {30, 1, "C:/Browser.exe"}, {99, 1, "C:/Clipsapp.exe"}, {100, 99, "C:/ffmpeg.exe"}};
        const QList<quint32> sessions{10, 11, 20, 21, 30, 99, 100, 300};
        auto plan = planAudioCapture(processes, sessions, {"c:\\DISCORD\\discord.exe"}, 99);
        QCOMPARE(plan.roots, QList<quint32>({10, 30})); QCOMPARE(plan.covered.keys(), QList<quint32>({11})); QCOMPARE(plan.covered.value(11), QList<quint32>({10}));
        processes.append({12, 10, "C:/Discord/Discord.exe"});
        plan = planAudioCapture(processes, sessions, {"C:/Discord/Discord.exe"}, 99); QCOMPARE(plan.roots, QList<quint32>({11, 30})); QVERIFY(plan.covered.isEmpty());
        plan = planAudioCapture(processes, {21, 100}, {"C:/Discord/Discord.exe"}, 99); QVERIFY(plan.roots.isEmpty()); QVERIFY(plan.covered.isEmpty());
    }
    void aGameUnderItsLaunchersIsListedWithEachOfThem() {
        // Fortnite: the launcher of Epic, then three of its own, the last one started by the anti-cheat service.
        const QList<AudioProcess> processes{{3940, 7276, "C:/Epic/EpicGamesLauncher.exe", 100}, {1420, 3940, "C:/Fortnite/FortniteBootstrapper.exe", 200},
            {7048, 1420, "C:/Fortnite/FortniteLauncher.exe", 210}, {12448, 7048, "C:/Fortnite/FortniteClient_EAC_EOS.exe", 215}, {2656, 12448, "C:/Fortnite/FortniteClient.exe", 230}};
        const auto plan = planAudioCapture(processes, {3940, 7048, 2656}, {}, 99);
        QCOMPARE(plan.roots, QList<quint32>({3940})); QCOMPARE(plan.covered.value(2656), QList<quint32>({7048, 3940})); QCOMPARE(plan.covered.value(7048), QList<quint32>({3940}));
    }
    void aParentNumberTakenAgainIsNotAParent() {
        // Discord's updater is gone; the browser, started later, was given its number.
        const QList<AudioProcess> processes{{20, 7, "C:/Discord/Discord.exe", 100}, {7, 1, "C:/Browser/Browser.exe", 500}, {30, 1, "C:/Game.exe", 50}, {31, 30, "C:/GameAudio.exe", 60}};
        auto plan = planAudioCapture(processes, {7, 20}, {"C:/Browser/Browser.exe"}, 99);
        QCOMPARE(plan.roots, QList<quint32>({20})); QVERIFY(plan.covered.isEmpty());
        // Without the times, the link is trusted as before; a real parent, older, stays one.
        plan = planAudioCapture({{20, 7, "C:/Discord/Discord.exe"}, {7, 1, "C:/Browser/Browser.exe"}}, {7, 20}, {"C:/Browser/Browser.exe"}, 99); QVERIFY(plan.roots.isEmpty());
        plan = planAudioCapture(processes, {30, 31}, {}, 99); QCOMPARE(plan.roots, QList<quint32>({30})); QCOMPARE(plan.covered.value(31), QList<quint32>({30}));
    }
    void aProcessIsCapturedApartOnlyWhenItsTreeStaysSilentWhileItPlays() {
        AudioBlocks game, launcher;
        for (qint64 block = 100; block < 110; ++block) { game.insert(block, 0.2f); launcher.insert(block, 0.0f); }
        launcher.insert(99, 0.0f); launcher.insert(110, 0.0f);
        QVERIFY(soundMissingFrom(game, launcher));
        // The launcher that holds the game hears it too: taking it apart would double it.
        AudioBlocks holding = launcher; for (qint64 block = 100; block < 110; ++block) holding.insert(block, 0.15f);
        QVERIFY(!soundMissingFrom(game, holding));
        // Less than half a second, or a launcher not heard at that moment: nothing is decided.
        AudioBlocks brief; for (qint64 block = 100; block < 104; ++block) brief.insert(block, 0.2f);
        QVERIFY(!soundMissingFrom(brief, launcher)); QVERIFY(!soundMissingFrom(game, {}));
        // A quiet game, under -60 dB, says nothing either.
        AudioBlocks quiet; for (qint64 block = 100; block < 110; ++block) quiet.insert(block, 0.0005f);
        QVERIFY(!soundMissingFrom(quiet, launcher));
    }
    void anUpdatedApplicationKeepsItsIdentity() {
        // Discord moves to a new versioned folder at each update: its source and its exclusion follow it.
        QCOMPARE(applicationIdentity("C:\\Users\\A\\AppData\\Local\\Discord\\app-1.0.9261\\Discord.exe"), applicationIdentity("c:/users/a/appdata/local/discord/app-1.0.9262/discord.exe"));
        QVERIFY(applicationIdentity("C:/Discord/app-1.0.9262/Discord.exe") != applicationIdentity("C:/Discord/app-1.0.9262/Update.exe"));
        QVERIFY(applicationIdentity("C:/DiscordPTB/app-1.0.9262/Discord.exe") != applicationIdentity("C:/Discord/app-1.0.9262/Discord.exe"));
        QCOMPARE(applicationIdentity("C:/Games/Game.v1.2.exe"), QString("c:/games/game.v1.2.exe"));
        const QList<AudioProcess> processes{{10, 1, "C:/Game.exe"}, {20, 1, "C:/Discord/app-1.0.9262/Discord.exe"}};
        QCOMPARE(planAudioCapture(processes, {10, 20}, {"C:\\Discord\\app-1.0.9261\\Discord.exe"}, 99).roots, QList<quint32>({10}));
    }
    void reportsQueueStallsSeparatelyFromEncoding() {
        CapturePace pace;
        for (int i = 0; i < 98; ++i) pace.add(144, 0, 100, 100, 100, 0, false, 50);
        CapturePace slow;
        slow.add(144, 0, 100, 100, 100, 1, false, 8000);
        slow.add(144, 0, 100, 100, 100, 1, false, 10000);
        pace.merge(slow);
        QCOMPARE(pace.percentileUs(95), 500); QCOMPARE(pace.percentileUs(99), 8500);
        QVERIFY(paceVerdict(pace).contains("disque"));
        QVERIFY(qAbs(pace.fps(144) - 14400.0/102) < 0.001);
    }
    void snapshotsPinSharedBlocksThroughEviction() {
        ReplayBuffer buffer(6000000, 8LL*1024*1024);
        const auto add = [&](int i) {
            buffer.push({0, i * 10000LL, i * 10000LL, 10000, i % 200 == 0, QByteArray(20, 'v')});
            buffer.push({1, i * 10000LL - 20000, i * 10000LL - 20000, 10000, true, QByteArray(4, 's')});
        };
        for (int i=0; i<700; ++i) add(i);
        const auto pinned = buffer;
        for (int i=700; i<4000; ++i) add(i);
        QCOMPARE(buffer.snapshot().startUs, 34000000);
        buffer.clear();
        const auto snap = pinned.snapshot();
        QCOMPARE(snap.startUs, 0); QCOMPARE(snap.endUs, 7000000); QCOMPARE(snap.packets.size(), 1398);
        QCOMPARE(pinned.fromLastKeyframe().size(), 198);
    }
    void replayCutsAtAKeyframeAndOrdersAllTracks() {
        ReplayBuffer buffer(3000000, 1048576);
        for (int second = 0; second < 8; ++second) {
            buffer.push({0, second * 1000000LL, second * 1000000LL, 1000000, second % 2 == 0, QByteArray(50, 'v')});
            buffer.push({1, second * 1000000LL - 50000, second * 1000000LL - 50000, 1000000, true, QByteArray(10, 'a')});
        }
        const auto snapshot = buffer.snapshot(); QCOMPARE(snapshot.startUs, 4000000); QCOMPARE(snapshot.endUs, 8000000);
        QVERIFY(snapshot.packets.first().stream == 0); QVERIFY(snapshot.packets.first().keyframe);
        qint64 previous = -1; for (const auto& packet : snapshot.packets) { QVERIFY(packet.dtsUs >= snapshot.startUs); QVERIFY(packet.dtsUs >= previous); previous = packet.dtsUs; }
    }
    void aBufferOnDiskCountsItsBytesAndLetsGoOfItsFiles() {
        // A file of the disk buffer, in memory for the test: it stays while a packet points into it.
        struct File final : PacketFile {
            QByteArray bytes; std::shared_ptr<int> alive = std::make_shared<int>();
            QByteArray read(qint64 offset, int size) const override { return bytes.mid(offset, size); }
        };
        auto file = std::make_shared<File>(); file->bytes = QByteArray(400, 'v'); const std::weak_ptr<int> alive = file->alive;
        ReplayBuffer buffer(3000000, 1048576);
        for (int second = 0; second < 8; ++second) {
            EncodedPacket packet{0, second * 1000000LL, second * 1000000LL, 1000000, second % 2 == 0, {}};
            packet.file = file; packet.offset = second * 50; packet.size = 50; buffer.push(std::move(packet));
        }
        QCOMPARE(buffer.bytes(), 4 * (50 + qint64(sizeof(EncodedPacket)) + 64));
        {
            const auto snapshot = buffer.snapshot(); QCOMPARE(snapshot.packets.first().payload(), QByteArray(50, 'v'));
            // A clip still being saved keeps the file once the replay has let go of it; it goes with the clip.
            file.reset(); buffer.clear(); QVERIFY(!alive.expired());
        }
        QVERIFY(alive.expired());
    }
    void theBufferPlaceIsASettingAndTheDiskIsProposedPastAShareOfTheMemory() {
        auto config = AppConfig::defaults(); auto& replay = config.profiles.first().replay;
        QCOMPARE(replay.storage, QString("memory")); QCOMPARE(QFileInfo(replayDiskFolder(replay)).fileName(), QStringLiteral("Buffer du replay"));
        replay.storage = "disk"; replay.diskLimitMiB = 32768; replay.diskFolder = "D:/Buffer"; replay.keepMemory = true;
        // The choice of the editor to lighten its exports is kept with the rest.
        QVERIFY(!config.editorLighten); config.editorLighten = true;
        AppConfig loaded; QString error; QVERIFY2(AppConfig::fromJson(config.toJson(), loaded, error), qPrintable(error)); QVERIFY(loaded.editorLighten);
        const auto& back = loaded.profiles.first().replay; QCOMPARE(back.storage, QString("disk")); QCOMPARE(back.diskLimitMiB, 32768); QCOMPARE(back.diskFolder, QString("D:/Buffer")); QVERIFY(back.keepMemory);
        QCOMPARE(replayDiskFolder(back), QString("D:/Buffer"));
        replay.diskFolder = "relatif"; QVERIFY(!config.validationErrors().isEmpty()); replay.diskFolder.clear(); replay.storage = "cloud"; QVERIFY(!config.validationErrors().isEmpty());
        // One minute at 25 Mbit/s is about 190 MiB: nothing to say on 16 GiB. Ten minutes at 200 Mbit/s are about 14 GiB: the disk is proposed.
        auto profile = AppConfig::defaults().profiles.first(); const qint64 sixteen = 16LL << 30;
        QVERIFY(!suggestsDiskBuffer(profile, sixteen)); QVERIFY(!suggestsDiskBuffer(profile, 0));
        profile.video.bitrateMbps = 200; profile.replay.durationSeconds = 600; QVERIFY(suggestsDiskBuffer(profile, sixteen));
        // A tenth of the memory, 2 Gio at most: five minutes at 30 Mbit/s (≈ 1,1 Gio) are too much for 8 Go, not for 16; 3 Gio are too much even for 64 Go.
        profile.video.bitrateMbps = 30; profile.replay.durationSeconds = 300; QVERIFY(suggestsDiskBuffer(profile, sixteen / 2)); QVERIFY(!suggestsDiskBuffer(profile, sixteen));
        profile.video.bitrateMbps = 80; QVERIFY(suggestsDiskBuffer(profile, sixteen * 4));
    }
    void aRecordingStartsOnTheLastPictureAVideoCanStartOn() {
        ReplayBuffer buffer(60000000, 1048576); QVERIFY(buffer.fromLastKeyframe().isEmpty());
        for (int second = 0; second < 5; ++second) {
            buffer.push({1, second * 1000000LL, second * 1000000LL, 1000000, true, QByteArray(10, 'a')});
            buffer.push({0, second * 1000000LL, second * 1000000LL, 1000000, second % 2 == 0, QByteArray(50, 'v')});
        }
        // Keys at 0, 2 and 4 s: it starts at 4 s, the picture before the sound of the same instant.
        const auto packets = buffer.fromLastKeyframe(); QCOMPARE(packets.size(), 2);
        QCOMPARE(packets.first().stream, 0); QVERIFY(packets.first().keyframe); QCOMPARE(packets.first().dtsUs, 4000000); QCOMPARE(packets.last().stream, 1);
    }
    void theRecordingKeyIsASettingOfItsOwn() {
        auto config = AppConfig::defaults(); QCOMPARE(config.recordHotkey, QString("Ctrl+Alt+F9")); QVERIFY(config.validationErrors().isEmpty());
        config.recordHotkey = "Ctrl+Shift+R"; AppConfig loaded; QString error; QVERIFY(AppConfig::fromJson(config.toJson(), loaded, error)); QCOMPARE(loaded.recordHotkey, QString("Ctrl+Shift+R"));
        config.recordHotkey = config.screenshotHotkey; QVERIFY(!config.validationErrors().isEmpty());
        config.recordHotkey = config.profiles.first().replay.hotkey; QVERIFY(!config.validationErrors().isEmpty());
        // A file from before the recording, whose replay already took its key, gets the next free one.
        auto old = AppConfig::defaults(); old.profiles.first().replay.hotkey = "Ctrl+Alt+F9"; auto json = old.toJson(); json.remove("recording"); json.remove("bookmarks");
        QVERIFY2(AppConfig::fromJson(json, loaded, error), qPrintable(error)); QCOMPARE(loaded.recordHotkey, QString("Ctrl+Alt+F8"));
    }
    void reorderedPicturesStartOnScreenTimeAndNeverEndOnAHole() {
        // Two B-frames between references, as an encoder hands them out: decoded two pictures late.
        ReplayBuffer buffer(60000000, 1048576); const qint64 frame = 10000;
        const auto push = [&](int shown, int decoded, bool key = false) { buffer.push({0, shown * frame, (decoded - 2) * frame, frame, key, QByteArray(20, 'v')}); };
        for (int index = 0; index < 8; ++index) buffer.push({1, index * frame, index * frame, frame, true, QByteArray(10, 'a')});
        push(0, 0, true); push(3, 1); push(1, 2); push(2, 3);
        // Nothing says yet that the pictures decoded after the first are all there: the clip stops on it.
        QCOMPARE(buffer.seconds(), 0.04);
        QCOMPARE(buffer.fromLastKeyframe().first().dtsUs, -2 * frame);
        auto snapshot = buffer.snapshot(); QCOMPARE(snapshot.startUs, qint64(0)); QCOMPARE(snapshot.endUs, frame);
        push(6, 4); snapshot = buffer.snapshot(); QCOMPARE(snapshot.endUs, 4 * frame);
        push(4, 5); QCOMPARE(buffer.snapshot().endUs, 4 * frame);
        push(5, 6); push(9, 7); snapshot = buffer.snapshot(); QCOMPARE(snapshot.startUs, qint64(0)); QCOMPARE(snapshot.endUs, 7 * frame);
        int pictures = 0, sounds = 0; for (const auto& packet : snapshot.packets) { QVERIFY(packet.ptsUs >= 0 && packet.ptsUs < snapshot.endUs); packet.stream == 0 ? ++pictures : ++sounds; }
        QCOMPARE(pictures, 7); QCOMPARE(sounds, 7); QVERIFY(snapshot.packets.first().stream == 0 && snapshot.packets.first().keyframe);
    }
    void memoryLimitDropsWholeGroupsOfPictures() {
        EncodedPacket packet{0, 0, 0, 1000000, true, QByteArray(256, 'v')};
        ReplayBuffer buffer(60000000, packet.storageBytes() * 3);
        for (int second = 0; second < 8; ++second) { packet.ptsUs = packet.dtsUs = second * 1000000LL; packet.keyframe = second % 2 == 0; buffer.push(packet); QVERIFY(buffer.bytes() <= packet.storageBytes() * 3); }
        const auto snapshot = buffer.snapshot(); QVERIFY(!snapshot.packets.isEmpty()); QVERIFY(snapshot.packets.first().keyframe); QCOMPARE(snapshot.startUs, 6000000);
        const auto held = snapshot.packets.first().data;
        buffer.clear(); QCOMPARE(buffer.bytes(), 0); QCOMPARE(held.size(), 256);
        ReplayBuffer tooSmall(60000000, 64); tooSmall.push(packet); QVERIFY(tooSmall.snapshot().packets.isEmpty()); QCOMPARE(tooSmall.bytes(), 0);
    }
    void replayWaitsForAKeyframeAfterAnOverflow() {
        ReplayBuffer buffer(60000000, 1024);
        buffer.push({0, 0, 0, 1000, true, QByteArray(2000, 'v')});
        buffer.push({0, 1000, 1000, 1000, false, QByteArray(20, 'v')}); QVERIFY(buffer.snapshot().packets.isEmpty());
        buffer.push({0, 2000, 2000, 1000, true, QByteArray(20, 'v')}); const auto snapshot = buffer.snapshot(); QCOMPARE(snapshot.startUs, 2000); QCOMPARE(snapshot.packets.size(), 1);
    }
    void firstLaunchDoesNotWriteFiles() {
        QTemporaryDir directory; QVERIFY(directory.isValid()); ConfigStore store(directory.path()); AppConfig config; QString error;
        QVERIFY2(store.load(config, error), qPrintable(error)); QVERIFY(config.activeProfile()); QCOMPARE(config.activeProfile()->video.fps, 60);
        QVERIFY(!QFile::exists(store.filePath())); QVERIFY(config.validationErrors().isEmpty());
    }
    void sharingPreferencesAndDedicatedFilesAreSeparatedFromTheLibrary() {
        auto config = AppConfig::defaults(); config.clipSavedSound = false; config.clipSavedNotification = false; config.discordLimitBytes = 1000000000; config.discordCodec = "av1"; config.discordAutoResize = false;
        AppConfig loaded; QString error; QVERIFY(AppConfig::fromJson(config.toJson(), loaded, error)); QVERIFY(!loaded.clipSavedSound); QVERIFY(!loaded.clipSavedNotification); QCOMPARE(loaded.discordLimitBytes, qint64(1000000000)); QCOMPARE(loaded.discordCodec, QString("av1")); QVERIFY(!loaded.discordAutoResize);
        auto legacy = config.toJson(); legacy.remove("discord"); legacy.remove("clipSavedSound"); legacy.remove("clipSavedNotification"); QVERIFY(AppConfig::fromJson(legacy, loaded, error)); QVERIFY(loaded.clipSavedSound); QCOMPARE(loaded.discordLimitBytes, qint64(20000000));
        QTemporaryDir directory; QVERIFY(QDir(directory.path()).mkpath("Partage Discord"));
        for (const auto& name : {"source.mp4", "source-haute-qualité.mp4", "Partage Discord/source.discord.mp4"}) { QFile file(directory.filePath(QString::fromUtf8(name))); QVERIFY(file.open(QIODevice::WriteOnly)); file.write("generated"); }
        const auto originals = scanLibrary(directory.path()); QCOMPARE(originals.clips.size(), 2); for (const auto& clip : originals.clips) QVERIFY(!clip.path.endsWith(".discord.mp4"));
        const auto sharing = scanLibrary(directory.filePath("Partage Discord"), true); QCOMPARE(sharing.clips.size(), 1); QVERIFY(sharing.clips.first().path.endsWith(".discord.mp4"));
    }
    void profilesAndGroupedTracksRoundTrip() {
        QTemporaryDir directory; ConfigStore store(directory.path()); AppConfig original = AppConfig::defaults(); QString error;
        auto& first = original.profiles.first(); first.name = QStringLiteral("Jeu — équipe 🎮");
        first.sources[1].targetId = QStringLiteral("C:/Jeux/Mon jeu/jeu.exe"); first.sources[1].enabled = true;
        first.sources[2].trackId = first.sources[1].trackId;
        auto second = first; second.id = newId(); second.name = "4K"; second.video.width = 3840; second.video.height = 2160; second.video.fps = 30; applyQualityPreset(second.video);
        original.profiles.append(second); original.activeProfileId = second.id;
        QVERIFY2(store.save(original, error), qPrintable(error)); AppConfig loaded; QVERIFY2(store.load(loaded, error), qPrintable(error));
        QCOMPARE(QJsonDocument(original.toJson()).toJson(), QJsonDocument(loaded.toJson()).toJson());
        QCOMPARE(loaded.activeProfile()->video.fps, 30); QCOMPARE(loaded.profiles.first().sources[1].trackId, loaded.profiles.first().sources[2].trackId);
    }
    void invalidSavePreservesExistingConfiguration() {
        QTemporaryDir directory; ConfigStore store(directory.path()); auto config = AppConfig::defaults(); QString error;
        QVERIFY(store.save(config, error)); QFile file(store.filePath()); QVERIFY(file.open(QIODevice::ReadOnly)); const auto original = file.readAll(); file.close();
        for (const int rate : {30, 60, 120, 144}) { auto fast = config; fast.profiles.first().video.fps = rate; QVERIFY(fast.validationErrors().isEmpty()); }
        config.profiles.first().video.fps = 50; QVERIFY(!store.save(config, error)); QVERIFY(!error.isEmpty());
        QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), original);
    }
    void corruptionIsReportedWithoutOverwriting() {
        QTemporaryDir directory; ConfigStore store(directory.path()); QFile file(store.filePath()); QVERIFY(file.open(QIODevice::WriteOnly)); file.write("{broken"); file.close();
        AppConfig config; QString error; QVERIFY(!store.load(config, error)); QVERIFY(!error.isEmpty());
        QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), QByteArray("{broken"));
    }
    void danglingAudioRoutingIsRejected() {
        auto config = AppConfig::defaults(); config.profiles.first().sources.first().trackId = "missing"; QVERIFY(!config.validationErrors().isEmpty());
        AppConfig loaded; QString error; QVERIFY(!AppConfig::fromJson(config.toJson(), loaded, error));
    }
    void unsupportedVersionAndDuplicateIdsAreRejected() {
        auto config = AppConfig::defaults(); auto object = config.toJson(); object.insert("schemaVersion", 99); AppConfig loaded; QString error;
        QVERIFY(!AppConfig::fromJson(object, loaded, error));
        config.profiles.append(config.profiles.first()); QVERIFY(!config.validationErrors().isEmpty());
    }
    void bufferEstimateCountsTracksOnce() {
        auto profile = AppConfig::defaults().profiles.first();
        for (auto& source : profile.sources) { source.enabled = true; source.trackId = profile.tracks.first().id; }
        const auto oneTrack = estimatedBufferMiB(profile);
        profile.sources.last().trackId = profile.tracks.last().id;
        QVERIFY(estimatedBufferMiB(profile) > oneTrack);
        const auto expected = (profile.video.bitrateMbps * 1000000.0 + 192000.0) * 60 / 8 / 1048576;
        QVERIFY(qAbs(oneTrack - expected) < 0.001);
    }
    void qualityPresetsFollowTheSizeAndTheOlderQualitiesBecomePresets() {
        QCOMPARE(presetBitrate("balanced", 1920, 1080, 60, "h264"), 20); QCOMPARE(presetBitrate("light", 1920, 1080, 30, "h264"), 6); QCOMPARE(presetBitrate("high", 2560, 1440, 60, "h264"), 55);
        // Light in 1440p stays light; HEVC needs less; nothing goes past the ceiling of the settings.
        QVERIFY(presetBitrate("light", 2560, 1440, 60, "h264") < presetBitrate("balanced", 1920, 1080, 60, "h264")); QVERIFY(presetBitrate("high", 2560, 1440, 60, "hevc") < 55); QCOMPARE(presetBitrate("high", 3840, 2160, 144, "h264"), 185);
        auto config = AppConfig::defaults(); QCOMPARE(config.profiles.first().video.preset, QString("balanced")); QCOMPARE(config.profiles.first().video.bitrateMbps, 20); QVERIFY(config.validationErrors().isEmpty());
        // A file of 0.8.4: each of its four qualities becomes a preset, « Maximale » the highest one; a quality set by hand stays as it was.
        const auto older = [&config](int width, int height, int fps, const QString& mode, int bitrate, int quality) {
            auto json = config.toJson(); auto profiles = json.value("profiles").toArray(); auto profile = profiles.first().toObject(); auto video = profile.value("video").toObject();
            video.remove("preset"); video.insert("width", width); video.insert("height", height); video.insert("fps", fps); video.insert("rateControl", mode); video.insert("bitrateMbps", bitrate); video.insert("quality", quality);
            profile.insert("video", video); profiles.replace(0, profile); json.insert("profiles", profiles); AppConfig loaded; QString error; [&] { QVERIFY2(AppConfig::fromJson(json, loaded, error), qPrintable(error)); }(); return loaded.profiles.first().video; };
        auto video = older(2560, 1440, 60, "quality", 200, 14); QCOMPARE(video.preset, QString("high")); QCOMPARE(video.rateControl, QString("bitrate")); QCOMPARE(video.bitrateMbps, 55);
        video = older(1920, 1080, 30, "bitrate", 12, 20); QCOMPARE(video.preset, QString("light")); QCOMPARE(video.bitrateMbps, 6);
        video = older(2560, 1440, 60, "quality", 75, 14); QVERIFY(video.preset.isEmpty()); QCOMPARE(video.rateControl, QString("quality")); QCOMPARE(video.bitrateMbps, 75); QCOMPARE(video.quality, 14);
        config.profiles.first().video.preset = "unknown"; QVERIFY(!config.validationErrors().isEmpty());
    }
    void recordingQualityRoundTripsAndOlderFilesKeepATargetBitrate() {
        auto config = AppConfig::defaults(); auto& video = config.profiles.first().video;
        video.rateControl = "quality"; video.quality = 14; video.effort = "thorough"; video.bitrateMbps = 200; video.preset.clear();
        AppConfig loaded; QString error; QVERIFY2(AppConfig::fromJson(config.toJson(), loaded, error), qPrintable(error));
        QCOMPARE(loaded.profiles.first().video.rateControl, QString("quality")); QCOMPARE(loaded.profiles.first().video.quality, 14); QCOMPARE(loaded.profiles.first().video.effort, QString("thorough"));
        // A file written before these settings existed records as it always did.
        auto older = config.toJson(); auto profiles = older.value("profiles").toArray(); auto profile = profiles.first().toObject(); auto stored = profile.value("video").toObject();
        for (const auto& key : {"rateControl", "quality", "effort"}) stored.remove(QLatin1String(key));
        profile.insert("video", stored); profiles.replace(0, profile); older.insert("profiles", profiles);
        QVERIFY2(AppConfig::fromJson(older, loaded, error), qPrintable(error)); QCOMPARE(loaded.profiles.first().video.rateControl, QString("bitrate")); QCOMPARE(loaded.profiles.first().video.effort, QString("fast"));
        for (const auto& broken : {QStringLiteral("rateControl"), QStringLiteral("effort")}) { auto invalid = config; (broken == "effort" ? invalid.profiles.first().video.effort : invalid.profiles.first().video.rateControl) = "unknown"; QVERIFY(!invalid.validationErrors().isEmpty()); }
        video.quality = 5; QVERIFY(!config.validationErrors().isEmpty()); video.quality = 14; video.bitrateMbps = 301; QVERIFY(!config.validationErrors().isEmpty());
    }
    void constantQualityIsEstimatedAsARangeThatFollowsItsLevelUnderItsCeiling() {
        auto profile = AppConfig::defaults().profiles.first(); for (auto& source : profile.sources) source.enabled = false;
        // A target bitrate weighs what it says.
        auto usual = usualBufferMiB(profile); QCOMPARE(usual.low, usual.high); QCOMPARE(usual.high, estimatedBufferMiB(profile));
        auto& video = profile.video; video.width = 2560; video.height = 1440; video.fps = 60; video.rateControl = "quality"; video.quality = 20; video.bitrateMbps = 300;
        usual = usualBufferMiB(profile); QVERIFY(qAbs(usual.low - 56e6 * 60 / 8 / 1048576) < 0.5); QVERIFY(qAbs(usual.high - 91e6 * 60 / 8 / 1048576) < 0.5); QVERIFY(usual.high < estimatedBufferMiB(profile));
        // A better level weighs more, a smaller picture less, and nothing goes over the ceiling.
        video.quality = 14; const auto better = usualBufferMiB(profile); QVERIFY(better.low > usual.low * 2 && better.high > usual.high * 2);
        video.width = 1920; video.height = 1080; QVERIFY(usualBufferMiB(profile).high < better.high);
        video.bitrateMbps = 50; const auto capped = usualBufferMiB(profile); QCOMPARE(capped.low, estimatedBufferMiB(profile)); QCOMPARE(capped.high, capped.low);
    }
    void usualMixIsProposedOnlyWhenTheLastExportsAgree() {
        const auto micro = mixKey("Micro"), discord = mixKey(" DISCORD "), game = mixKey("Jeu"); QCOMPARE(discord, QString("discord"));
        const auto levels = [&](double m, double d, double g) { return TrackMix{{micro, m}, {discord, d}, {game, g}}; };
        QList<TrackMix> history; rememberExport(history, levels(0.7, 1.3, 1)); rememberExport(history, levels(0.72, 1.25, 1));
        // Two exports are not a habit yet.
        QVERIFY(!suggestedMix(history, {}, {}));
        rememberExport(history, levels(0.65, 1.3, 1));
        // The median, to the nearest five percent; a track left at its usual level stays out of it.
        auto proposal = suggestedMix(history, {}, {}); QVERIFY(proposal); QCOMPARE(*proposal, (TrackMix{{micro, 0.7}, {discord, 1.3}}));
        // Refused, it is not proposed again; a habit that moved on is.
        QVERIFY(!suggestedMix(history, {}, *proposal)); QVERIFY(suggestedMix(history, {}, TrackMix{{micro, 0.4}, {discord, 1.3}}));
        // Once it is the usual mix, exports that keep it ask nothing.
        QList<TrackMix> kept; for (int count = 0; count < 3; ++count) rememberExport(kept, *proposal); QVERIFY(!suggestedMix(kept, *proposal, {}));
        // Levels that go both ways, or far from one another, are choices made for each clip.
        QList<TrackMix> mixed{levels(0.7, 1, 1), levels(1.3, 1, 1), levels(0.7, 1, 1)}; QVERIFY(!suggestedMix(mixed, {}, {}));
        QList<TrackMix> apart{levels(0.9, 1, 1), levels(0.3, 1, 1), levels(0.6, 1, 1)}; QVERIFY(!suggestedMix(apart, {}, {}));
        // Only the last three count, and only a few are kept.
        for (int count = 0; count < 10; ++count) rememberExport(history, levels(1, 1, 0.8)); QCOMPARE(history.size(), 6);
        proposal = suggestedMix(history, {}, {}); QVERIFY(proposal); QCOMPARE(*proposal, (TrackMix{{game, 0.8}}));
        QCOMPARE(mixLevel(*proposal, "JEU"), 0.8); QCOMPARE(mixLevel(*proposal, "Micro"), 1.0); QVERIFY(sameMix(TrackMix{{micro, 1}}, {})); QVERIFY(!sameMix(TrackMix{{micro, 0.9}}, {}));
    }
    void usualMixRoundTripsAndOnlyReachesClipsThatWereNotMixedYet() {
        auto config = AppConfig::defaults(); config.defaultMix = {{mixKey("Micro"), 0.7}, {mixKey("Discord"), 1.3}}; config.mixDeclined = {{mixKey("Jeu"), 0.8}}; rememberExport(config.mixHistory, config.defaultMix);
        AppConfig loaded; QString error; QVERIFY2(AppConfig::fromJson(config.toJson(), loaded, error), qPrintable(error));
        QCOMPARE(loaded.defaultMix, config.defaultMix); QCOMPARE(loaded.mixDeclined, config.mixDeclined); QCOMPARE(loaded.mixHistory, config.mixHistory);
        // A level the editor could not show is dropped rather than refused with the whole file.
        auto json = config.toJson(); auto mix = json.value("mix").toObject(); mix.insert("levels", QJsonObject{{"Micro", 5}, {"Jeu", 0.5}}); json.insert("mix", mix);
        QVERIFY(AppConfig::fromJson(json, loaded, error)); QCOMPARE(loaded.defaultMix, (TrackMix{{mixKey("Jeu"), 0.5}}));
        ClipInfo info; info.size = {320, 192}; info.durationMs = 1000; info.audio = {{1, "Micro", "aac"}, {2, "Jeu", "aac"}, {3, "DISCORD", "aac"}};
        auto edit = defaultEdit(info, config.defaultMix); QCOMPARE(edit.tracks[0].volume, 0.7); QCOMPARE(edit.tracks[1].volume, 1.0); QCOMPARE(edit.tracks[2].volume, 1.3);
        edit.tracks[1].muted = true; QCOMPARE(editLevels(edit), config.defaultMix);
        info.mixed = true; for (const auto& track : defaultEdit(info, config.defaultMix).tracks) QCOMPARE(track.volume, 1.0);
    }
    void startMenuShortcutIsAddedRepairedAndRemovedWithoutTouchingItsNeighbours() {
        QTemporaryDir directory; const auto programs = directory.filePath("Programmes"), executable = QCoreApplication::applicationFilePath(); QString error;
        QVERIFY(!startMenuShortcutWorks(programs));
        QVERIFY2(setStartMenuShortcut(programs, executable, true, error), qPrintable(error)); QVERIFY(startMenuShortcutWorks(programs));
        QCOMPARE(QFileInfo(QFileInfo(startMenuShortcut(programs)).symLinkTarget()), QFileInfo(executable));
        QFile neighbour(QDir(programs).filePath("Autre programme.txt")); QVERIFY(neighbour.open(QIODevice::WriteOnly)); neighbour.close();
        // The folder of the application was moved: the shortcut leads nowhere until it is drawn again.
        const auto moved = directory.filePath("Clipsapp.exe"); { QFile file(moved); QVERIFY(file.open(QIODevice::WriteOnly)); }
        QVERIFY(setStartMenuShortcut(programs, moved, true, error)); QVERIFY(startMenuShortcutWorks(programs)); QVERIFY(QFile::remove(moved)); QVERIFY(!startMenuShortcutWorks(programs));
        QVERIFY(setStartMenuShortcut(programs, executable, true, error)); QVERIFY(startMenuShortcutWorks(programs));
        QVERIFY(setStartMenuShortcut(programs, executable, false, error)); QVERIFY(!QFileInfo(startMenuShortcut(programs)).isSymLink()); QVERIFY(!startMenuShortcutWorks(programs));
        QVERIFY(setStartMenuShortcut(programs, executable, false, error)); QVERIFY(neighbour.exists());
    }
    void libraryUsesGameFoldersAndFiltersExtensions() {
        QTemporaryDir directory; QDir root(directory.path()); QVERIFY(root.mkpath("Mon jeu"));
        for (const auto& name : {QStringLiteral("Mon jeu/clip.MKV"), QStringLiteral("bureau.mp4"), QStringLiteral("ignore.txt")}) { QFile file(root.filePath(name)); QVERIFY(file.open(QIODevice::WriteOnly)); file.write("fixture"); }
        const auto scan = scanLibrary(directory.path()); QCOMPARE(scan.clips.size(), 2); QSet<QString> games;
        for (const auto& clip : scan.clips) games.insert(clip.game);
        QVERIFY(games.contains("Mon jeu")); QVERIFY(games.contains(QStringLiteral("Non classé")));
    }
    void updatesComeOnlyFromFinalReleasesOfTheProject() {
        QCOMPARE(latestReleaseUrl("ami/Clipsapp"), QUrl("https://api.github.com/repos/ami/Clipsapp/releases/latest")); QVERIFY(!latestReleaseUrl("").isValid()); QVERIFY(!latestReleaseUrl("ami").isValid()); QVERIFY(!latestReleaseUrl("a/b/c").isValid());
        QCOMPARE(versionOfTag("v0.8.1"), QVersionNumber(0, 8, 1)); QCOMPARE(versionOfTag("0.9"), QVersionNumber(0, 9)); QCOMPARE(versionOfTag("V1.0.0"), QVersionNumber(1, 0, 0)); QVERIFY(versionOfTag("0.8.1-beta").isNull()); QVERIFY(versionOfTag("latest").isNull());
        QVERIFY(newerVersion(versionOfTag("v0.10.0"), versionOfTag("0.9.9"))); QVERIFY(newerVersion(versionOfTag("0.8.1"), versionOfTag("0.8.0"))); QVERIFY(!newerVersion(versionOfTag("0.8.0"), versionOfTag("0.8.0")));
        QVERIFY(!newerVersion(versionOfTag("v0.8.0"), versionOfTag("0.8"))); QVERIFY(!newerVersion(versionOfTag("0.8"), versionOfTag("0.8.0"))); QVERIFY(!newerVersion(versionOfTag("0.7.9"), versionOfTag("0.8.0")));
        // What GitHub answers for a release with two archives: only the one for this system counts.
        const QByteArray answer = R"({"tag_name":"v0.8.1","name":"Clipsapp 0.8.1","body":"- Ralenti\n- Capture d'image","html_url":"https://github.com/ami/Clipsapp/releases/tag/v0.8.1","draft":false,"prerelease":false,"assets":[
            {"name":"Source.tar.gz","state":"uploaded","size":10,"browser_download_url":"https://github.com/ami/Clipsapp/releases/download/v0.8.1/Source.tar.gz"},
            {"name":"Clipsapp-windows-x64.zip","state":"uploaded","size":70123456,"digest":"sha256:ABCDEF0123","browser_download_url":"https://github.com/ami/Clipsapp/releases/download/v0.8.1/Clipsapp-windows-x64.zip"}]})";
        QString error; const auto info = parseRelease(answer, "-windows-x64.zip", error); QVERIFY2(info.has_value(), qPrintable(error));
        QCOMPARE(info->version, QVersionNumber(0, 8, 1)); QCOMPARE(info->title, QString("Clipsapp 0.8.1")); QVERIFY(info->notes.contains("Ralenti")); QCOMPARE(info->fileName, QString("Clipsapp-windows-x64.zip"));
        QCOMPARE(info->bytes, qint64(70123456)); QCOMPARE(info->sha256, QByteArray("abcdef0123")); QVERIFY(trustedDownload(info->download, "ami/Clipsapp"));
        // Another repository, another site or plain HTTP is never downloaded from.
        QVERIFY(!trustedDownload(info->download, "autre/Clipsapp")); QVERIFY(!trustedDownload(info->download, "")); QVERIFY(!trustedDownload(QUrl("http://github.com/ami/Clipsapp/releases/download/v0.8.1/a.zip"), "ami/Clipsapp"));
        QVERIFY(!trustedDownload(QUrl("https://github.com.exemple.net/ami/Clipsapp/releases/download/v0.8.1/a.zip"), "ami/Clipsapp")); QVERIFY(!trustedDownload(QUrl("https://github.com/ami/Clipsapp/archive/a.zip"), "ami/Clipsapp"));
        // Drafts, pre-releases, a tag that is no version, no archive for this system, an answer that is no JSON.
        auto altered = answer; altered.replace("\"prerelease\":false", "\"prerelease\":true"); QVERIFY(!parseRelease(altered, "-windows-x64.zip", error)); QVERIFY(!error.isEmpty());
        altered = answer; altered.replace("\"draft\":false", "\"draft\":true"); QVERIFY(!parseRelease(altered, "-windows-x64.zip", error));
        altered = answer; altered.replace("v0.8.1\",\"name", "nightly\",\"name"); QVERIFY(!parseRelease(altered, "-windows-x64.zip", error));
        QVERIFY(!parseRelease(answer, "-linux-x64.tar.gz", error)); QVERIFY(error.contains("0.8.1")); QVERIFY(!parseRelease("<html>", "-windows-x64.zip", error));
    }
    void updateReplacesTheFilesAndPutsEverythingBackWhenItCannot() {
        QTemporaryDir directory; const QDir install(directory.filePath("Clipsapp")), staged(directory.filePath("Clipsapp/.update/new"));
        const auto write = [](const QString& path, const QByteArray& content) { QDir().mkpath(QFileInfo(path).absolutePath()); QFile file(path); return file.open(QIODevice::WriteOnly) && file.write(content) == content.size(); };
        const auto read = [](const QString& path) { QFile file(path); return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("<absent>"); };
        // Version 1 as installed, with a file the user added and one that version 2 no longer ships.
        for (const auto& name : {"Clipsapp.exe", "Qt6Core.dll", "platforms/qwindows.dll", "ancien.dll"}) QVERIFY(write(install.filePath(name), QByteArray("v1 ") + name));
        QVERIFY(write(install.filePath("manifest.txt"), "Clipsapp.exe\nQt6Core.dll\nplatforms/qwindows.dll\nancien.dll\nmanifest.txt\n..\\..\\ailleurs.txt\nC:/Windows/notepad.exe\n")); QVERIFY(write(install.filePath("mes notes.txt"), "à moi"));
        QVERIFY(write(directory.filePath("ailleurs.txt"), "hors du dossier"));
        for (const auto& name : {"Clipsapp.exe", "Qt6Core.dll", "platforms/qwindows.dll", "tls/nouveau.dll"}) QVERIFY(write(staged.filePath(name), QByteArray("v2 ") + name));
        QVERIFY(write(staged.filePath("manifest.txt"), "Clipsapp.exe\nQt6Core.dll\nplatforms/qwindows.dll\ntls/nouveau.dll\nmanifest.txt\n"));
        QVERIFY(canUpdateInPlace(install.path())); QVERIFY(!canUpdateInPlace(directory.filePath("absent"))); QCOMPARE(stagedRoot(staged.path(), "Clipsapp.exe"), staged.absolutePath());
        // A file held open without sharing cannot be renamed: nothing changes, and the new version is still there to try again.
        QString error;
#ifdef Q_OS_WIN
        { QFile held(install.filePath("platforms/qwindows.dll")); QVERIFY(held.open(QIODevice::ReadWrite)); QVERIFY(!applyUpdate(staged.path(), install.path(), "Clipsapp.exe", error)); QVERIFY(error.contains("qwindows.dll")); }
        QCOMPARE(read(install.filePath("Clipsapp.exe")), QByteArray("v1 Clipsapp.exe")); QCOMPARE(read(install.filePath("Qt6Core.dll")), QByteArray("v1 Qt6Core.dll")); QCOMPARE(read(staged.filePath("Clipsapp.exe")), QByteArray("v2 Clipsapp.exe")); QVERIFY(!QFile::exists(install.filePath("tls/nouveau.dll")));
#endif
        QVERIFY2(applyUpdate(staged.path(), install.path(), "Clipsapp.exe", error), qPrintable(error));
        for (const auto& name : {"Clipsapp.exe", "Qt6Core.dll", "platforms/qwindows.dll", "tls/nouveau.dll"}) QCOMPARE(read(install.filePath(name)), QByteArray("v2 ") + name);
        // What version 1 shipped and version 2 does not is set aside; the user's own file and anything outside the folder stay.
        QVERIFY(!QFile::exists(install.filePath("ancien.dll"))); QCOMPARE(read(install.filePath("mes notes.txt")), QByteArray("à moi")); QCOMPARE(read(directory.filePath("ailleurs.txt")), QByteArray("hors du dossier"));
        QVERIFY(QDir(updateWorkDirectory(install.path())).exists()); clearUpdateLeftovers(install.path()); QVERIFY(!QDir(updateWorkDirectory(install.path())).exists());
        // An archive that wraps the application in one folder is accepted; one without the application is not.
        QVERIFY(write(directory.filePath("zip/Clipsapp-0.8.2/Clipsapp.exe"), "v3")); QCOMPARE(stagedRoot(directory.filePath("zip"), "Clipsapp.exe"), directory.filePath("zip/Clipsapp-0.8.2"));
        QVERIFY(write(directory.filePath("vide/lisezmoi.txt"), "rien")); QVERIFY(stagedRoot(directory.filePath("vide"), "Clipsapp.exe").isEmpty()); QVERIFY(!applyUpdate(directory.filePath("vide"), install.path(), "Clipsapp.exe", error));
        QCOMPARE(read(install.filePath("Clipsapp.exe")), QByteArray("v2 Clipsapp.exe"));
    }
    void startupSettingsAreOffAtFirstAndSurviveRestart() {
        auto config = AppConfig::defaults(); QVERIFY(!config.launchAtLogin); QCOMPARE(config.autoReplay, QString("off")); QVERIFY(config.replayGames.isEmpty());
        config.launchAtLogin = true; config.autoReplay = "games"; config.replayGames = {"D:/Games/Valorant/VALORANT.exe", "C:/Program Files/CS2/cs2.exe"};
        AppConfig loaded; QString error; QVERIFY2(AppConfig::fromJson(config.toJson(), loaded, error), qPrintable(error));
        QVERIFY(loaded.launchAtLogin); QCOMPARE(loaded.autoReplay, QString("games")); QCOMPARE(loaded.replayGames, config.replayGames);
        // A game written twice, or with Windows separators, is one game.
        auto json = config.toJson(); auto startup = json.value("startup").toObject(); startup.insert("games", QJsonArray{"C:\\Jeux\\jeu.exe", "C:/Jeux/jeu.exe", "  "}); json.insert("startup", startup);
        QVERIFY(AppConfig::fromJson(json, loaded, error)); QCOMPARE(loaded.replayGames, QStringList({"C:/Jeux/jeu.exe"}));
        // A file written before these settings existed starts nothing by itself.
        json.remove("startup"); QVERIFY(AppConfig::fromJson(json, loaded, error)); QVERIFY(!loaded.launchAtLogin); QCOMPARE(loaded.autoReplay, QString("off"));
        startup.insert("autoReplay", "toujours"); json.insert("startup", startup); QVERIFY(!AppConfig::fromJson(json, loaded, error));
    }
    void autoReplayStartsWithAGameStopsAfterItAndRespectsTheUser() {
        using Action = AutoReplay::Action; AutoReplay policy; const qint64 grace = AutoReplay::graceMs;
        // Off, nothing ever starts; at launch, the replay starts once.
        QCOMPARE(policy.launched(), Action::None); QCOMPARE(policy.tick(true, false, 0), Action::None);
        policy.setMode("launch"); QCOMPARE(policy.launched(), Action::Start); QCOMPARE(policy.tick(true, false, 0), Action::None);
        policy.setMode("games"); QCOMPARE(policy.launched(), Action::None);
        // A game opens: the replay starts, and runs as long as the game does.
        QCOMPARE(policy.tick(false, false, 0), Action::None); QCOMPARE(policy.tick(true, false, 1000), Action::Start); policy.started(true);
        QCOMPARE(policy.tick(true, true, 4000), Action::None);
        // Closed, the game leaves the replay running a little, so that its end can still be saved.
        QCOMPARE(policy.tick(false, true, 10000), Action::None); QCOMPARE(policy.tick(false, true, 10000 + grace - 1), Action::None);
        // Opened again meanwhile, nothing stops.
        QCOMPARE(policy.tick(true, true, 10000 + grace), Action::None); QCOMPARE(policy.tick(false, true, 50000), Action::None); QCOMPARE(policy.tick(false, true, 50000 + grace), Action::Stop);
        QVERIFY(!policy.automatic()); QCOMPARE(policy.tick(false, false, 50000 + grace + 3000), Action::None);
        // Stopped by the user while the game runs: it stays stopped until the game closes and opens again.
        QCOMPARE(policy.tick(true, false, 100000), Action::Start); policy.started(true); policy.stoppedByUser();
        QCOMPARE(policy.tick(true, false, 103000), Action::None); QVERIFY(policy.held());
        QCOMPARE(policy.tick(false, false, 106000), Action::None); QVERIFY(!policy.held()); QCOMPARE(policy.tick(true, false, 109000), Action::Start);
        // A replay that fails is not started again in a loop.
        policy.failed(); QCOMPARE(policy.tick(true, false, 112000), Action::None);
        // A replay the user started is the user's to stop, game or not.
        QCOMPARE(policy.tick(false, false, 115000), Action::None); policy.started(false);
        QCOMPARE(policy.tick(false, true, 118000), Action::None); QCOMPARE(policy.tick(false, true, 118000 + 2 * grace), Action::None);
        // Leaving the mode while an automatic replay runs leaves it running.
        policy.started(true); policy.setMode("off"); QCOMPARE(policy.tick(false, true, 300000), Action::None); QCOMPARE(policy.tick(false, true, 300000 + 2 * grace), Action::None);
    }
    void runningProgramsAreFoundByTheirFullPath() {
        const auto self = QCoreApplication::applicationFilePath();
        QCOMPARE(runningPrograms({self}), QStringList({self}));
        QCOMPARE(runningPrograms({QDir::toNativeSeparators(self).toUpper(), "C:/Absent/" + QFileInfo(self).fileName()}), QStringList({QDir::toNativeSeparators(self).toUpper()}));
        QVERIFY(runningPrograms({}).isEmpty());
    }
    void journalStaysSmallKeepsThePreviousFileAndFoldsRepeats() {
        QTemporaryDir directory; LogFile log(directory.filePath("logs"), 2000);
        log.write("INFO", "Clipsapp démarre."); for (int index = 0; index < 50; ++index) log.write("WARN", "Le même avertissement");
        log.write("INFO", "Ligne\nsur deux lignes");
        auto lines = log.tail(10); QCOMPARE(lines.size(), 5);
        QVERIFY(lines[0].endsWith("INFO   Clipsapp démarre.")); QVERIFY(lines[1].endsWith("Le même avertissement")); QVERIFY(lines[2].contains("répété 49 fois")); QVERIFY(lines[3].endsWith("Ligne")); QVERIFY(lines[4].trimmed() == "sur deux lignes");
        // Past its size, the file becomes the previous one; the one before that goes.
        for (int index = 0; index < 100; ++index) log.write("INFO", QStringLiteral("Message %1").arg(index));
        QVERIFY(QFileInfo(log.currentPath()).size() <= 2000); QVERIFY(QFileInfo(log.previousPath()).size() <= 2000); QCOMPARE(QDir(directory.filePath("logs")).entryList(QDir::Files).size(), 2);
        lines = log.tail(3); QCOMPARE(lines.size(), 3); QVERIFY(lines.last().endsWith("Message 99")); QVERIFY(lines.first().endsWith("Message 97"));
        // What is shared does not carry the name of the account.
        const auto home = QDir::homePath(); QCOMPARE(withoutHome(home + "/Videos/Clipsapp/a.mp4"), QString("~/Videos/Clipsapp/a.mp4")); QCOMPARE(withoutHome(QDir::toNativeSeparators(home) + "\\x"), QString("~\\x"));
    }
    void loginStartIsAddedRepairedAndRemoved() {
#ifdef Q_OS_WIN
        const LoginFixture login;
        const auto& location = login.location;
        QString error;
        QSettings(location, QSettings::NativeFormat).setValue("Voisin", "C:/voisin.exe");
        QVERIFY(!loginStartWorks(location));
        QVERIFY2(setLoginStart(location, QCoreApplication::applicationFilePath(), true, error), qPrintable(error)); QVERIFY(loginStartWorks(location));
        QCOMPARE(QSettings(location, QSettings::NativeFormat).value("Clipsapp").toString(), loginStartCommand(QCoreApplication::applicationFilePath()));
        QVERIFY(loginStartCommand("C:/Mes jeux/Clipsapp/Clipsapp.exe") == QStringLiteral("\"C:\\Mes jeux\\Clipsapp\\Clipsapp.exe\" --autostart"));
        // A folder that moved leaves an entry that starts nothing.
        QVERIFY(setLoginStart(location, "C:/Absent/Clipsapp.exe", true, error)); QVERIFY(!loginStartWorks(location));
        QVERIFY(setLoginStart(location, QCoreApplication::applicationFilePath(), false, error)); QVERIFY(!loginStartWorks(location));
        QSettings run(location, QSettings::NativeFormat); QVERIFY(!run.contains("Clipsapp")); QCOMPARE(run.value("Voisin").toString(), QString("C:/voisin.exe"));
#else
        QSKIP("The session of Linux is checked on Linux.");
#endif
    }
    void uninstallRemovesOnlyThisCopysTracesAndNeverTheClips() {
#ifdef Q_OS_WIN
        QTemporaryDir directory; QString error;
        QVERIFY(directory.isValid());
        const auto install = directory.filePath("Clipsapp"), executable = install + "/Clipsapp.exe", other = directory.filePath("Autre copie/Clipsapp.exe");
        for (const auto& path : {executable, other}) { QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath())); QFile file(path); QVERIFY(file.open(QIODevice::WriteOnly)); file.write("exe"); }
        const auto programs = directory.filePath("Programs"), config = directory.filePath("AppData/Clipsapp");
        const LoginFixture login;
        const auto& location = login.location;
        auto settings = AppConfig::defaults(); const auto saveLibrary = [&](const QString& library) { settings.libraryPath = library; QString failure; return ConfigStore(config).save(settings, failure); };
        QVERIFY(setStartMenuShortcut(programs, executable, true, error)); QVERIFY(setLoginStart(location, executable, true, error));
        // Clips kept inside the folder about to be deleted: nothing is touched, and the script stops.
        QVERIFY(saveLibrary(install + "/Mes clips"));
        auto result = removeTraces({install, executable, config, programs, location, false});
        QCOMPARE(result.code, int(UninstallClipsInside)); QVERIFY(startMenuShortcutWorks(programs)); QVERIFY(loginStartWorks(location)); QVERIFY(QFile::exists(config + "/settings.json"));
        // Kept settings stay where they are; the shortcut and the session start go.
        QVERIFY(saveLibrary(directory.filePath("Vidéos/Clipsapp")));
        result = removeTraces({install, executable, config, programs, location, true});
        QCOMPARE(result.code, int(UninstallDone)); QVERIFY(!QFileInfo::exists(startMenuShortcut(programs))); QVERIFY(loginStartProgram(location).isEmpty()); QVERIFY(QFile::exists(config + "/settings.json"));
        // Those of another copy stay; settings not kept go, with the empty folder of the publisher above them.
        QVERIFY(setStartMenuShortcut(programs, other, true, error)); QVERIFY(setLoginStart(location, other, true, error));
        result = removeTraces({install, executable, config, programs, location, false});
        QCOMPARE(result.code, int(UninstallDone)); QVERIFY(startMenuShortcutWorks(programs)); QCOMPARE(loginStartProgram(location), QDir::toNativeSeparators(other));
        QVERIFY(!QFileInfo::exists(config)); QVERIFY(QFileInfo::exists(directory.filePath("AppData")));
        // Nothing left to remove is not a failure.
        QCOMPARE(removeTraces({install, executable, config, programs, location, false}).code, int(UninstallDone));
#else
        QSKIP("The uninstall script is a Windows one.");
#endif
    }
    void eachGameKeepsItsOwnLevelsOverTheUsualOnes() {
        const TrackMix general{{"micro", 1.2}, {"jeu", 0.9}}; const QMap<QString, TrackMix> games{{"ARC Raiders", TrackMix{{"jeu", 0.5}}}};
        const auto arc = mixForGame(general, games, "ARC Raiders"); QCOMPARE(arc.value("jeu"), 0.5); QCOMPARE(arc.value("micro"), 1.2);
        QCOMPARE(mixForGame(general, games, "EA SPORTS FC 27"), general); QCOMPARE(mixForGame(general, games, {}), general);
        // Saved and read again, with what each game learns from and what it refused.
        auto config = AppConfig::defaults(); config.gameMixes = games; config.gameMixHistory.insert("ARC Raiders", {TrackMix{{"jeu", 0.5}}, TrackMix{{"jeu", 0.45}}}); config.gameMixDeclined.insert("EA SPORTS FC 27", TrackMix{{"jeu", 0.7}});
        AppConfig loaded; QString error; QVERIFY2(AppConfig::fromJson(config.toJson(), loaded, error), qPrintable(error));
        QCOMPARE(loaded.gameMixes, config.gameMixes); QCOMPARE(loaded.gameMixHistory.value("ARC Raiders").size(), 2); QCOMPARE(loaded.gameMixDeclined.value("EA SPORTS FC 27").value("jeu"), 0.7);
        QVERIFY(!loaded.gameMixHistory.contains("EA SPORTS FC 27"));
    }
    void theCaptureSaysWhichStageMadeItLoseImages() {
        // 60 images per second: an image has 16,7 ms. Nine in time, then one whose encoding took 40 ms and cost two.
        CapturePace pace; for (int image = 0; image < 9; ++image) pace.add(60, 200, 1500, 4000, 300, 0, image % 3 == 0);
        pace.add(60, 100, 2000, 40000, 300, 2, false);
        QCOMPARE(pace.images, 10); QCOMPARE(pace.lost, 2); QCOMPARE(pace.repeated, 3); QCOMPARE(pace.over[CapturePace::Encode], 1); QCOMPARE(pace.over[CapturePace::Read], 0);
        QVERIFY(qAbs(pace.lostShare() - 2.0 / 12.0) < 1e-9);
        const auto summary = paceSummary(pace);
        QVERIFY2(summary.startsWith(QStringLiteral("10 images, 2 perdues (16,7 %), 3 répétées")), qPrintable(summary));
        QVERIFY2(summary.contains(QStringLiteral("encodage 7,6 / 40,0 ms")) && summary.contains(QStringLiteral("lecture de l'écran 1,6 / 2,0 ms")) && summary.contains(QStringLiteral("réveil en retard de 0,2 / 0,2 ms")), qPrintable(summary));
        QVERIFY(paceVerdict(pace).contains(QStringLiteral("l'encodeur ne suit pas")));
        // Each stage has its own words; nothing lost, nothing to explain.
        CapturePace late; late.add(60, 30000, 1000, 3000, 200, 1, false); QVERIFY(paceVerdict(late).contains(QStringLiteral("réveillé en retard")));
        CapturePace reading; reading.add(60, 100, 25000, 3000, 200, 1, false); QVERIFY(paceVerdict(reading).contains(QStringLiteral("lecture de l'écran")));
        CapturePace fine; fine.add(60, 100, 1000, 3000, 200, 0, false); QVERIFY(paceVerdict(fine).isEmpty());
        // Lost without any image over its time by itself: the stage that ran longest at its worst.
        CapturePace spread; spread.add(60, 100, 6000, 5000, 200, 1, false); QVERIFY(paceVerdict(spread).contains(QStringLiteral("lecture de l'écran")));
        // Periods add up into the whole capture.
        CapturePace whole = pace; whole.merge(late); QCOMPARE(whole.images, 11); QCOMPARE(whole.lost, 3); QCOMPARE(whole.maxUs[CapturePace::Wake], 30000); QCOMPARE(whole.over[CapturePace::Wake], 1);
        MachineLoad load; QVERIFY(loadSummary(load).isEmpty());
        load.processor = 83; load.memory = 71; load.graphics = 99; load.graphicsTop = 91; load.graphicsTopName = "Fortnite"; load.encoder = 45;
        QCOMPARE(loadSummary(load), QStringLiteral("processeur 83 %, mémoire 71 %, carte graphique 99 % (dont Fortnite 91 %), encodeur vidéo 45 %"));
    }
    void aDiagnosticPutsWhatStandsOutFirst() {
        // A machine and a capture with nothing wrong: nothing is said.
        DiagnosticFacts calm; calm.clipWidth = 1920; calm.clipHeight = 1080; calm.clipFps = 60; calm.screenTarget = true; calm.screenWidth = 1920; calm.screenHeight = 1080; calm.screenHertz = 144;
        calm.screenAdapter = calm.captureAdapter = "NVIDIA GeForce RTX 3070 Ti"; calm.encoder = "h264_nvenc"; calm.load.processor = 20; calm.load.graphics = 40; calm.load.memory = 50; calm.freeBytes = 200LL * 1073741824;
        QVERIFY2(diagnosticFindings(calm).isEmpty(), qPrintable(diagnosticFindings(calm).join('|')));
        // Images lost come first, with their cause; then whatever else weighs on the capture.
        auto bad = calm; bad.lostShare = 0.123; bad.verdict = "Cause probable : l'encodeur ne suit pas."; bad.recorders = QStringList{"Medal", "OBS Studio"}; bad.onBattery = true;
        bad.clipWidth = 2560; bad.clipHeight = 1440; bad.screenHertz = 50; bad.screenHdr = true; bad.screenAdapter = "Intel(R) UHD Graphics"; bad.encoder = "h264_mf";
        bad.load.graphics = 99; bad.load.graphicsTop = 92; bad.load.graphicsTopName = "FortniteClient-Win64-Shipping"; bad.load.processor = 95; bad.load.memory = 93; bad.freeBytes = 2LL * 1073741824;
        const auto found = diagnosticFindings(bad); const auto all = found.join('|');
        QVERIFY2(found.value(0).startsWith(QStringLiteral("La capture a perdu 12,3 % de ses images. Cause probable : l'encodeur ne suit pas.")), qPrintable(all));
        QVERIFY2(found.value(1).startsWith(QStringLiteral("Medal, OBS Studio sont ouverts en même temps que Clipsapp")), qPrintable(all));
        for (const auto& expected : {QStringLiteral("sur batterie"), QStringLiteral("2560 × 1440 alors que l'écran capturé fait 1920 × 1080"), QStringLiteral("60 FPS demandés pour un écran à 50 Hz"), QStringLiteral("en HDR"), QStringLiteral("« Intel(R) UHD Graphics » et la capture tourne sur « NVIDIA GeForce RTX 3070 Ti »"),
                                     QStringLiteral("h264_mf"), QStringLiteral("carte graphique est à 99 % à l'instant, dont 92 % pour FortniteClient-Win64-Shipping"), QStringLiteral("processeur est à 95 %"), QStringLiteral("mémoire est occupée à 93 %"), QStringLiteral("2,0 Gio sur le disque")})
            QVERIFY2(all.contains(expected), qPrintable(expected + QStringLiteral(" absent de ") + all));
        QCOMPARE(found.size(), 12);
        // The saver says more than the battery; a screen that stands in is said, a capture left on black too.
        auto saving = calm; saving.onBattery = saving.powerSaver = true; QCOMPARE(diagnosticFindings(saving).size(), 1); QVERIFY(diagnosticFindings(saving).first().contains(QStringLiteral("économiseur")));
        auto replaced = calm; replaced.standIn = "Écran 2"; QVERIFY(diagnosticFindings(replaced).value(0).contains(QStringLiteral("Écran 2 est capturé à sa place")));
        auto black = calm; black.screenLost = true; QVERIFY(diagnosticFindings(black).value(0).contains(QStringLiteral("noirs")));
        // A window is neither bigger nor slower than a screen it is not compared to.
        auto window = calm; window.screenTarget = false; window.clipWidth = 3840; window.clipHeight = 2160; QVERIFY(diagnosticFindings(window).isEmpty());
    }
    void aGameIsRecognisedByWhatProvesItAndNamedByItsStore() {
        QTemporaryDir directory; const auto write = [&](const QString& path, const QByteArray& content = "x") { const auto full = directory.filePath(path); if (!QDir().mkpath(QFileInfo(full).absolutePath())) return QString(); QFile file(full); if (!file.open(QIODevice::WriteOnly)) return QString(); file.write(content); return full; };
        // Steam: the library says the name of the game installed in the folder, which is not always that of the folder.
        const auto counter = write("Steam/steamapps/common/Counter-Strike Global Offensive/game/bin/win64/cs2.exe");
        write("Steam/steamapps/appmanifest_730.acf", "\"AppState\"\n{\n\t\"name\"\t\t\"Counter-Strike 2\"\n\t\"installdir\"\t\t\"Counter-Strike Global Offensive\"\n}\n");
        write("Steam/steamapps/appmanifest_620.acf", "\"AppState\"\n{\n\t\"name\"\t\t\"Portal 2\"\n\t\"installdir\"\t\t\"Portal 2\"\n}\n");
        auto facts = gameFacts(counter); QVERIFY(facts.game); QCOMPARE(facts.name, QString("Counter-Strike 2")); QCOMPARE(facts.proof, QStringLiteral("installé par Steam"));
        // Without its manifest the game is still one, and keeps the name of its folder.
        facts = gameFacts(write("Steam/steamapps/common/Sans Manifeste/jeu.exe")); QVERIFY(facts.game); QVERIFY(facts.name.isEmpty());
        // Epic: the game installed in the folder names every program of it; what Epic launches and does not call a game is none.
        const auto epic = directory.filePath("Manifests"); const auto install = QDir::toNativeSeparators(directory.filePath("Epic Games/Fortnite"));
        const auto item = [&](const QString& name, const QString& launch, const QString& category) { return QJsonDocument(QJsonObject{{"DisplayName", name}, {"InstallLocation", install}, {"LaunchExecutable", launch}, {"AppCategories", QJsonArray{category, "applications"}}}).toJson(); };
        write("Manifests/A.item", item("Unreal Editor pour Fortnite", "FortniteGame/Binaries/Win64/UnrealEditorFortnite-Win64-Shipping.exe", "addons/launchable"));
        write("Manifests/B.item", item("Fortnite", "FortniteGame/Binaries/Win64/FortniteBootstrapper.exe", "games")); write("Manifests/C.item", "pas du JSON");
        facts = gameFacts(write("Epic Games/Fortnite/FortniteGame/Binaries/Win64/FortniteClient-Win64-Shipping.exe"), epic); QVERIFY(facts.game); QCOMPARE(facts.name, QString("Fortnite")); QCOMPARE(facts.proof, QStringLiteral("installé par Epic Games"));
        facts = gameFacts(write("Epic Games/Fortnite/FortniteGame/Binaries/Win64/UnrealEditorFortnite-Win64-Shipping.exe"), epic); QVERIFY(!facts.game); QVERIFY(facts.settled); QCOMPARE(facts.name, QString("Unreal Editor pour Fortnite"));
        // A folder that only begins like that of a game is another folder.
        facts = gameFacts(write("Epic Games/Fortnite Outils/outil.exe"), epic); QVERIFY(facts.name.isEmpty());
        // Elsewhere, the files of an engine or of a store beside the program, or the way it is named.
        const auto unity = write("Ailleurs/Petit Jeu/PetitJeu.exe"); QVERIFY(!gameFacts(unity, epic).game); write("Ailleurs/Petit Jeu/UnityPlayer.dll"); QVERIFY(gameFacts(unity, epic).game);
        const auto data = write("Ailleurs/Vieux Jeu/Vieux.exe"); QVERIFY(QDir().mkpath(directory.filePath("Ailleurs/Vieux Jeu/Vieux_Data"))); QVERIFY(gameFacts(data).game);
        QVERIFY(gameFacts(write("Ailleurs/Autre/Binaries/Win64/Autre-Win64-Shipping.exe")).game);
        // A tool is no game, until the user follows it for the automatic replay: then it is one, whatever its version.
        const auto tool = write("Outils/1.4.2/Montage.exe"); QVERIFY(!gameFacts(tool, epic).game);
        declareGames({directory.filePath("Outils/1.3.0/Montage.exe")}); facts = gameFacts(tool, epic); QVERIFY(facts.game); QVERIFY(facts.proof.contains(QStringLiteral("replay automatique")));
        declareGames({}); QVERIFY(!gameFacts(tool, epic).game);
    }
    void theFolderOfAGameIsTheOneItAlreadyHasUnderAnotherSpelling() {
        QTemporaryDir directory; const auto root = directory.path(); for (const auto* name : {"ARK_ Survival Ascended", "EA SPORTS FC 27", "Fortnite"}) QVERIFY(QDir(root).mkpath(name));
        QCOMPARE(categoryFolder(root, "ARK Survival Ascended"), QDir::cleanPath(root + "/ARK_ Survival Ascended")); QCOMPARE(categoryFolder(root, "ARK: Survival Ascended"), QDir::cleanPath(root + "/ARK_ Survival Ascended"));
        QCOMPARE(categoryFolder(root, QString::fromUtf8("EA SPORTS FC\u2122 27")), QDir::cleanPath(root + "/EA SPORTS FC 27")); QCOMPARE(categoryFolder(root, "fortnite"), QDir::cleanPath(root + "/Fortnite"));
        // Another game, or a name without a letter, has a folder of its own.
        QCOMPARE(categoryFolder(root, "ARK Survival Evolved"), QDir::cleanPath(root + "/ARK Survival Evolved")); QCOMPARE(categoryFolder(root, "???"), QDir::cleanPath(root + "/___"));
    }
    void aScreenThatIsGoneIsStoodInForByTheMainScreenThenTheOthers() {
#ifdef Q_OS_WIN
        const auto screen = [](quintptr handle, const QString& path, bool primary) { WindowsMonitor monitor; monitor.handle = reinterpret_cast<void*>(handle); monitor.device = QStringLiteral("\\\\.\\DISPLAY%1").arg(handle); monitor.path = path; monitor.number = int(handle); monitor.primary = primary; return monitor; };
        const auto order = [](const QList<WindowsMonitor>& screens) { QStringList names; for (const auto& item : screens) names << monitorName(item); return names.join(' '); };
        const QList<WindowsMonitor> all{screen(1, "side", false), screen(2, "main", true), screen(3, "third", false)};
        // The screen chosen comes first, main or not; then the main screen, then the rest as Windows lists them.
        QCOMPARE(order(captureCandidates("screen:side", all)), QStringLiteral("Écran 1 Écran 2 Écran 3"));
        QCOMPARE(order(captureCandidates("screen:third", all)), QStringLiteral("Écran 3 Écran 2 Écran 1"));
        QCOMPARE(order(captureCandidates("screen:main", all)), QStringLiteral("Écran 2 Écran 1 Écran 3"));
        // Gone, the main screen stands in for it; the main screen gone too, whichever is left.
        QCOMPARE(order(captureCandidates("screen:unplugged", all)), QStringLiteral("Écran 2 Écran 1 Écran 3"));
        QCOMPARE(order(captureCandidates("screen:main", {all[0], all[2]})), QStringLiteral("Écran 1 Écran 3"));
        // A target written before paths names the device, and no screen at all leaves nothing to show.
        QCOMPARE(order(captureCandidates("screen:\\\\.\\DISPLAY3", all)), QStringLiteral("Écran 3 Écran 2 Écran 1"));
        QVERIFY(captureCandidates("screen:main", {}).isEmpty());
#endif
    }
    void versionOnePreferences() {
        auto cfg=AppConfig::defaults();
        QVERIFY(cfg.screenshotToClipboard); QVERIFY(!cfg.permanentDelete);
        QCOMPARE(cfg.recordSoundId,QString("Nacre"));
        cfg.clipSavedSound=false; cfg.clipSavedSoundVolume=21;
        cfg.clipSavedSoundId="duo"; cfg.screenshotSoundId="shutter";
        cfg.recordSoundId="beep"; cfg.stopSoundId="drop";
        auto old=cfg.toJson(); old.remove("soundDefaultsVersion");
        old.remove("permanentDelete");
        auto shots=old.value("screenshots").toObject(); shots.remove("copyToClipboard");
        old.insert("screenshots",shots);
        AppConfig upgraded; QString error;
        QVERIFY2(AppConfig::fromJson(old,upgraded,error),qPrintable(error));
        QCOMPARE(upgraded.clipSavedSoundId,QString("Clip")); QCOMPARE(upgraded.screenshotSoundId,QString("Capture"));
        QCOMPARE(upgraded.recordSoundId,QString("Nacre")); QCOMPARE(upgraded.stopSoundId,QString("Fin"));
        QVERIFY(!upgraded.clipSavedSound); QCOMPARE(upgraded.clipSavedSoundVolume,21);
        QVERIFY(upgraded.screenshotToClipboard); QVERIFY(!upgraded.permanentDelete);
        cfg.permanentDelete=true; cfg.screenshotToClipboard=false;
        QVERIFY2(AppConfig::fromJson(cfg.toJson(),upgraded,error),qPrintable(error));
        QCOMPARE(upgraded.clipSavedSoundId,QString("duo")); QCOMPARE(upgraded.screenshotSoundId,QString("shutter"));
        QCOMPARE(upgraded.recordSoundId,QString("beep")); QCOMPARE(upgraded.stopSoundId,QString("drop"));
        QVERIFY(upgraded.permanentDelete); QVERIFY(!upgraded.screenshotToClipboard);
    }
    void screenshotSettingsRoundTripAndNeverShareTheReplayShortcut() {
        auto config = AppConfig::defaults(); QCOMPARE(config.screenshotHotkey, QString("Ctrl+Alt+F11")); QVERIFY(config.screenshotSound); QCOMPARE(config.screenshotSoundId, QString("Capture"));
        config.screenshotHotkey = "Ctrl+Shift+S"; config.screenshotSound = false; config.screenshotSoundId = "chime"; config.screenshotSoundVolume = 35;
        AppConfig loaded; QString error; QVERIFY2(AppConfig::fromJson(config.toJson(), loaded, error), qPrintable(error));
        QCOMPARE(loaded.screenshotHotkey, QString("Ctrl+Shift+S")); QVERIFY(!loaded.screenshotSound); QCOMPARE(loaded.screenshotSoundId, QString("chime")); QCOMPARE(loaded.screenshotSoundVolume, 35);
        // One shortcut cannot save a clip and take a screenshot.
        config.screenshotHotkey = config.profiles.first().replay.hotkey; QVERIFY(!config.validationErrors().isEmpty());
        // A file from before screenshots, whose replay already uses their default, still loads: they take another.
        auto json = AppConfig::defaults().toJson(); json.remove("screenshots"); auto profiles = json.value("profiles").toArray(); auto profile = profiles.first().toObject(); auto replay = profile.value("replay").toObject();
        replay.insert("hotkey", "Ctrl+Alt+F11"); profile.insert("replay", replay); profiles.replace(0, profile); json.insert("profiles", profiles);
        QVERIFY2(AppConfig::fromJson(json, loaded, error), qPrintable(error)); QCOMPARE(loaded.screenshotHotkey, QString("Ctrl+Alt+F12"));
    }
    void screenshotsAreListedApartFromTheClips() {
        QTemporaryDir directory; const auto write = [&directory](const QString& name) { QDir().mkpath(QFileInfo(directory.filePath(name)).absolutePath()); QFile file(directory.filePath(name)); return file.open(QIODevice::WriteOnly) && file.write("x") == 1; };
        for (const auto& name : {"ARC Raiders/clip.mp4", "Screenshots/ARC Raiders/vue.png", "Screenshots/Photo.JPG", "Screenshots/ARC Raiders/notes.txt", "Screenshots/ARC Raiders/vidéo.mp4"}) QVERIFY(write(name));
        const auto clips = scanLibrary(directory.path()); QCOMPARE(clips.clips.size(), 1); QCOMPARE(clips.clips.first().name, QString("clip"));
        QCOMPARE(screenshotsDirectory(directory.path()), directory.filePath("Screenshots"));
        auto images = scanImages(screenshotsDirectory(directory.path())).clips; QCOMPARE(images.size(), 2);
        std::sort(images.begin(), images.end(), [](const auto& left, const auto& right) { return left.name < right.name; });
        QCOMPARE(images[0].name, QString("Photo")); QCOMPARE(images[0].game, QString("Non classé")); QCOMPARE(images[1].game, QString("ARC Raiders")); QCOMPARE(images[1].format, QString("PNG"));
        QVERIFY(isImageFile("a.webp")); QVERIFY(isImageFile("B.JPEG")); QVERIFY(!isImageFile("c.mp4"));
        const auto name = capturedFileName("ARC Raiders", "png"); QVERIFY(name.startsWith("ARC Raiders-20")); QVERIFY(name.endsWith(".png")); QVERIFY(name != capturedFileName("ARC Raiders", "png"));
    }
    void settingsComeUpOneFolderWithoutReplacingAnything() {
        QTemporaryDir directory; const auto config = directory.filePath("Clipsapp"), earlier = config + "/Clipsapp";
        const auto write = [](const QString& path, const QByteArray& content) { QDir().mkpath(QFileInfo(path).absolutePath()); QFile file(path); return file.open(QIODevice::WriteOnly) && file.write(content) == content.size(); };
        const auto read = [](const QString& path) { QFile file(path); return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("<absent>"); };
        QVERIFY(write(earlier + "/settings.json", "réglages")); QVERIFY(write(earlier + "/library-tags.json", "classement")); QVERIFY(write(earlier + "/logs/clipsapp.log", "journal"));
        adoptEarlierSettings(earlier, config);
        QCOMPARE(read(config + "/settings.json"), QByteArray("réglages")); QCOMPARE(read(config + "/library-tags.json"), QByteArray("classement")); QCOMPARE(read(config + "/logs/clipsapp.log"), QByteArray("journal"));
        QVERIFY(!QFileInfo::exists(earlier));
        // Something already in the new folder stays; what could not come up waits in the old one.
        QVERIFY(write(earlier + "/settings.json", "anciens")); QVERIFY(write(earlier + "/cache/index.json", "{}"));
        adoptEarlierSettings(earlier, config);
        QCOMPARE(read(config + "/settings.json"), QByteArray("réglages")); QCOMPARE(read(config + "/cache/index.json"), QByteArray("{}")); QCOMPARE(read(earlier + "/settings.json"), QByteArray("anciens"));
        // Nothing to bring, or the same folder: nothing happens.
        adoptEarlierSettings(directory.filePath("absent"), config); adoptEarlierSettings(config, config); QVERIFY(QFile::exists(config + "/settings.json"));
        QVERIFY(defaultConfigDirectory().endsWith("/Clipsapp")); QVERIFY(!defaultConfigDirectory().endsWith("Clipsapp/Clipsapp"));
    }
    void quickSyncGoesBackToAutomaticAndTheSavedSoundRoundTrips() {
        auto config = AppConfig::defaults(); QCOMPARE(config.clipSavedSoundId, QString("Clip")); QCOMPARE(config.clipSavedSoundVolume, 50);
        config.clipSavedSoundId = "chime"; config.clipSavedSoundVolume = 80;
        auto json = config.toJson(); AppConfig loaded; QString error; QVERIFY2(AppConfig::fromJson(json, loaded, error), qPrintable(error));
        QCOMPARE(loaded.clipSavedSoundId, QString("chime")); QCOMPARE(loaded.clipSavedSoundVolume, 80);
        json.insert("clipSavedSoundVolume", 250); QVERIFY(AppConfig::fromJson(json, loaded, error)); QCOMPARE(loaded.clipSavedSoundVolume, 100);
        // A profile saved with Intel Quick Sync, offered once and never working, still loads.
        auto profiles = json.value("profiles").toArray(); auto profile = profiles.first().toObject(); auto video = profile.value("video").toObject();
        video.insert("encoder", "qsv"); profile.insert("video", video); profiles.replace(0, profile); json.insert("profiles", profiles);
        QVERIFY2(AppConfig::fromJson(json, loaded, error), qPrintable(error)); QCOMPARE(loaded.profiles.first().video.encoder, QString("auto"));
        config.profiles.first().video.encoder = "qsv"; QVERIFY(!config.validationErrors().isEmpty());
    }
    void anUpdateToTheRuntimeFolderLeavesOnlyTheExecutableAtTheRoot() {
        QTemporaryDir directory; const QDir install(directory.filePath("Clipsapp")), staged(directory.filePath("Clipsapp/.update/new"));
        const auto write = [](const QString& path, const QByteArray& content) { QDir().mkpath(QFileInfo(path).absolutePath()); QFile file(path); return file.open(QIODevice::WriteOnly) && file.write(content) == content.size(); };
        // 0.8.2, as published: everything beside the executable, its list at the root.
        const QStringList flat{"Clipsapp.exe", "Qt6Core.dll", "platforms/qwindows.dll", "third_party/licenses/Qt-LGPL-3.0.txt", "README.md", "CHANGELOG.md"};
        for (const auto& name : flat) QVERIFY(write(install.filePath(name), "0.8.2"));
        QVERIFY(write(install.filePath("manifest.txt"), (flat.join('\n') + "\nmanifest.txt\n").toUtf8())); QVERIFY(write(install.filePath("mes notes.txt"), "à moi"));
        QVERIFY(publishedCopy(install.path()));
        const QStringList tidy{"Clipsapp.exe", "Desinstaller Clipsapp.bat", "runtime/Qt6Core.dll", "runtime/platforms/qwindows.dll", "runtime/licenses/Qt-LGPL-3.0.txt", "runtime/runtime.manifest"};
        for (const auto& name : tidy) QVERIFY(write(staged.filePath(name), "0.8.3"));
        QVERIFY(write(staged.filePath("runtime/manifest.txt"), (tidy.join('\n') + "\nruntime/manifest.txt\n").toUtf8()));
        QString error; QVERIFY2(applyUpdate(staged.path(), install.path(), "Clipsapp.exe", error), qPrintable(error));
        // Once the previous version is gone, the root keeps the executable, the script, "runtime", and what the user put there.
        clearUpdateLeftovers(install.path()); QVERIFY(!QFileInfo::exists(updateWorkDirectory(install.path())));
        QCOMPARE(install.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase), QStringList({"Clipsapp.exe", "Desinstaller Clipsapp.bat", "mes notes.txt", "runtime"}));
        QVERIFY(publishedCopy(install.path())); QVERIFY(QFile::exists(install.filePath("runtime/platforms/qwindows.dll")));
        // An update made by 0.8.2 set the files aside but left their folders: they go with its leftovers,
        // unless something else is in them.
        QTemporaryDir other; const QDir earlier(other.path());
        QVERIFY(earlier.mkpath("platforms")); QVERIFY(write(earlier.filePath("tls/mon fichier.txt"), "à moi"));
        QVERIFY(write(earlier.filePath(".update/old-1/manifest.txt"), "platforms/qwindows.dll\ntls/qschannelbackend.dll\nmanifest.txt\n"));
        clearUpdateLeftovers(earlier.path());
        QVERIFY(!QFileInfo::exists(earlier.filePath("platforms"))); QVERIFY(QFile::exists(earlier.filePath("tls/mon fichier.txt"))); QVERIFY(!QFileInfo::exists(earlier.filePath(".update")));
    }
    void folderWatcherSeesTheWholeTreeWithoutHoldingIt() {
        QTemporaryDir directory; QVERIFY(QDir().mkpath(directory.filePath("Jeu")));
        FolderWatcher watcher; QSignalSpy changes(&watcher, &FolderWatcher::changed); watcher.watch(directory.path()); QVERIFY(watcher.watching());
        const auto touched = [&changes](const QString& path) { for (const auto& signal : changes) for (const auto& changed : signal.first().toStringList()) if (changed == path) return true; return false; };
        QFile clip(directory.filePath("Jeu/clip.mp4")); QVERIFY(clip.open(QIODevice::WriteOnly)); clip.write("clip"); clip.close();
        QTRY_VERIFY_WITH_TIMEOUT(touched("Jeu/clip.mp4"), 3000);
        // The folders stay the user's: they can be renamed and removed while they are followed.
        QVERIFY(QDir(directory.path()).rename("Jeu", "Autre jeu")); QTRY_VERIFY_WITH_TIMEOUT(touched("Autre jeu"), 3000);
        QVERIFY(QDir(directory.filePath("Autre jeu")).removeRecursively()); QVERIFY(!QFileInfo::exists(directory.filePath("Autre jeu")));
        // Asked again for the same folder, nothing restarts; another folder, or none, replaces it.
        watcher.watch(directory.path()); QVERIFY(watcher.watching());
        watcher.watch(QString()); QVERIFY(!watcher.watching()); watcher.watch(directory.filePath("absent")); QVERIFY(!watcher.watching());
        // A folder created since is followed when asked again.
        QVERIFY(QDir().mkpath(directory.filePath("absent"))); watcher.watch(directory.filePath("absent")); QVERIFY(watcher.watching());
    }
    void crashReportsAreAnnouncedOnce() {
        QTemporaryDir directory; QVERIFY(unseenCrashReport(directory.path()).isEmpty());
        QFile report(directory.filePath("crash-20261014-101500.dmp")); QVERIFY(report.open(QIODevice::WriteOnly)); report.write("MDMP"); report.close();
        QCOMPARE(unseenCrashReport(directory.path()), report.fileName()); QVERIFY(unseenCrashReport(directory.path()).isEmpty());
        QTest::qWait(20); QFile next(directory.filePath("crash-20261014-111500.dmp")); QVERIFY(next.open(QIODevice::WriteOnly)); next.write("MDMP"); next.close();
        QCOMPARE(unseenCrashReport(directory.path()), next.fileName());
    }
};
QTEST_GUILESS_MAIN(CoreTests)
#include "core_tests.moc"
