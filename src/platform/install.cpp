#include "core/i18n.h"
#include "install.h"
#include "core/config_store.h"
#include "core/update.h"
#include "core/variant.h"
#include "platform/game_detection.h"
#include "platform/login_start.h"
#include "platform/start_menu.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QThread>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLockFile>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QUuid>
#include <algorithm>

namespace clipsapp::install {
QString instanceName(const QString& config) {
    // Match the name already used by the legacy portable executable.
    return QStringLiteral("Clipsapp-")+QString::fromLatin1(
        QCryptographicHash::hash(config.toCaseFolded().toUtf8(),QCryptographicHash::Sha1).toHex().left(16));
}
namespace {
QString join(const QString& folder,const QString& relative) { return QDir(folder).filePath(relative); }
QString exe(const QString& folder) { return join(folder,appKey()+".exe"); }
bool same(const QString& a,const QString& b) { return containsPath(a,b) && containsPath(b,a); }
bool separate(const QString& a,const QString& b) { return !containsPath(a,b) && !containsPath(b,a); }
bool write(const QString& path,const QByteArray& data) {
    if (!plainPath(path) || !QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QSaveFile out(path);
    return out.open(QIODevice::WriteOnly) && out.write(data)==data.size() && out.commit();
}
QByteArray read(const QString& path) {
    QFile f(path);
    if (!plainPath(path) || !f.open(QIODevice::ReadOnly) || f.size()>4*1024*1024) return {};
    return f.readAll();
}
QSettings::Format format(const Locations& p) { return p.isTest()?QSettings::IniFormat:QSettings::NativeFormat; }
bool safeProfile(const Locations& p) {
    if (!plainPath(p.config) || !plainPath(p.programs) ||
        !plainPath(p.launcher()) || !plainPath(p.receipt()) || !plainPath(ConfigStore(p.config).filePath())) return false;
    if (p.isTest()) {
        for (const auto& member:{p.config,p.programs,p.login,p.registration})
            if (!plainPath(member) || !containsPath(p.testRoot,member)) return false;
    }
    return true;
}
bool localFolder(const Locations& p,const QString& folder) {
    if (p.isTest() && !containsPath(p.testRoot,folder)) return false;
#ifdef Q_OS_WIN
    // Reject shares (including mapped network drives) before walking parents.
    if (folder.size()<3 || folder[1]!=':' || folder[2]!='/' || !folder[0].isLetter()) return false;
    const auto kind=GetDriveTypeW(QDir::toNativeSeparators(folder.left(3)).toStdWString().c_str());
    if (kind!=DRIVE_FIXED && kind!=DRIVE_REMOVABLE && kind!=DRIVE_RAMDISK) return false;
#endif
    return plainPath(folder);
}
bool canWrite(const Locations& p) {
    return safeProfile(p) && localFolder(p,p.root) && !QDir(p.root).isRoot()
        && separate(p.config,p.root) && separate(p.programs,p.root);
}
bool emptyDirectory(const QString& path) {
    return QDir(path).isEmpty(QDir::AllEntries|QDir::NoDotAndDotDot|QDir::Hidden|QDir::System);
}
bool acceptsFiles(const QString& path,bool files) {
#ifdef Q_OS_WIN
    // Query access without creating a marker or requesting elevation.
    const auto native=QDir::toNativeSeparators(path).toStdWString();
    const auto dir=CreateFileW(native.c_str(),FILE_ADD_SUBDIRECTORY|(files?FILE_ADD_FILE:0),
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if (dir==INVALID_HANDLE_VALUE) return false;
    CloseHandle(dir);
    return true;
#else
    Q_UNUSED(files);
    return QFileInfo(path).isWritable();
#endif
}
bool openSession(const Locations& paths) {
#ifdef Q_OS_WIN
    // A copy in a completely different portable folder can still be capturing
    // with this profile. Checking for its local pipe does not send "show" or
    // "quit" to the application or consume a connection.
    const auto pipe=(QStringLiteral("\\\\.\\pipe\\")+instanceName(paths.config)).toStdWString();
    if (WaitNamedPipeW(pipe.c_str(),1)) return true;
    const auto error=GetLastError();
    return error!=ERROR_FILE_NOT_FOUND && error!=ERROR_PATH_NOT_FOUND;
#else
    Q_UNUSED(paths);
    return false;
#endif
}
bool registrationPresent(const Locations& paths) {
#ifdef Q_OS_WIN
    if (!paths.isTest()) {
        // QSettings on a missing native key can create it. Merely opening
        // or cancelling the wizard must not add an empty uninstall entry.
        const auto key=paths.registration.mid(QStringLiteral("HKEY_CURRENT_USER\\").size()).toStdWString();
        HKEY handle{};
        const auto result=RegOpenKeyExW(HKEY_CURRENT_USER,key.c_str(),0,KEY_READ|KEY_WOW64_64KEY,&handle);
        if (result==ERROR_SUCCESS) RegCloseKey(handle);
        return result!=ERROR_FILE_NOT_FOUND && result!=ERROR_PATH_NOT_FOUND;
    }
#endif
    return QFileInfo::exists(paths.registration);
}
// A file can be readable for verification while a player, indexer or
// backup tool still denies deletion. Check the entire list before changing
// any shortcut, registration or file. No delete-on-close flag is used.
bool removable(const InstallPackage& package) {
#ifdef Q_OS_WIN
    for (auto it=package.files.cbegin();it!=package.files.cend();++it) {
        const auto path=QDir::toNativeSeparators(join(package.root,it.key())).toStdWString();
        const auto attributes=GetFileAttributesW(path.c_str());
        if (attributes==INVALID_FILE_ATTRIBUTES ||
            (attributes&(FILE_ATTRIBUTE_READONLY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))) return false;
        const HANDLE test=CreateFileW(path.c_str(),DELETE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                                      nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if (test==INVALID_HANDLE_VALUE) return false;
        CloseHandle(test);
    }
#else
    Q_UNUSED(package);
#endif
    return true;
}
bool occupied(const QString& path) {
    auto list=programProcesses(path);
    list.removeAll(QCoreApplication::applicationPid());
    return !list.isEmpty();
}
QString commandTarget(const QString& command) {
    if (command.startsWith('"')) return command.section('"',1,1);
    return command.section(' ',0,0);
}
bool hooksOwned(const Locations& paths,const QString& former,QString& error) {
    const auto ours=[&](const QString& name){
        return same(name,paths.program()) || (!former.isEmpty() && same(name,exe(former)));
    };
    QSettings login(paths.login,format(paths));
    const auto value=login.value(appKey()).toString();
    if (!value.isEmpty() && !ours(commandTarget(value))) {
        error=trText("Le démarrage avec Windows pointe vers une autre copie. Désactivez-le depuis celle-ci avant de réessayer.");
        return false;
    }
    const QFileInfo link(paths.launcher());
    if ((link.exists() || link.isSymLink()) && !ours(link.symLinkTarget())) {
        error=trText("Un raccourci du même nom appartient déjà à une autre copie.");
        return false;
    }
    return login.status()==QSettings::NoError;
}
bool changeLogin(const Locations& paths,bool enabled) {
    QSettings run(paths.login,format(paths));
    if (enabled) run.setValue(appKey(),loginStartCommand(paths.program()));
    else run.remove(appKey());
    run.sync();
    return run.status()==QSettings::NoError && run.contains(appKey())==enabled;
}
QString receiptName() { return QStringLiteral("runtime/migration.json"); }
struct Transfer { QString source,marker; QJsonObject info; };
std::optional<Transfer> pendingTransfer(const Locations& paths) {
    const auto proof=read(paths.receipt());
    const auto info=QJsonDocument::fromJson(proof).object();
    const auto source=info.value("source").toString();
    const auto marker=join(source,receiptName());
    // Never use a caller-provided cleanup directory. Require the mutually
    // matching receipts written at commit time, the expected app identity,
    // and a disjoint tree. Retirement also checks both catalogues and all binaries.
    if (proof.isEmpty() || info.value("key").toString()!=appKey() ||
        QUuid(info.value("token").toString()).isNull() || !plainPath(source) || QDir(source).isRoot() ||
        !separate(source,paths.root) || !separate(source,paths.config) || !separate(source,paths.programs) ||
        (paths.isTest() && !containsPath(paths.testRoot,source)) || read(marker)!=proof) return {};
    return Transfer{source,marker,info};
}
Locations resolveLocation(Locations p) {
    p.root=p.defaultRoot();
    if (!registrationPresent(p)) return p;
    const QSettings key(p.registration,format(p));
    const auto stored=QDir::fromNativeSeparators(key.value("InstallLocation").toString());
    if (stored.isEmpty() || stored!=QDir::cleanPath(stored)) return p;
    auto candidate=p;
    candidate.root=stored;
    // Only the matching per-user record and removal command may override
    // the default. A conflicting record will stop prepare() below.
    return canWrite(candidate) && candidate.registered() ? candidate : p;
}
}
QString Locations::defaultRoot() const {
    const auto local=isTest()?testRoot:QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    return join(local,"Programs/"+appKey());
}
QString Locations::program() const { return exe(root); }
QString Locations::receipt() const { return join(config,"migration.json"); }
QString Locations::launcher() const { return startMenuShortcut(programs); }
bool Locations::sameRoot(const QString& path) const { return same(root,path); }
bool Locations::registered() const {
    if (!registrationPresent(*this)) return false;
    QSettings key(registration,format(*this));
    return sameRoot(key.value("InstallLocation").toString())
        && same(commandTarget(key.value("UninstallString").toString()),join(root,InstallPackage::remover()));
}
QString Locations::previousVersion() const {
    const auto current=QCoreApplication::applicationVersion();
    QSettings registeredApp(registration,format(*this));
    const auto version=registeredApp.value("DisplayVersion").toString();
    if (newerVersion(versionOfTag(current),versionOfTag(version)) && !versionOfTag(version).isNull()) return version;
    // A setup upgrade replaces DisplayVersion before the next start. Keep
    // the notice until that version has successfully initialized its UI.
    const auto upgradedFrom=registeredApp.value("ClipsappUpgradedFrom").toString();
    if (version==current && !versionOfTag(upgradedFrom).isNull() &&
        newerVersion(versionOfTag(current),versionOfTag(upgradedFrom))) return upgradedFrom;
    const auto proof=QJsonDocument::fromJson(read(receipt())).object();
    const auto previous=proof.value("from").toString();
    if (proof.value("key").toString()==appKey() && proof.value("version").toString()==current &&
        !versionOfTag(previous).isNull() && newerVersion(versionOfTag(current),versionOfTag(previous))) return previous;
    return {};
}
Locations currentUser() {
    return resolveLocation({{},defaultConfigDirectory(),
            QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation),loginStartLocation(),
            QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\")+appKey(),{}});
}
std::optional<Locations> testLocations(const QString& base) {
    const auto path=QDir(base).absolutePath();
    static const QRegularExpression tail("/build/qa-setup/test-[a-f0-9]{32}$");
    if (!tail.match(path).hasMatch() || !plainPath(path) ||
        read(join(path,"isolated.txt")).trimmed()!="Clipsapp installer integration test") return {};
    Locations p{{},join(path,"Profile"),join(path,"Menu"),
        join(path,"Login.ini"),join(path,"Uninstall.ini"),path};
    if (!safeProfile(p)) return {};
    return resolveLocation(p);
}
QString pickedRoot(const Locations& paths,const QString& folder) {
    const auto path=QDir::cleanPath(QDir::fromNativeSeparators(folder));
    if (!localFolder(paths,path)) return path;
    const QFileInfo dir(path);
    // Never mix the runtime with other files. A user-created empty folder
    // may have any name. Choosing a drive or a collection of applications
    // creates a dedicated child, without ever doubling the product name.
    if (dir.isRoot() || (dir.isDir() && !emptyDirectory(path) &&
        dir.fileName().compare(appKey(),Qt::CaseInsensitive)!=0 &&
        !QFileInfo::exists(exe(path)))) return join(path,appKey());
    return path;
}
QString destinationError(const Plan& plan) {
    const auto& p=plan.paths;
    if (!canWrite(p) || !separate(p.root,plan.source))
        return trText("Choisissez un dossier local distinct de la copie en cours et du profil.");
    if (plan.reinstall && !p.registered())
        return trText("L’emplacement enregistré a changé. Relancez l’assistant.");
    if (!plan.reinstall && !separate(p.root,plan.config.libraryPath))
        return trText("Choisissez un dossier en dehors de votre bibliothèque de clips.");
    const QFileInfo target(p.root);
    if (target.exists() && (!target.isDir() || (!plan.reinstall && !emptyDirectory(p.root))))
        return trText("Ce dossier est déjà utilisé. Choisissez un autre dossier ou créez-en un vide.");
    // The verified staging tree must be a sibling on the same volume.
    auto parent=target.absolutePath();
    while (!QFileInfo::exists(parent)) {
        const auto up=QFileInfo(parent).absolutePath();
        if (parent==up) return trText("Ce disque est indisponible. Choisissez un autre emplacement.");
        parent=up;
    }
    if (!acceptsFiles(parent,false) || (target.exists() && !acceptsFiles(p.root,true)))
        return trText("Accès en écriture refusé. Choisissez un dossier accessible à ce compte.");
    return {};
}
Plan prepare(Locations paths,const QString& source,bool migrate) {
    Plan p;
    p.paths=paths; p.source=QDir(source).absolutePath(); p.migration=migrate;
    const auto fail=[&](const QString& message){p.problem=message;return p;};
    if (!plainPath(p.source) || !safeProfile(paths) || !separate(p.source,paths.config) ||
        (migrate && paths.isTest() && !containsPath(paths.testRoot,p.source)))
        return fail(trText("Dossiers de départ et d’arrivée incompatibles."));
    if (!QFileInfo(join(p.source,InstallPackage::catalogue())).isFile())
        return fail(trText("Cette édition ne contient pas l’assistant d’installation."));
    if (openSession(paths)) return fail(trText("Quittez l’application depuis son icône près de l’horloge, puis réessayez."));
    p.reinstall=paths.registered();
    if (!p.reinstall && registrationPresent(paths)) {
        QSettings registration(paths.registration,format(paths));
        if (!registration.allKeys().isEmpty() || registration.status()!=QSettings::NoError)
            return fail(trText("Une autre installation occupe déjà cet emplacement."));
    }
    if (p.reinstall && migrate) return fail(trText("Cette édition est déjà installée. Ouvrez-la depuis le menu Démarrer."));
    if (p.reinstall) {
        p.previous=QSettings(paths.registration,format(paths)).value("DisplayVersion").toString();
        if (QFileInfo::exists(paths.receipt())) return fail(trText("Ouvrez d’abord l’application installée pour terminer la migration."));
    }
    // When the user chose migration in Settings, the previous copy has
    // closed its pipe, but Windows may still be unloading the executable.
    if (migrate && !paths.isTest()) {
        for (int i=0;i<12 && occupied(exe(p.source));++i) QThread::msleep(100);
    }
    if ((p.reinstall && occupied(paths.program())) || (migrate && occupied(exe(p.source))))
        return fail(trText("Quittez l’application depuis son icône près de l’horloge, puis réessayez."));
    // Older builds stored their profile one level deeper. Read it without
    // moving anything until the user actually chooses to install.
    const auto earlier=join(paths.config,appKey());
    const bool nested=!labBuild() && !QFileInfo::exists(ConfigStore(paths.config).filePath()) &&
        QFileInfo::exists(ConfigStore(earlier).filePath());
    ConfigStore settings(nested?earlier:paths.config);
    if (!plainPath(settings.filePath())) return fail(trText("Dossier de préférences incompatible."));
    p.existing=QFileInfo::exists(settings.filePath());
    p.original=read(settings.filePath());
    if (!settings.load(p.config,p.problem)) return fail(trText("Les préférences ne sont pas lisibles. Le fichier existant est conservé."));
    if (p.existing) {
        if (p.original.isEmpty()) return fail(trText("Le profil n’est pas accessible."));
        p.suggested={p.config.launchAtLogin,p.config.startMenuShortcut,p.config.autoReplay,p.config.updateMode(),p.config.language};
    }
    QString detail;
    if (!hooksOwned(paths,migrate?p.source:QString(),detail))
        return fail(detail.isEmpty()?trText("Le démarrage de Windows est inaccessible."):detail);
    return p;
}
static bool writeRegistration(const Locations& p,const InstallPackage& package,bool announced) {
    if (!p.sameRoot(package.root) || package.key!=appKey() || !canWrite(p)) return false;
    QSettings reg(p.registration,format(p));
    if (!reg.allKeys().isEmpty() && !p.registered()) return false;
    const auto old=reg.value("DisplayVersion").toString();
    if (announced) reg.remove("ClipsappUpgradedFrom");
    else if (!versionOfTag(old).isNull() && newerVersion(versionOfTag(package.version),versionOfTag(old)))
        reg.setValue("ClipsappUpgradedFrom",old);
    AppConfig profile;
    QString ignored;
    if (ConfigStore(p.config).load(profile,ignored)) reg.setValue("ClipsappLanguage",profile.language);
    reg.setValue("DisplayName",appName());
    reg.setValue("Publisher","Clipsapp");
    reg.setValue("DisplayVersion",package.version);
    reg.setValue("DisplayIcon",QDir::toNativeSeparators(p.program())+",0");
    reg.setValue("InstallLocation",QDir::toNativeSeparators(p.root));
    reg.setValue("UninstallString","\""+QDir::toNativeSeparators(join(p.root,package.remover()))+"\"");
    reg.setValue("NoModify",1);
    reg.setValue("NoRepair",1);
    reg.setValue("EstimatedSize",int((package.bytes+1023)/1024));
    reg.sync();
    return reg.status()==QSettings::NoError && p.registered();
}

bool recordVersion(const Locations& p,const InstallPackage& package) {
    return writeRegistration(p,package,false);
}

bool refreshRegistration(const Locations& p) {
    if (!p.registered()) return false;
    InstallPackage package;
    QString error;
    if (!inspectPackage(p.root,appKey(),package,error) || package.version!=QCoreApplication::applicationVersion()) return false;
    return writeRegistration(p,package,true);
}

bool probeStart(const QString& program,QString& error) {
    // Start the staged binary, with the staged DLLs and a throw-away local
    // profile. Do not start a capture, reserve shortcuts or touch the real library.
    // The test profile does not need to be on the program volume.
    // Avoid nesting its QML/cache paths under the unpacked release.
    QTemporaryDir probe(QDir::temp().filePath("clipsapp-check-XXXXXX"));
    if (!probe.isValid()) {error=trText("Impossible de préparer le contrôle de démarrage.");return false;}
    QProcess child;
    auto env=QProcessEnvironment::systemEnvironment();
    env.remove("QML_IMPORT_PATH"); env.remove("QML2_IMPORT_PATH"); env.remove("QT_PLUGIN_PATH");
#ifdef Q_OS_WIN
    const auto system=env.value("SystemRoot");
    env.insert("PATH",system+"/System32;"+system);
    env.insert("QT_QPA_PLATFORM","windows");
#endif
    child.setProcessEnvironment(env);
    child.setWorkingDirectory(QFileInfo(program).absolutePath());
    child.start(program,{"--data-dir",probe.path(),"--smoke-test"});
    if (!child.waitForStarted(8000) || !child.waitForFinished(45000) ||
        child.exitStatus()!=QProcess::NormalExit || child.exitCode()!=0) {
        if (qEnvironmentVariableIsSet("CLIPSAPP_QA_PACKAGE_FEED"))
            qWarning().noquote()<<trText("Contrôle de démarrage")<<program.size()<<child.errorString()<<child.exitCode()<<child.readAllStandardError().left(500);
        error=trText("L’exemplaire préparé ne démarre pas. La version en place est conservée.");
        return false;
    }
    const auto report=QJsonDocument::fromJson(read(probe.filePath("smoke-report.json"))).object();
    if (!report.value("passed").toBool() || !report.value("qmlWarnings").toVariant().toList().isEmpty()) {
        error=trText("L’interface n’a pas passé son contrôle de démarrage.");
        return false;
    }
    return true;
}
namespace {
struct Snapshot {
    QString path;
    bool existed;
    QByteArray bytes;
    explicit Snapshot(QString name):path(std::move(name)),existed(QFileInfo::exists(path)),bytes(read(path)) {}
    bool restore() const {
        return existed ? write(path,bytes) : (!QFileInfo::exists(path) || (plainPath(path) && QFile::remove(path)));
    }
};
bool applyPreferences(const Plan& plan,const Choices& c,QString& error) {
    // Keep unrecognized settings from other versions, including custom theme
    // slots. Only patch the onboarding fields and the one-time V1 cues.
    auto data=plan.existing ? QJsonDocument::fromJson(plan.original).object() : plan.config.toJson();
    if (data.value("soundDefaultsVersion").toInt()<1) {
        // prepare() has read and upgraded the typed config. Persist just
        // these IDs without changing disabled cues, gain or unknown keys.
        auto screenshots=data.value("screenshots").toObject();
        auto recording=data.value("recording").toObject();
        screenshots.insert("soundId",plan.config.screenshotSoundId);
        recording.insert("soundId",plan.config.recordSoundId);
        data.insert("screenshots",screenshots);
        data.insert("recording",recording);
        data.insert("clipSavedSoundId",plan.config.clipSavedSoundId);
        data.insert("stopSoundId",plan.config.stopSoundId);
        data.insert("soundDefaultsVersion",1);
    }
    auto startup=data.value("startup").toObject();
    startup.insert("atLogin",c.login);
    startup.insert("autoReplay",c.replay);
    data.insert("startup",startup);
    data.insert("language",c.language);
    data.insert("startMenuShortcut",c.shortcut);
    data.insert("checkUpdates",c.updates!="manual");
    if (c.updates=="auto") data.insert("installUpdatesOnExit",true);
    else data.remove("installUpdatesOnExit");
    AppConfig checked;
    if (!AppConfig::fromJson(data,checked,error)) return false;
    const auto path=ConfigStore(plan.paths.config).filePath();
    if (!write(path,QJsonDocument(data).toJson())) {
        error=trText("Impossible d’enregistrer vos choix dans le profil.");
        return false;
    }
    return true;
}
}
Result commit(const Plan& plan,const Choices& choices,const Probe& validate,const Progress& notify) {
    const auto fail=[](const QString& error){return Result{false,error};};
    const auto progress=[&](int value,const QString& message){if (notify) notify(value,message);};
    if (!plan.problem.isEmpty()) return fail(plan.problem);
    if ((choices.language!="en" && choices.language!="fr") ||
        !QStringList{"off","launch","games"}.contains(choices.replay) ||
        (choices.replay=="games" && plan.config.replayGames.isEmpty()) ||
        !QStringList{"auto","notify","manual"}.contains(choices.updates))
        return fail(trText("Choix de démarrage ou de mise à jour non pris en charge."));
    const auto& p=plan.paths;
    if (const auto why=destinationError(plan);!why.isEmpty()) return fail(why);
    if (!validate) return fail(trText("Destination inaccessible."));
    QString error;
    progress(0,trText("Vérification des fichiers"));
    InstallPackage incoming,previous;
    if (!inspectPackage(plan.source,appKey(),incoming,error,false,[&](int n){progress(n/5,trText("Vérification des fichiers"));}))
        return fail(error);
    if (incoming.version!=QCoreApplication::applicationVersion()) return fail(trText("Version du setup incohérente."));
    if (plan.reinstall) {
        if (!inspectPackage(p.root,appKey(),previous,error)) return fail(error);
        if (newerVersion(versionOfTag(previous.version),versionOfTag(incoming.version)))
            return fail(trText("Une version plus récente est déjà installée."));
    }
    const auto parent=QFileInfo(p.root).absolutePath();
    if (!plainPath(parent) || !QDir().mkpath(parent)) return fail(trText("Impossible de créer le dossier de l’application."));
    // Two wizards targeting different disks still share one registration
    // and one profile. Serialize them independently of the chosen volume.
    QLockFile lock(join(QFileInfo(p.config).absolutePath(),"."+appKey()+"-installation.lock"));
    if (!lock.tryLock(0)) return fail(trText("Une installation est déjà en cours."));
    const QStorageInfo volume(parent);
    if (volume.isValid() && volume.bytesAvailable()<incoming.bytes+16*1024*1024)
        return fail(trText("L’espace libre est insuffisant pour préparer les fichiers."));
    QTemporaryDir job(join(parent,"."+appKey()+"-XXXXXX"));
    if (!job.isValid() || !plainPath(job.path())) return fail(trText("Impossible de préparer l’installation."));
    const QDir staged(job.filePath("new")),backup(job.filePath("old")),live(p.root);
    int current=0;
    for (auto it=incoming.files.cbegin();it!=incoming.files.cend();++it) {
        const auto relative=it.key(),destination=staged.filePath(relative);
        if (!plainPath(live.filePath(relative)) || (!previous.files.contains(relative) && QFileInfo::exists(live.filePath(relative))))
            return fail(trText("Un fichier personnel occupe un emplacement réservé. ")+relative);
        if (!QDir().mkpath(QFileInfo(destination).absolutePath()) || !QFile::copy(join(incoming.root,relative),destination) ||
            fileDigest(destination)!=it.value())
            return fail(trText("Le fichier copié n’a pas pu être vérifié. ")+relative);
        progress(20+50*++current/int(incoming.files.size()),trText("Copie de l’application"));
    }
    progress(73,trText("Contrôle du démarrage"));
    if (!validate(staged.filePath(incoming.program()),error)) return fail(error);
    // Re-check the profile AFTER the slow steps. A user who changed a preference
    // during the wizard must never have it silently overwritten.
    const auto now=prepare(p,plan.source,plan.migration);
    if (!now.problem.isEmpty()) return fail(now.problem);
    if (const auto why=destinationError(now);!why.isEmpty()) return fail(why);
    if (now.original!=plan.original || now.reinstall!=plan.reinstall || now.existing!=plan.existing)
        return fail(trText("L’installation ou les réglages ont changé. Relancez l’assistant."));
    if (plan.migration && (QFileInfo::exists(p.receipt()) || QFileInfo::exists(join(plan.source,receiptName()))))
        return fail(trText("Une migration attend déjà sa validation."));
    progress(85,trText("Installation pour ce compte Windows"));
    const auto settings=ConfigStore(p.config).filePath();
    const Snapshot profile(settings),shortcut(p.launcher());
    if ((shortcut.existed && shortcut.bytes.isEmpty()) || (profile.existed && profile.bytes.isEmpty()))
        return fail(trText("Un fichier existant ne peut pas être lu."));
    QSettings login(p.login,format(p)),reg(p.registration,format(p));
    const auto oldLogin=login.value(appKey());
    QVariantMap saved;
    for (const auto& k:reg.allKeys()) saved[k]=reg.value(k);
    QList<QPair<QString,QString>> moved;
    bool hooks=false, receipt=false, profileChanged=false;
    const bool created=!QFileInfo::exists(p.root);
    const auto rollback=[&](const QString& why) {
        bool ok=true;
        if (receipt) {
            for (const auto& path:{p.receipt(),join(plan.source,receiptName())})
                if (QFileInfo::exists(path)) ok&=QFile::remove(path);
        }
        if (profileChanged) ok&=profile.restore();
        if (hooks) {
            if (oldLogin.isValid()) login.setValue(appKey(),oldLogin); else login.remove(appKey());
            login.sync();
            ok&=shortcut.restore();
            for (const auto& k:reg.allKeys()) if (!saved.contains(k)) reg.remove(k);
            for (auto it=saved.cbegin();it!=saved.cend();++it) reg.setValue(it.key(),it.value());
            reg.sync();
            ok&=login.status()==QSettings::NoError && reg.status()==QSettings::NoError;
        }
        for (auto it=moved.crbegin();it!=moved.crend();++it)
            ok&=QFile::rename(it->second,it->first);
        if (created) {
            auto folders=incoming.files.keys();
            for (const auto& relative:folders) {
                auto path=QFileInfo(live.filePath(relative)).absolutePath();
                while (containsPath(p.root,path) && !p.sameRoot(path) && QDir().rmdir(path))
                    path=QFileInfo(path).absolutePath();
            }
            QDir().rmdir(p.root);
        }
        if (!ok) {
            job.setAutoRemove(false);
            return fail(why+trText(" Restauration partielle. Fichiers conservés dans ")+QDir::toNativeSeparators(job.path()));
        }
        return fail(why);
    };
    const auto move=[&](const QString& from,const QString& to) {
        if (!plainPath(from) || !plainPath(to) || !QDir().mkpath(QFileInfo(to).absolutePath()) ||
            !QFile::rename(from,to)) return false;
        moved.append({from,to});
        return true;
    };
    for (auto it=previous.files.cbegin();it!=previous.files.cend();++it)
        if (fileDigest(live.filePath(it.key()))!=it.value() || !move(live.filePath(it.key()),backup.filePath(it.key())))
            return rollback(trText("La version précédente est en cours d’utilisation ou a été modifiée."));
    for (const auto& rel:incoming.files.keys())
        if (!move(staged.filePath(rel),live.filePath(rel))) return rollback(trText("Un fichier n’a pas pu être installé. ")+rel);
    progress(92,trText("Enregistrement des préférences"));
    if (!applyPreferences(plan,choices,error)) return rollback(error);
    profileChanged=true;
    hooks=true;
    incoming.root=p.root;
    if (!setStartMenuShortcut(p.programs,p.program(),choices.shortcut,error) ||
        !changeLogin(p,choices.login) || !recordVersion(p,incoming))
        return rollback(error.isEmpty()?trText("Windows n’a pas pu enregistrer l’application."):error);
    if (plan.migration) {
        const auto token=QUuid::createUuid().toString(QUuid::WithoutBraces);
        const QByteArray proof=QJsonDocument(QJsonObject{{"key",appKey()},{"source",plan.source},{"token",token},
            {"version",incoming.version},{"from",plan.previous},{"hash",QString::fromLatin1(incoming.files.value(incoming.catalogue()))}}).toJson();
        receipt=true;
        if (!write(join(plan.source,receiptName()),proof) || !write(p.receipt(),proof))
            return rollback(trText("Impossible de confirmer la migration. La version portable est conservée."));
    }
    progress(100,trText("Installation terminée"));
    return {true,{}};
}

bool prepareRemoval(const Locations& paths,QString& error) {
    // The uninstaller runs unelevated and waits for this process to exit before
    // removing its compiled file list. Never stop an active capture to uninstall.
    if (!paths.registered() || !canWrite(paths) || openSession(paths) || occupied(paths.program())) {
        error=trText("Quittez l’application avant de la désinstaller.");
        return false;
    }
    InstallPackage package;
    if (!inspectPackage(paths.root,appKey(),package,error)) return false;
    if (!removable(package)) {
        error=trText("Un fichier est encore utilisé ou protégé en écriture. Réessayez après sa libération.");
        return false;
    }
    const auto link=QFileInfo(paths.launcher()).symLinkTarget();
    if (same(link,paths.program()) && !setStartMenuShortcut(paths.programs,paths.program(),false,error))
        return false;
    QSettings login(paths.login,format(paths));
    if (same(commandTarget(login.value(appKey()).toString()),paths.program()) && !changeLogin(paths,false)) {
        error=trText("Windows n’a pas pu retirer le démarrage automatique.");
        return false;
    }
    // If the user uninstalls before the first successful launch, revoke
    // the pending transfer, leaving the portable program fully usable.
    // Unknown or mismatched markers are never interpreted as permission.
    if (const auto link=pendingTransfer(paths);
        link && link->info.value("version").toString()==package.version &&
        link->info.value("hash").toString().toLatin1()==package.files.value(package.catalogue())) {
        const auto evidence=read(paths.receipt());
        if (!QFile::remove(link->marker) || !QFile::remove(paths.receipt())) {
            if (!QFileInfo::exists(link->marker)) write(link->marker,evidence);
            error=trText("La migration en attente ne peut pas être annulée.");
            return false;
        }
    }
    // An automatic update closes the application without a restart. Someone
    // uninstalling immediately may still have the previous version under
    // .update/old-*. Use the same manifest-only cleanup as a normal restart.
    if (QFileInfo::exists(updateWorkDirectory(paths.root))) {
        AppConfig settings;
        QString ignored;
        if (ConfigStore(paths.config).load(settings,ignored))
            clearUpdateLeftovers(paths.root,settings.libraryPath);
    }
    // Production: NSIS removes the application entry after file deletion.
    if (paths.isTest()) {
        QSettings record(paths.registration,format(paths));
        record.clear(); record.sync();
        if (record.status()!=QSettings::NoError) return false;
    }
    error.clear();
    return true;
}
namespace {
void removeEmpty(const QString& path,const QString& root) {
    auto parent=QFileInfo(path).absolutePath();
    while (!same(parent,root) && containsPath(root,parent) && plainPath(parent) && QDir().rmdir(parent))
        parent=QFileInfo(parent).absolutePath();
}
// Older ZIPs from windeployqt sometimes contain empty, unlisted QML
// module directories. Remove empty directories only, never walk links.
void pruneModules(const QString& path,const QString& library,int depth=0) {
    if (depth>12 || !plainPath(path) || containsPath(library,path)) return;
    const QDir folder(path);
    for (const auto& entry:folder.entryList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks))
        pruneModules(folder.filePath(entry),library,depth+1);
    QDir().rmdir(path);
}
}
Retirement retirePortable(const Locations& paths) {
    if (!QFileInfo::exists(paths.receipt())) return Retirement::None;
    if (!canWrite(paths) || !paths.registered()) return Retirement::Unsafe;
    const auto link=pendingTransfer(paths);
    if (!link) return Retirement::Unsafe;
    const auto& [source,marker,info]=*link;
    if (occupied(exe(source))) return Retirement::Busy;
    InstallPackage old,live;
    QString error;
    if (!inspectPackage(source,appKey(),old,error) || !inspectPackage(paths.root,appKey(),live,error)
        || old.files!=live.files || old.files.value(old.catalogue())!=info.value("hash").toString().toLatin1()
        || live.version!=info.value("version").toString()) return Retirement::Unsafe;
    AppConfig config;
    if (!ConfigStore(paths.config).load(config,error)) return Retirement::Unsafe;
    // The library may legitimately live under the portable program. Protect
    // that entire subtree, even names that resemble a program dependency.
    const auto library=config.libraryPath;
    // The full verification can take a moment. Recheck that the old copy is
    // still closed. A retry should find all its files and both receipts.
    if (occupied(exe(source)) || !removable(old)) return Retirement::Busy;
    clearUpdateLeftovers(source,library);
    bool complete=true;
    for (auto it=old.files.cbegin();it!=old.files.cend();++it) {
        const auto path=join(source,it.key());
        if (!same(library,source) && containsPath(library,path)) {complete=false;continue;}
        if (!plainPath(path) || fileDigest(path)!=it.value() || !QFile::remove(path)) {complete=false;continue;}
        removeEmpty(path,source);
    }
    for (const auto* module:{"QtQuick","QtQml","QML"})
        pruneModules(join(source,"runtime/qml/"+QString::fromLatin1(module)),library);
    removeEmpty(join(source,"runtime/qml/qmldir"),source);
    if (QFile::remove(marker)) removeEmpty(marker,source);
    QFile::remove(paths.receipt());
    const bool removed=QDir().rmdir(source);
    return complete && removed ? Retirement::Complete : Retirement::Kept;
}
}
