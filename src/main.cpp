#include "core/i18n.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QIcon>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <cstdio>
#include "core/app_log.h"
#include "core/config_store.h"
#include "core/update.h"
#include "core/variant.h"
#include "platform/crash_report.h"
#include "platform/game_detection.h"
#include "platform/login_start.h"
#include "platform/system_info.h"
#include "platform/uninstall.h"
#include "quick/studio.h"
#include "quick/installer.h"
#include <QtConcurrent/QtConcurrentRun>
#include "ui/update_service.h"
#include "ui/theme.h"
#include <QElapsedTimer>
#include <QThread>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
using namespace clipsapp;
void finishMigration(quick::Studio& window,const install::Locations& paths,int retries=3) {
    using Outcome=install::Retirement;
    auto* task=new QFutureWatcher<Outcome>(&window);
    QObject::connect(task,&QFutureWatcher<Outcome>::finished,&window,[task,&window,paths,retries] {
        const auto result=task->result();
        task->deleteLater();
        if (result==Outcome::Busy && retries>0) {
            QTimer::singleShot(3000,&window,[&window,paths,retries]{finishMigration(window,paths,retries-1);});
        } else if (result==Outcome::Unsafe || result==Outcome::Busy) {
            window.toast(clipsapp::trText("Version portable conservée"),clipsapp::trText("La vérification sera reprise au prochain démarrage."),"info");
        } else if (result==Outcome::Kept) {
            window.toast(clipsapp::trText("Migration terminée"),clipsapp::trText("Les autres fichiers de l’ancien dossier ont été conservés."),"folder");
        }
    });
    task->setFuture(QtConcurrent::run([paths]{return install::retirePortable(paths);}));
}
}

int main(int argc, char** argv) {
#ifdef Q_OS_WIN
    // A published copy keeps everything but its executable in "runtime": Windows finds the libraries
    // there through the manifest of the executable, and Qt its plugins through this path, given
    // before the application starts loading them. A build made from the sources has no such folder.
    {
        wchar_t executable[32768]; const DWORD length = GetModuleFileNameW(nullptr, executable, 32768);
        const auto runtime = QFileInfo(QString::fromWCharArray(executable, int(length))).dir().filePath(QStringLiteral("runtime"));
        if (length && QFileInfo(runtime).isDir()) QCoreApplication::addLibraryPath(runtime);
    }
#endif
    QApplication application(argc, argv);
    application.setApplicationName(clipsapp::appKey()); application.setOrganizationName(clipsapp::appKey()); application.setApplicationVersion(CLIPSAPP_VERSION);
    if (application.arguments().contains("--help") || application.arguments().contains("-h") || application.arguments().contains("--help-all")) {
        const auto args=application.arguments();
        const int folder=args.indexOf("--data-dir");
        const auto profile=folder>=0?args.value(folder+1):clipsapp::defaultConfigDirectory();
        clipsapp::AppConfig options;
        QString error;
        if (!profile.isEmpty() && clipsapp::ConfigStore(profile).load(options,error))
            clipsapp::UiLanguage::instance().select(options.language=="en");
    }
    QCommandLineParser parser; parser.setApplicationDescription(clipsapp::trText("Bibliothèque locale et configuration de clips vidéo")); parser.addHelpOption(); parser.addVersionOption();
    parser.addOption({"data-dir", clipsapp::trText("Dossier de configuration alternatif"), "directory"});
    parser.addOption({"smoke-test", clipsapp::trText("Vérifier le démarrage et la sauvegarde, puis quitter")});
    parser.addOption({"previews-dir", clipsapp::trText("Dossier des captures de l'interface en mode smoke-test"), "directory"});
    parser.addOption({"updated-from", clipsapp::trText("Version remplacée par une mise à jour qui vient d'être installée"), "version"});
    parser.addOption({"quit", clipsapp::trText("Fermer la copie de Clipsapp en cours, comme « Quitter » dans le menu de son icône")});
    parser.addOption({"autostart", clipsapp::trText("Lancement à l'ouverture de la session : attendre dans la zone de notification")});
    parser.addOption({"update-failed",clipsapp::trText("Signaler une mise à jour interrompue au redémarrage")});
    parser.addOption({"setup",clipsapp::trText("Ouvrir l’assistant d’installation")});
    parser.addOption({"migrate-portable",clipsapp::trText("Transférer cette édition portable via l’assistant")});
    parser.addOption({"prepare-remove",clipsapp::trText("Vérifier la désinstallation pour le compte courant")});
    parser.addOption({"verify-distribution",clipsapp::trText("Vérifier le contenu de l’archive sans l’installer")});
    for (const auto& option:{"setup-test-root","finish-test-migration"}) {
        QCommandLineOption test(QString::fromLatin1(option));
        if (test.names().first()=="setup-test-root") test.setValueName("directory");
        test.setFlags(QCommandLineOption::HiddenFromHelp);
        parser.addOption(test);
    }
    parser.addOption({"uninstall",clipsapp::trText("Désinstallation des anciennes éditions portables")});
    parser.addOption({"keep-settings", clipsapp::trText("Avec --uninstall : garder les réglages pour une prochaine installation")}); parser.process(application);
    const bool smoke = parser.isSet("smoke-test");
    if (smoke && (parser.value("data-dir").trimmed().isEmpty() || parser.isSet("quit") ||
                  parser.isSet("autostart") || parser.isSet("uninstall"))) {
        std::fprintf(stderr, "Smoke tests require an isolated --data-dir and no session actions.\n");
        return 2;
    }
    const QString configDirectory = parser.isSet("data-dir") ? QDir(parser.value("data-dir")).absolutePath() : clipsapp::defaultConfigDirectory();
    if (smoke) {
        // The smoke test writes a temporary profile, reloads it and may export
        // screenshots. Never use a real profile, even through a junction.
        const auto isolated=[](const QString& path) {
            const auto profile=clipsapp::defaultConfigDirectory();
            return clipsapp::plainPath(path) && !clipsapp::containsPath(profile,path) &&
                   !clipsapp::containsPath(path,profile);
        };
        if (!isolated(configDirectory) || (parser.isSet("previews-dir") &&
            (parser.value("previews-dir").trimmed().isEmpty() ||
             !isolated(QDir(parser.value("previews-dir")).absolutePath())))) return 2;
    }
    application.setStyle("Fusion");
    application.setWindowIcon(clipsapp::appIcon());
    const QString installDirectory = QCoreApplication::applicationDirPath();
    const bool test=parser.isSet("setup-test-root");
    const bool realProfile=!smoke && !parser.isSet("data-dir");
    const auto places=test ? clipsapp::install::testLocations(parser.value("setup-test-root"))
                           : std::optional{realProfile ? clipsapp::install::currentUser() : clipsapp::install::Locations{}};
    if (!places || (!realProfile && parser.isSet("uninstall"))) return 21;
    const bool published=clipsapp::publishedCopy(installDirectory);
    const bool managed=realProfile && places->sameRoot(installDirectory) && places->registered();
    const bool setup=parser.isSet("setup");
    const bool remove=parser.isSet("prepare-remove");
    const bool verify=parser.isSet("verify-distribution");
    const bool complete=parser.isSet("finish-test-migration");
    const auto previous=parser.value("updated-from");
    const auto catalogue=QDir(installDirectory).filePath(clipsapp::InstallPackage::catalogue());
    const bool upgraded=!previous.isEmpty() && !clipsapp::versionOfTag(previous).isNull();
    const bool migrate=parser.isSet("migrate-portable") ||
        (realProfile && !setup && !managed && upgraded && published && QFile::exists(catalogue));
    const int operations=int(setup)+int(remove)+int(verify)+int(complete)+int(migrate);
    if ((test && operations!=1) || (operations && (!realProfile || operations!=1 || parser.isSet("quit") ||
        parser.isSet("autostart") || parser.isSet("uninstall"))) || (managed && parser.isSet("uninstall"))) return 21;
    // Do this before profile initialization, logging, a network service or a
    // global hotkey. Cancel leaves a fresh install completely untouched.
    if (remove) {
        QString error;
        return managed && clipsapp::install::prepareRemoval(*places,error)?0:22;
    }
    if (verify) {
        QString error;
        clipsapp::InstallPackage package;
        return clipsapp::inspectPackage(installDirectory,clipsapp::appKey(),package,error,true) &&
            package.version==application.applicationVersion() && clipsapp::install::probeStart(application.applicationFilePath(),error)?0:23;
    }
    if (complete) {
        if (!test || !managed) return 21;
        QString error;
        if (!clipsapp::install::probeStart(places->program(),error)) return 23;
        const auto result=clipsapp::install::retirePortable(*places);
        return (result==clipsapp::install::Retirement::Complete || result==clipsapp::install::Retirement::Kept)?0:24;
    }
    if (setup || migrate) {
        if (managed || !published || !QFile::exists(catalogue)) return 21;
        auto plan=clipsapp::install::prepare(*places,installDirectory,migrate);
        if (migrate && upgraded) plan.previous=previous;
        clipsapp::quick::SetupWizard wizard(std::move(plan),previous,!QStringLiteral(CLIPSAPP_UPDATE_REPOSITORY).isEmpty());
        const int result=wizard.run();
        if (test || setup || result==clipsapp::quick::SetupWizard::Success) return result;
        // A cancelled or failed migration remains a working portable copy.
    }
    // Up to 0.8.2, Qt's own folder put the settings in "Clipsapp\Clipsapp": they come up one level, before anything reads them.
    if (!parser.isSet("data-dir") && !clipsapp::labBuild()) clipsapp::adoptEarlierSettings(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation), configDirectory);
    // Clipsapp Lab opens the first time with the settings of Clipsapp, then keeps its own.
    const bool seeded = clipsapp::labBuild() && !smoke && !parser.isSet("data-dir") && !parser.isSet("uninstall") && !parser.isSet("quit")
        && clipsapp::seedSettings(QDir(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)).filePath(QStringLiteral("Clipsapp")), configDirectory);
    if (application.platformName() == "offscreen") {
#ifdef Q_OS_WIN
        const QDir fontDirectory(QDir(qEnvironmentVariable("WINDIR", "C:/Windows")).filePath("Fonts"));
        QFontDatabase::addApplicationFont(fontDirectory.filePath("segoeui.ttf"));
        QFontDatabase::addApplicationFont(fontDirectory.filePath("segoeuib.ttf"));
#endif
    }
    // One copy runs per set of settings. Started again while its window waits in the notification
    // area, from the Start menu for instance, the application only asks that copy to show itself.
    const auto instance=clipsapp::install::instanceName(configDirectory);
    // Asked by the uninstall script: the copy that runs closes as with clipsapp::trText("Quitter"), then what the
    // application left outside its folder goes. The script reads the outcome and deletes the folder.
    if (parser.isSet("uninstall")) {
        const clipsapp::UninstallPlan plan{QCoreApplication::applicationDirPath(), QCoreApplication::applicationFilePath(), configDirectory, QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation), clipsapp::loginStartLocation(), parser.isSet("keep-settings")};
        // Clips kept inside the folder: the replay that runs is not even stopped.
        if (!clipsapp::clipsInside(plan).isEmpty()) return clipsapp::UninstallClipsInside;
        QLocalSocket other; other.connectToServer(instance);
        if (other.waitForConnected(300)) { other.write("quit"); other.waitForBytesWritten(300); other.disconnectFromServer(); }
        const auto others = [&plan] { auto processes = clipsapp::programProcesses(plan.executable); processes.removeAll(QCoreApplication::applicationPid()); return processes; };
        // A copy that asks about unsaved settings, or a batch of Discord copies, is left to the user.
        QElapsedTimer waiting; waiting.start();
        while (!others().isEmpty() && waiting.elapsed() < 15000) QThread::msleep(200);
        if (!others().isEmpty()) return clipsapp::UninstallStillRunning;
        return clipsapp::removeTraces(plan).code;
    }
    QLocalServer running; running.setSocketOptions(QLocalServer::UserAccessOption);
    if (!smoke) {
        QLocalSocket other; other.connectToServer(instance);
        if (other.waitForConnected(300)) { other.write(parser.isSet("quit") ? "quit" : "show"); other.waitForBytesWritten(300); return 0; }
        if (parser.isSet("quit")) return 0;
        running.listen(instance);
    }
    // The journal and the crash reports live beside the settings. A smoke test leaves no trace there.
    const QString logDirectory = QDir(configDirectory).filePath(QStringLiteral("logs"));
    const bool atLogin = parser.isSet("autostart");
    if (!smoke) {
        clipsapp::installAppLog(logDirectory); clipsapp::installCrashReports(logDirectory);
        qInfo("%s %s démarre%s. %s · %s", qUtf8Printable(clipsapp::appName()), CLIPSAPP_VERSION, atLogin ? " avec la session" : "", qUtf8Printable(clipsapp::systemDescription()), qUtf8Printable(clipsapp::mediaLibraries()));
        for (const auto& adapter : clipsapp::graphicsAdapters()) qInfo("Carte graphique : %s", qUtf8Printable(adapter));
        if (seeded) qInfo("Clipsapp Lab : réglages repris de Clipsapp, sans le lancement avec la session, le raccourci du menu Démarrer ni le replay automatique.");
    }
    int code=0;
    bool relaunch=false, migrateOnExit=false, updateFailed=false;
    {
        clipsapp::quick::Studio window(configDirectory,smoke);
        if (!window.initialize()) return 1;
        if (realProfile) { window.manageStartMenu(QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation)); window.manageLoginStart(clipsapp::loginStartLocation()); }
        // The copy started again says what it wants: to see the window, or the application to end.
        QObject::connect(&running, &QLocalServer::newConnection, &window, [&running, &window] {
            while (auto* asking = running.nextPendingConnection()) {
                if (!asking->bytesAvailable()) asking->waitForReadyRead(200);
                const bool quit = asking->readAll() == "quit"; asking->deleteLater();
                if (quit) window.quit(); else window.surface();
            }
        });
        // The application lasts as long as its window, even hidden behind its icon: not as long as the last window on screen.
        if (!smoke) application.setQuitOnLastWindowClosed(false);
        // Started with the session, the window stays behind its icon, unless the settings ask for it in front
        // or there is no icon; then it comes to the front.
        if (!(atLogin && !smoke && window.startInTray())) { window.show(); if (atLogin) window.surface(); }
        if (!smoke) {
            window.beginAutoReplay(atLogin); window.armShortcuts();
            if (const auto report = clipsapp::unseenCrashReport(logDirectory); !report.isEmpty()) window.announceCrash(report);
            if (seeded) window.announceLabSettings();
        }
        QString updatedFrom=previous;
        if (managed && realProfile) {
            const auto prior=places->previousVersion();
            if (updatedFrom.isEmpty()) updatedFrom=prior;
            if (!prior.isEmpty()) {
                auto* job=new QFutureWatcher<bool>(&window);
                QObject::connect(job,&QFutureWatcher<bool>::finished,&window,[job] {
                    if (!job->result()) qWarning("Enregistrement Windows non actualisé.");
                    job->deleteLater();
                });
                job->setFuture(QtConcurrent::run([p=*places]{return clipsapp::install::refreshRegistration(p);}));
            }
            if (QFileInfo::exists(places->receipt())) {
                // Initializing QML successfully and returning to the event
                // loop is the final condition for retiring a portable copy.
                QTimer::singleShot(1800,&window,[&window,p=*places]{finishMigration(window,p);});
            }
        }
        if (!updatedFrom.isEmpty()) window.announceUpdated(updatedFrom);
        if (!smoke && parser.isSet("update-failed"))
            window.toast(clipsapp::trText("Mise à jour interrompue"),clipsapp::trText("La mise à jour n’a pas abouti. Consultez les réglages pour réessayer."),"warn");
        if (realProfile && published && !QStringLiteral(CLIPSAPP_UPDATE_REPOSITORY).isEmpty()) {
            window.followUpdates(QStringLiteral(CLIPSAPP_UPDATE_REPOSITORY));
        }
        if (realProfile && published && QFileInfo::exists(clipsapp::updateWorkDirectory(installDirectory)) &&
            !QFileInfo::exists(places->receipt())) {
            // What the previous version left behind when it was replaced, once it has closed for good.
            // Not while another update is being fetched into that same folder.
            QTimer::singleShot(5000, &window, [&window, installDirectory] {
                const auto* updates=window.updates();
                if (updates && updates->busy()) return;
                const auto library=QDir::fromNativeSeparators(window.library());
                auto* job=new QFutureWatcher<void>(&window);
                QObject::connect(job,&QFutureWatcher<void>::finished,job,&QObject::deleteLater);
                job->setFuture(QtConcurrent::run([installDirectory,library]{clipsapp::clearUpdateLeftovers(installDirectory,library);}));
            });
        }
        if (smoke) QTimer::singleShot(300, &window, [&application, &window, &parser, configDirectory] {
            QString error;
            bool passed = window.smokeCheck(error);
            if (passed && parser.isSet("previews-dir")) passed = window.writePreviews(parser.value("previews-dir"), error);
            auto report = window.smokeReport(); report.insert("passed", passed); report.insert("error", error);
            const auto bytes = QJsonDocument(report).toJson(QJsonDocument::Indented);
            QFile reportFile(QDir(configDirectory).filePath("smoke-report.json"));
            if (!reportFile.open(QIODevice::WriteOnly) || reportFile.write(bytes) != bytes.size()) { std::fprintf(stderr, "Unable to write smoke report.\n"); application.exit(1); return; }
            std::fwrite(bytes.constData(), 1, static_cast<size_t>(bytes.size()), stdout);
            application.exit(passed ? 0 : 1);
        });
        code=application.exec();
        relaunch=window.relaunchRequested();
        migrateOnExit=window.migrationRequested();
        updateFailed=window.installFailed();
    }
    if (!smoke) qInfo("Clipsapp se ferme%s.", relaunch ? " pour sa mise à jour" : "");
    // The window is gone, with its capture and its global shortcut: the new version can take over.
    running.close();
    if (relaunch || migrateOnExit) {
        QStringList arguments;
        if (migrateOnExit) arguments<<"--migrate-portable";
        else if (updateFailed) arguments<<"--update-failed";
        else arguments<<"--updated-from"<<QStringLiteral(CLIPSAPP_VERSION);
        if (parser.isSet("data-dir")) arguments << QStringLiteral("--data-dir") << configDirectory;
        QProcess::startDetached(QCoreApplication::applicationFilePath(), arguments, installDirectory);
    }
    return code;
}
