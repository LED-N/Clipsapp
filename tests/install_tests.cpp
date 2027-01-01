#include <QTest>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
#include <QProcess>
#include <QLocalServer>
#include "ui/update_service.h"
#include <QFile>
#include <QDir>
#include <QJsonDocument>
#include <QJsonArray>
#include <QSettings>
#include <QTemporaryDir>
#include <QUuid>
#include "core/config_store.h"
#include "core/update.h"
#include "core/variant.h"
#include "platform/install.h"
#include "platform/login_start.h"
#include "platform/start_menu.h"
using namespace clipsapp;
using namespace clipsapp::install;

namespace {
bool put(const QString& path,const QByteArray& data) {
    QFile f(path);
    return QDir().mkpath(QFileInfo(path).absolutePath()) && f.open(QIODevice::WriteOnly) && f.write(data)==data.size();
}
QByteArray contents(const QString& name) {
    QFile f(name);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return f.readAll();
}
QJsonObject localAsset(const QString& path) {
    const QFileInfo file(path);
    return {{"name",file.fileName()},{"size",file.size()},{"state","uploaded"},
            {"digest","sha256:"+QString::fromLatin1(fileDigest(path))},
            {"browser_download_url",QUrl::fromLocalFile(path).toString()}};
}
bool bundle(const QString& root,const QByteArray& release="1.0.0") {
    QDir stage(root);
    QStringList names{appKey()+".exe","runtime/Qt6Core.dll","runtime/Qt6Quick.dll",
        "runtime/platforms/qwindows.dll","runtime/ffmpeg.exe","runtime/qml/QtQuick/qmldir",
        "runtime/licenses/NSIS.txt",InstallPackage::remover()};
    for (const auto& file:names)
        if (!put(stage.filePath(file),release+":"+file.toUtf8())) return false;
    names.append(InstallPackage::manifest());
    if (!put(stage.filePath(InstallPackage::manifest()),(names.join('\n')+"\n"+InstallPackage::catalogue()+"\n").toUtf8())) return false;
    QJsonObject hashes;
    for (const auto& name:names) hashes.insert(name,QString::fromLatin1(fileDigest(stage.filePath(name))));
    return put(stage.filePath(InstallPackage::catalogue()),QJsonDocument(QJsonObject{
        {"schema",1},{"key",appKey()},{"version",QString::fromLatin1(release)},{"files",hashes}}).toJson());
}
struct User {
    explicit User(const QString& parent=QDir::tempPath()) : tmp(QDir(parent).filePath("s-XXXXXX")) {}
    QTemporaryDir tmp;
    QString base,media,source,settings;
    Locations paths;
    bool make() {
        if (!tmp.isValid()) return false;
        base=tmp.filePath("build/qa-setup/test-"+QUuid::createUuid().toString(QUuid::Id128));
        if (!put(base+"/isolated.txt","Clipsapp installer integration test\n")) return false;
        const auto p=testLocations(base);
        if (!p) return false;
        paths=*p;
        media=base+"/Médias avec espaces";
        source=base+"/Portable é";
        settings=ConfigStore(paths.config).filePath();
        return bundle(source) && QDir().mkpath(media);
    }
    bool save(bool login=true) {
        auto cfg=AppConfig::defaults();
        cfg.libraryPath=media;
        cfg.startMenuShortcut=true;
        cfg.launchAtLogin=login;
        cfg.replayGames={"MonJeu.exe"};
        cfg.autoReplay="games";
        cfg.theme.accent="#72c1ac";
        cfg.screenshotButtons=0x1000;
        cfg.replayButtons=0x300;
        cfg.activeProfile()->replay.hotkey="Alt+F9";
        cfg.activeProfile()->replay.durationSeconds=75;
        cfg.recordSoundVolume=62;
        cfg.setUpdateMode("notify");
        auto data=cfg.toJson();
        data.insert("featureFromAnotherVersion",QJsonObject{{"key",412}});
        return put(settings,QJsonDocument(data).toJson());
    }
};
const auto ok=[](const QString& file,QString&){return QFileInfo::exists(file);};
}

class InstallTests : public QObject {
    Q_OBJECT
private slots:
    void init() {
        // The small synthetic bundles have a fixed version. Real package
        // tests below use the version of the current production build.
        QCoreApplication::setApplicationVersion("1.0.0");
    }
    void safety() {
        User u; QVERIFY(u.make());
        QVERIFY(!testLocations(u.tmp.path()));
        QVERIFY(!testLocations(u.source));
        QVERIFY(!plainPath("relative"));
        QVERIFY(!containsPath(u.base,u.base+"-other"));
        for (const auto& path:{"../my-file","runtime//danger.dll","runtime/../clip.dll",
            "C:/user/Video.mp4","runtime/clips.mp4","runtime/secrets.json","runtime/../bad","runtime/a.dll:stream","runtime/a.dll\n"})
            QVERIFY2(!installFileName(path,appKey()),path);
        QVERIFY(installFileName("runtime/libstdc++-6.dll",appKey()));
        InstallPackage pack;
        QString error;
        QVERIFY2(inspectPackage(u.source,appKey(),pack,error,true),qPrintable(error));
        QVERIFY(!inspectPackage(u.source,labBuild()?"Clipsapp":"ClipsappLab",pack,error));
        QVERIFY(put(u.source+"/notes.txt","do not remove"));
        QVERIFY(!inspectPackage(u.source,appKey(),pack,error,true));
        QVERIFY(inspectPackage(u.source,appKey(),pack,error));
        QVERIFY(!prepareRemoval(u.paths,error));
        QCOMPARE(retirePortable(u.paths),Retirement::None);
    }
    void defaultsAndUpdates() {
        auto cfg=AppConfig::defaults();
        QString error;
        cfg.checkUpdates=true;
        const auto old=cfg.toJson();
        QVERIFY(!old.contains("installUpdatesOnExit"));
        QVERIFY(AppConfig::fromJson(old,cfg,error));
        QCOMPARE(cfg.updateMode(),"notify");
        for (const auto mode:{"auto","notify","manual"}) {
            cfg.setUpdateMode(mode);
            AppConfig read;
            QVERIFY(AppConfig::fromJson(cfg.toJson(),read,error));
            QCOMPARE(read.updateMode(),mode);
            read.setUpdateMode("unsupported");
            QCOMPARE(read.updateMode(),mode);
        }
        auto disabled=old; disabled.insert("checkUpdates",false); disabled.insert("installUpdatesOnExit",true);
        QVERIFY(AppConfig::fromJson(disabled,cfg,error));
        QCOMPARE(cfg.updateMode(),"manual");
        QVERIFY(!cfg.installUpdatesOnExit);
    }
    void upgradeSoundsOnce() {
        User u; QVERIFY(u.make()); QVERIFY(u.save(false));
        auto old=QJsonDocument::fromJson(contents(u.settings)).object();
        old.remove("soundDefaultsVersion");
        old.insert("clipSavedSoundId","bell"); old.insert("stopSoundId","drop");
        auto rec=old.value("recording").toObject();
        rec.insert("soundId","beep"); rec.insert("sound",false); rec.insert("futureKey",69);
        old.insert("recording",rec);
        auto shots=old.value("screenshots").toObject(); shots.insert("soundId","shutter");
        old.insert("screenshots",shots);
        QVERIFY(put(u.settings,QJsonDocument(old).toJson()));
        auto plan=prepare(u.paths,u.source,false);
        QVERIFY2(plan.problem.isEmpty(),qPrintable(plan.problem));
        QVERIFY(commit(plan,plan.suggested,ok).ok);
        auto changed=QJsonDocument::fromJson(contents(u.settings)).object();
        QCOMPARE(changed["soundDefaultsVersion"].toInt(),1);
        QCOMPARE(changed["clipSavedSoundId"].toString(),QString("Clip"));
        QCOMPARE(changed["stopSoundId"].toString(),QString("Fin"));
        QCOMPARE(changed["screenshots"].toObject()["soundId"].toString(),QString("Capture"));
        rec=changed["recording"].toObject();
        QCOMPARE(rec["soundId"].toString(),QString("Nacre"));
        QCOMPARE(rec["futureKey"].toInt(),69); QCOMPARE(rec["soundVolume"].toInt(),62);
        QCOMPARE(rec["sound"].toBool(true),false);
        rec.insert("soundId","beep"); changed.insert("recording",rec);
        QVERIFY(put(u.settings,QJsonDocument(changed).toJson()));
        plan=prepare(u.paths,u.source,false);
        QVERIFY(commit(plan,plan.suggested,ok).ok);
        QCOMPARE(QJsonDocument::fromJson(contents(u.settings)).object(),changed);
        QVERIFY(u.paths.previousVersion().isEmpty());
    }
    void freshInstallAndUninstall() {
        User u; QVERIFY(u.make());
        const auto initial=prepare(u.paths,u.source,false);
        QVERIFY2(initial.problem.isEmpty(),qPrintable(initial.problem));
        QVERIFY(!initial.existing); QVERIFY(!initial.suggested.login);
        QCOMPARE(initial.suggested.replay,"off");
        QCOMPARE(initial.suggested.updates,"notify");
        QVERIFY(!QFileInfo::exists(u.settings));
        QVERIFY(!u.paths.registered());
        auto r=commit(initial,{true,true,"launch","auto"},ok);
        QVERIFY2(r.ok,qPrintable(r.error));
        QVERIFY(u.paths.registered());
        QVERIFY(QFileInfo(u.paths.launcher()).isSymLink());
        QCOMPARE(QFileInfo(u.paths.launcher()).symLinkTarget().toCaseFolded(),u.paths.program().toCaseFolded());
        QCOMPARE(QSettings(u.paths.login,QSettings::IniFormat).value(appKey()).toString(),loginStartCommand(u.paths.program()));
        AppConfig config; QString error;
        QVERIFY(ConfigStore(u.paths.config).load(config,error));
        QVERIFY(config.launchAtLogin);
        QCOMPARE(config.autoReplay,"launch"); QCOMPARE(config.updateMode(),"auto");
        const auto before=contents(u.settings);
        QVERIFY(put(u.paths.root+"/my-clip.mp4","unique"));
        QVERIFY2(prepareRemoval(u.paths,error),qPrintable(error));
        QVERIFY(!u.paths.registered());
        QVERIFY(!QFileInfo(u.paths.launcher()).exists());
        QVERIFY(!QSettings(u.paths.login,QSettings::IniFormat).contains(appKey()));
        QCOMPARE(contents(u.settings),before);
        QCOMPARE(contents(u.paths.root+"/my-clip.mp4"),"unique");
        QCOMPARE(retirePortable(u.paths),Retirement::None);
    }
    void chooseDirectory() {
        User u; QVERIFY(u.make()); QVERIFY(u.save());
        auto p=prepare(u.paths,u.source,true);
        QVERIFY(p.problem.isEmpty());
        QCOMPARE(u.paths.root,u.paths.defaultRoot());
        const auto chosen=u.base+"/Mes applis/Clipsapp été";
        QVERIFY(QDir().mkpath(chosen));
        QCOMPARE(pickedRoot(p.paths,QDir::toNativeSeparators(chosen)),chosen);
        const auto parent=QFileInfo(chosen).absolutePath();
        QCOMPARE(pickedRoot(p.paths,parent),parent+"/"+appKey());
        const auto reserved=parent+"/"+appKey();
        QVERIFY(put(reserved+"/mes notes.txt","keep"));
        QCOMPARE(pickedRoot(p.paths,reserved),reserved);
        for (const auto& invalid:QStringList{reserved,u.tmp.path(),u.base,u.media,u.media+"/App",
                  u.paths.config+"/Autre",u.paths.programs+"/Autre",u.source,u.source+"/Autre",
                  u.settings,QString("relative"),u.base+"/../outside"}) {
            p.paths.root=invalid;
            QVERIFY2(!destinationError(p).isEmpty(),qPrintable(invalid));
            QVERIFY(!commit(p,p.suggested,ok).ok);
        }
        QCOMPARE(contents(reserved+"/mes notes.txt"),"keep");
        QVERIFY(!QFileInfo::exists(u.paths.registration));
        // The default location can already contain an unrelated file. The
        // wizard must still let the user pick another directory.
        QVERIFY(put(u.paths.root+"/notes.txt","safe"));
        p=prepare(u.paths,u.source,true);
        QVERIFY(p.problem.isEmpty()); QVERIFY(!destinationError(p).isEmpty());
        p.paths.root=chosen;
        QVERIFY2(destinationError(p).isEmpty(),qPrintable(destinationError(p)));
        const auto r=commit(p,p.suggested,ok);
        QVERIFY2(r.ok,qPrintable(r.error));
        const auto reopened=testLocations(u.base);
        QVERIFY(reopened && reopened->registered());
        QCOMPARE(reopened->root,chosen);
        QCOMPARE(reopened->defaultRoot(),u.paths.root);
        QCOMPARE(contents(u.paths.root+"/notes.txt"),"safe");
        QCOMPARE(QFileInfo(reopened->launcher()).symLinkTarget().toCaseFolded(),reopened->program().toCaseFolded());
        QCOMPARE(QSettings(reopened->login,QSettings::IniFormat).value(appKey()).toString(),loginStartCommand(reopened->program()));
        QCOMPARE(retirePortable(*reopened),Retirement::Complete);
        const auto update=u.base+"/Update";
        QVERIFY(bundle(update));
        p=prepare(*reopened,update,false);
        QVERIFY(p.problem.isEmpty()); QVERIFY(p.reinstall);
        QVERIFY(commit(p,p.suggested,ok).ok);
        p.paths.root=u.base+"/Elsewhere";
        QVERIFY(!commit(p,p.suggested,ok).ok);
        QVERIFY(!QFileInfo::exists(p.paths.root));
        QString error;
        QVERIFY2(prepareRemoval(*reopened,error),qPrintable(error));
        const auto reset=testLocations(u.base);
        QVERIFY(reset && !reset->registered());
        QCOMPARE(reset->root,u.paths.root);
        QCOMPARE(contents(u.paths.root+"/notes.txt"),"safe");
    }
    void directoryChangedDuringInstall() {
        User u; QVERIFY(u.make()); QVERIFY(u.save());
        auto plan=prepare(u.paths,u.source,false);
        plan.paths.root=u.base+"/Partagé";
        const auto path=plan.paths.root+"/nouveau.txt";
        const auto profile=contents(u.settings);
        QVERIFY(!commit(plan,plan.suggested,[&](const QString&,QString&){return put(path,"perso");}).ok);
        QCOMPARE(contents(path),"perso");
        QCOMPARE(contents(u.settings),profile);
        QVERIFY(!QFileInfo::exists(plan.paths.program())); QVERIFY(!plan.paths.registered());
        // A stale or inconsistent registration must neither authorize a
        // different target nor be overwritten as a fresh setup.
        QSettings record(u.paths.registration,QSettings::IniFormat);
        record.setValue("InstallLocation",plan.paths.root);
        record.setValue("UninstallString",u.paths.root+"/Uninstall.exe");
        record.sync();
        const auto read=testLocations(u.base);
        QVERIFY(read && !read->registered()); QCOMPARE(read->root,u.paths.root);
        QVERIFY(!prepare(*read,u.source,false).problem.isEmpty());
    }
    void incompatibleProfile() {
        User u; QVERIFY(u.make());
        QVERIFY(put(u.settings,"{bad data}"));
        auto p=prepare(u.paths,u.source,false);
        QVERIFY(!p.problem.isEmpty()); QVERIFY(!commit(p,p.suggested,ok).ok);
        QCOMPARE(contents(u.settings),"{bad data}");
        QVERIFY(!u.paths.registered());
        QVERIFY(!QFileInfo::exists(u.paths.program()));
    }
    void unchangedOnFailure() {
        User u; QVERIFY(u.make()); QVERIFY(u.save());
        const auto before=contents(u.settings);
        auto plan=prepare(u.paths,u.source,true);
        QVERIFY(plan.problem.isEmpty());
        QVERIFY(!commit(plan,plan.suggested,[](const QString&,QString& msg){msg="Démarrage refusé";return false;}).ok);
        QCOMPARE(contents(u.settings),before);
        QVERIFY(!u.paths.registered()); QVERIFY(!QFileInfo::exists(u.paths.program()));
        QVERIFY(!QFileInfo::exists(u.paths.receipt()));
        QVERIFY(QFileInfo::exists(u.source+"/"+appKey()+".exe"));
        QVERIFY(u.save(false));
        QVERIFY(!commit(plan,plan.suggested,ok).ok);
        QVERIFY(!u.paths.registered());
        QVERIFY(put(u.source+"/runtime/Qt6Core.dll","corrupt"));
        plan=prepare(u.paths,u.source,true);
        QVERIFY(!commit(plan,plan.suggested,ok).ok);
        QVERIFY(!QFileInfo::exists(u.paths.program()));
    }
    void interruptedRegistrationRollsBack() {
        User u; QVERIFY(u.make()); QVERIFY(u.save());
        const auto profile=contents(u.settings);
        const auto p=prepare(u.paths,u.source,true);
        QVERIFY(p.problem.isEmpty());
        // A file where Windows should be able to create a shortcut folder.
        QVERIFY(put(u.paths.programs,"collision"));
        const auto result=commit(p,{false,true,"launch","auto"},ok);
        QVERIFY(!result.ok); QCOMPARE(contents(u.settings),profile);
        QVERIFY(!QFileInfo::exists(u.paths.program()));
        QVERIFY(!u.paths.registered());
        QCOMPARE(contents(u.paths.programs),"collision");
        QVERIFY(QFileInfo::exists(u.source+"/"+appKey()+".exe"));
    }
    void upgradeAndKeepUnknownFiles() {
        User u; QVERIFY(u.make()); QVERIFY(u.save());
        auto p=prepare(u.paths,u.source,false);
        QVERIFY(commit(p,p.suggested,ok).ok);
        QVERIFY(put(u.paths.root+"/unknown.txt","safe"));
        const auto original=contents(u.paths.program());
        const auto prior=contents(u.settings);
        auto nextRoot=u.base+"/Next";
        QVERIFY(bundle(nextRoot,"1.0.1"));
        p=prepare(u.paths,nextRoot,false);
        QVERIFY(p.reinstall && p.existing); QCOMPARE(p.previous,"1.0.0");
        QVERIFY(!commit(p,p.suggested,ok).ok); // wizard version doesn't match
        QCoreApplication::setApplicationVersion("1.0.1");
        const auto r=commit(p,p.suggested,ok);
        QCOMPARE(u.paths.previousVersion(),QString("1.0.0"));
        QVERIFY(refreshRegistration(u.paths));
        QVERIFY(u.paths.previousVersion().isEmpty());
        QCoreApplication::setApplicationVersion("1.0.0");
        QVERIFY2(r.ok,qPrintable(r.error));
        QVERIFY(original!=contents(u.paths.program()));
        QCOMPARE(contents(u.paths.root+"/unknown.txt"),"safe");
        QCOMPARE(contents(u.settings),prior);
        const auto previous=prepare(u.paths,u.source,false);
        QVERIFY(!commit(previous,previous.suggested,ok).ok); // no downgrade
    }
    void portableRestart_data() {
        QTest::addColumn<bool>("keepPersonal");
        QTest::newRow("clean folder")<<false;
        QTest::newRow("mixed library")<<true;
    }
    void portableRestart() {
        QFETCH(bool,keepPersonal);
        User u; QVERIFY(u.make());
        const auto portable=u.base+"/Avant";
        if (keepPersonal) u.media=portable+"/Clips";
        QVERIFY(u.save());
        QVERIFY(put(u.media+"/important.mp4","my media"));
        QVERIFY(put(u.paths.config+"/drafts.json","drafts"));
        const auto name=appKey()+".exe";
        QVERIFY(bundle(portable,"0.8.5"));
        if (keepPersonal) QVERIFY(put(portable+"/documents.txt","unknown"));
        QString error;
        QVERIFY(setStartMenuShortcut(u.paths.programs,portable+"/"+name,true,error));
        QSettings(u.paths.login,QSettings::IniFormat).setValue(appKey(),loginStartCommand(portable+"/"+name));
        // Emulate the updater already shipped on PCs before this wizard existed.
        QVERIFY(applyUpdate(u.source,portable,name,error));
        QVERIFY(QFileInfo::exists(portable+"/"+name));
        const auto configBefore=QJsonDocument::fromJson(contents(u.settings));
        const auto plan=prepare(u.paths,portable,true);
        QVERIFY2(plan.problem.isEmpty(),qPrintable(plan.problem));
        QCOMPARE(plan.suggested.replay,"games");
        QCOMPARE(plan.suggested.updates,"notify");
        QVERIFY(plan.suggested.login);
        auto r=commit(plan,plan.suggested,ok);
        QVERIFY2(r.ok,qPrintable(r.error));
        // Portable is still complete until the installed UI actually opens.
        QVERIFY(QFileInfo::exists(portable+"/"+name));
        QVERIFY(QFileInfo::exists(u.paths.receipt()));
        QVERIFY(u.paths.registered());
        // Accepting the defaults must keep all audio routing, custom controls,
        // themes and future fields, not just the current library path.
        QCOMPARE(QJsonDocument::fromJson(contents(u.settings)),configBefore);
        QCOMPARE(configBefore.object()["featureFromAnotherVersion"].toObject()["key"].toInt(),412);
        const auto status=retirePortable(u.paths);
        QCOMPARE(status,keepPersonal?Retirement::Kept:Retirement::Complete);
        QVERIFY(!QFileInfo::exists(portable+"/"+name));
        QCOMPARE(QFileInfo::exists(portable),keepPersonal);
        QCOMPARE(contents(u.paths.config+"/drafts.json"),"drafts");
        QCOMPARE(contents(u.media+"/important.mp4"),"my media");
        if (keepPersonal) QCOMPARE(contents(portable+"/documents.txt"),"unknown");
        QCOMPARE(retirePortable(u.paths),Retirement::None);
    }
    void portableWithoutCatalogue_data() {
        QTest::addColumn<bool>("flat");
        QTest::newRow("0.8.2")<<true;
        QTest::newRow("0.8.5")<<false;
    }
    void portableWithoutCatalogue() {
        QFETCH(bool,flat);
        User u; QVERIFY(u.make()); QVERIFY(u.save());
        const auto old=u.base+"/Old";
        const auto filename=appKey()+".exe";
        const auto listing=flat?QString("manifest.txt"):InstallPackage::manifest();
        const auto prefix=flat?QString():QString("runtime/");
        QStringList files{filename,"Desinstaller "+appName()+".bat",prefix+"Qt6Core.dll",
                          prefix+"platforms/qwindows.dll",prefix+"ffmpeg.exe"};
        if (flat) files<<"third_party/licenses/Qt-LGPL-3.0.txt"<<"README.md"<<"CHANGELOG.md";
        for (const auto& file:files) QVERIFY(put(old+"/"+file,"old application"));
        files<<listing;
        QVERIFY(put(old+"/"+listing,(files.join("\r\n")+"\r\n").toUtf8()));
        QVERIFY(put(old+"/.update/personal.mp4","private"));
        QVERIFY(put(old+"/.update/old-unknown/clip.png","private"));
        if (!labBuild() && flat) {
            const auto older=ConfigStore(u.paths.config+"/"+appKey()).filePath();
            QVERIFY(put(older,contents(u.settings))); QVERIFY(QFile::remove(u.settings));
        }
        QString error;
        QVERIFY2(applyUpdate(u.source,old,filename,error),qPrintable(error));
        auto plan=prepare(u.paths,old,true);
        QVERIFY(plan.existing); QCOMPARE(plan.config.libraryPath,u.media);
        plan.previous=flat?"0.8.2":"0.8.5";
        const auto res=commit(plan,plan.suggested,ok);
        QVERIFY2(res.ok,qPrintable(res.error)); QCOMPARE(u.paths.previousVersion(),plan.previous);
        QCOMPARE(retirePortable(u.paths),Retirement::Kept);
        QCOMPARE(u.paths.previousVersion(),QString());
        QCOMPARE(contents(old+"/.update/personal.mp4"),"private");
        QCOMPARE(contents(old+"/.update/old-unknown/clip.png"),"private");
        auto rest=QDir(old+"/.update").entryList(QDir::AllEntries|QDir::NoDotAndDotDot);
        rest.sort(); QCOMPARE(rest,QStringList({"old-unknown","personal.mp4"}));
        QVERIFY(!QFileInfo::exists(old+"/"+filename));
        QVERIFY(!QFileInfo::exists(old+"/runtime"));
        QVERIFY(!QFileInfo::exists(old+"/platforms"));
        AppConfig config; QVERIFY(ConfigStore(u.paths.config).load(config,error));
        QCOMPARE(config.libraryPath,u.media); QCOMPARE(config.autoReplay,"games");
    }
    void userCollisionAndEditedProfile() {
        User u; QVERIFY(u.make()); QVERIFY(u.save());
        const auto plan=prepare(u.paths,u.source,true);
        const auto result=commit(plan,plan.suggested,[&](const QString&,QString&) {
            return u.save(false);
        });
        QVERIFY(!result.ok); QVERIFY(!QFileInfo::exists(u.paths.program()));
        QVERIFY(!u.paths.registered());
        const auto personal=u.paths.root+"/runtime/report.dll";
        QVERIFY(bundle(u.paths.root,"0.8.5")); QVERIFY(put(personal,"mine"));
        QVERIFY(put(u.source+"/runtime/report.dll","incoming"));
        QString error;
        QVERIFY(!applyUpdate(u.source,u.paths.root,appKey()+".exe",error));
        QCOMPARE(contents(personal),"mine");
        QVERIFY(contents(u.paths.program()).startsWith("0.8.5"));
    }
    void feedRollbackAndCancellation() {
        User u; QVERIFY(u.make());
        QVERIFY(bundle(u.paths.root,"0.8.5")); QVERIFY(u.save());
        const auto package=u.base+"/"+appKey()+"-windows-x64.zip";
        QVERIFY(put(package,"incomplete"));
        const auto other=u.paths.root+"/.update/personal.dat";
        QVERIFY(put(other,"unchanged"));
        const auto file=u.base+"/release.json";
        auto feed=[&](const QByteArray& digest) {
            const QJsonObject asset{{"name",QFileInfo(package).fileName()},
                {"browser_download_url",QUrl::fromLocalFile(package).toString()},
                {"size",QFileInfo(package).size()},{"digest",QString::fromLatin1(digest)}};
            return put(file,QJsonDocument(QJsonObject{{"tag_name","v1.0.0"},{"assets",QJsonArray{asset}}}).toJson());
        };
        QVERIFY(feed({}));
        using State=UpdateService::State;
        UpdateService service("0.8.5",u.paths.root);
        service.setFeed(QUrl::fromLocalFile(file));
        service.check(true); service.cancel(); QCOMPARE(service.state(),State::Idle);
        service.check(true); QTRY_COMPARE_WITH_TIMEOUT(service.state(),State::Available,3000);
        service.download(); QCOMPARE(service.state(),State::Failed);
        QVERIFY(service.error().contains("empreinte"));
        QVERIFY(feed("sha256:"+QByteArray(64,'0')));
        service.check(true); QTRY_COMPARE_WITH_TIMEOUT(service.state(),State::Available,3000);
        service.download(); service.cancel(); QCOMPARE(service.state(),State::Available);
        service.download(); QTRY_COMPARE_WITH_TIMEOUT(service.state(),State::Failed,3000);
        QVERIFY2(service.error().contains("publiée"),qPrintable(service.error()));
        QCOMPARE(contents(other),"unchanged");
        QVERIFY(contents(u.paths.program()).startsWith("0.8.5"));
        QCOMPARE(QDir(u.paths.root+"/.update").entryList(QDir::AllEntries|QDir::NoDotAndDotDot),QStringList{"personal.dat"});
    }
    void setupFingerprint_data() {
        QTest::addColumn<QString>("digest");
        QTest::addColumn<bool>("downloaded");
        QTest::addColumn<bool>("both");
        QTest::newRow("missing") << QString() << false << false;
        QTest::newRow("malformed") << QString("sha256:abcd") << false << false;
        QTest::newRow("different") << ("sha256:"+QString(64,'0')) << true << false;
        QTest::newRow("bad-zip-no-fallback") << ("sha256:"+QString(64,'0')) << true << true;
    }
    void setupFingerprint() {
        QFETCH(QString,digest);
        QFETCH(bool,downloaded);
        QFETCH(bool,both);
        User u; QVERIFY(u.make()); QVERIFY(u.save());
        QVERIFY(bundle(u.paths.root,"0.8.5"));
        const auto setup=u.base+"/"+appKey()+"-Setup-x64.exe";
        const auto zip=u.base+"/"+appKey()+updateAssetSuffix();
        QVERIFY(put(setup,"not an executable")); QVERIFY(put(zip,"invalid zip"));
        const auto selected=both?zip:setup;
        auto candidate=localAsset(selected);
        if (digest.isEmpty()) candidate.remove("digest");
        else candidate.insert("digest",digest);
        const auto file=u.base+"/release.json";
        QJsonArray assets;
        if (both) assets.append(localAsset(setup));
        assets.append(candidate);
        QVERIFY(put(file,QJsonDocument(QJsonObject{{"tag_name","v1.0.0"},
            {"assets",assets}}).toJson()));
        using State=UpdateService::State;
        UpdateService service("0.8.5",u.paths.root);
        service.setFeed(QUrl::fromLocalFile(file));
        service.check();
        QTRY_COMPARE_WITH_TIMEOUT(service.state(),State::Available,4000);
        QCOMPARE(service.info().fileName,QFileInfo(selected).fileName());
        bool unpacking=false;
        connect(&service,&UpdateService::changed,this,[&]{unpacking|=service.state()==State::Unpacking;});
        service.download();
        QTRY_COMPARE_WITH_TIMEOUT(service.state(),State::Failed,4000);
        QVERIFY(!unpacking);
        QCOMPARE(service.receivedBytes(),downloaded?QFileInfo(selected).size():qint64(0));
        QVERIFY(contents(u.paths.program()).startsWith("0.8.5"));
        QVERIFY(!QFileInfo::exists(updateWorkDirectory(u.paths.root)));
    }
    void setupFromSystemTemp() {
#ifdef Q_OS_WIN
        // Typical setup: NSIS unpacks on the system drive, and the user
        // chooses an application folder on the drive holding this build.
        if (labBuild() || !qEnvironmentVariableIsSet("CLIPSAPP_QA_PACKAGE_FEED"))
            QSKIP("Set CLIPSAPP_QA_PACKAGE_FEED for an isolated test of the public package.");
        QCoreApplication::setApplicationVersion(CLIPSAPP_VERSION);
        const auto build=QCoreApplication::applicationDirPath();
        const auto archive=build+"/package-check/installer/"+appKey()+updateAssetSuffix();
        QVERIFY(plainPath(archive) && QFileInfo::exists(archive));
        User u(build); QVERIFY(u.make()); QVERIFY(u.save());
        QTemporaryDir payload(QDir::temp().filePath("setup-XXXXXX"));
        QVERIFY(payload.isValid() && plainPath(payload.path()));
        const auto tar=QDir(qEnvironmentVariable("SystemRoot")).filePath("System32/tar.exe");
        QCOMPARE(QProcess::execute(tar,{"-xf",QDir::toNativeSeparators(archive),"-C",
                                      QDir::toNativeSeparators(payload.path())}),0);
        const auto source=payload.filePath(appKey());
        auto plan=prepare(u.paths,source,false);
        QVERIFY2(plan.problem.isEmpty(),qPrintable(plan.problem));
        const auto selection=u.base+"/Jeux préférés";
        QVERIFY(QDir().mkpath(selection));
        plan.paths.root=pickedRoot(plan.paths,selection);
        QCOMPARE(plan.paths.root,selection);
        const auto drive=selection.left(3);
        QCOMPARE(pickedRoot({},drive),drive+appKey());
        qInfo().noquote()<<"Source"<<source.left(3)<<"destination"<<drive;
        const auto r=commit(plan,plan.suggested,probeStart);
        QVERIFY2(r.ok,qPrintable(r.error));
        const auto read=testLocations(u.base);
        QVERIFY(read && read->registered()); QCOMPARE(read->root,selection);
        QVERIFY(!QFileInfo::exists(u.paths.program()));
        QString error; InstallPackage sourcePack,live;
        QVERIFY(inspectPackage(source,appKey(),sourcePack,error,true));
        QVERIFY(inspectPackage(read->root,appKey(),live,error,true));
        QCOMPARE(sourcePack.files,live.files);
        QVERIFY2(probeStart(read->program(),error),qPrintable(error));
        QVERIFY2(prepareRemoval(*read,error),qPrintable(error));
#endif
    }
    void packagedUpdate_data() {
        QTest::addColumn<bool>("zip");
        QTest::addColumn<bool>("setup");
        QTest::addColumn<bool>("wrongVersion");
        QTest::newRow("zip-only") << true << false << false;
        QTest::newRow("setup-only") << false << true << false;
        QTest::newRow("zip-preferred") << true << true << false;
        QTest::newRow("setup-version-mismatch") << false << true << true;
    }
    void packagedUpdate() {
        // Opt-in with real, locally built assets. CI need not have run
        // the packaging target before the other, synthetic upgrade tests.
        if (labBuild() || !qEnvironmentVariableIsSet("CLIPSAPP_QA_PACKAGE_FEED"))
            QSKIP("Set CLIPSAPP_QA_PACKAGE_FEED for an isolated test of the public package.");
        QFETCH(bool,zip);
        QFETCH(bool,setup);
        QFETCH(bool,wrongVersion);
        QCoreApplication::setApplicationVersion(CLIPSAPP_VERSION);
        User u; QVERIFY(u.make()); QVERIFY(u.save());
        u.paths.root=u.base+"/Apps été";
        QVERIFY(bundle(u.paths.root,"0.8.5"));
        const auto folder=QCoreApplication::applicationDirPath()+"/package-check/installer/";
        const auto archive=folder+appKey()+updateAssetSuffix();
        const auto installer=folder+appKey()+"-Setup-x64.exe";
        QJsonArray assets;
        if (zip) {
            QVERIFY(plainPath(archive) && QFileInfo::exists(archive));
            assets.append(localAsset(archive));
        }
        if (setup) {
            QVERIFY(plainPath(installer) && QFileInfo::exists(installer));
            assets.append(localAsset(installer));
        }
        const auto file=u.base+"/release.json";
        const auto version=wrongVersion?QString("99.0.0"):QCoreApplication::applicationVersion();
        QVERIFY(put(file,QJsonDocument(QJsonObject{{"tag_name","v"+version},{"assets",assets}}).toJson()));
        InstallPackage old,installed;
        QString error;
        QVERIFY(inspectPackage(u.paths.root,appKey(),old,error));
        QVERIFY(recordVersion(u.paths,old));
        const auto registered=testLocations(u.base);
        QVERIFY(registered); QCOMPARE(registered->root,u.paths.root);
        const auto config=contents(u.settings);
        QVERIFY(put(u.paths.root+"/notes.txt","do not remove"));
        UpdateService service("0.8.5",u.paths.root);
        service.setFeed(QUrl::fromLocalFile(file));
        service.check();
        using State=UpdateService::State;
        QTRY_COMPARE_WITH_TIMEOUT(service.state(),State::Available,4000);
        QCOMPARE(service.info().fileName,QFileInfo(zip?archive:installer).fileName());
        service.download();
        QTRY_VERIFY_WITH_TIMEOUT(!service.busy(),150000);
        InstallPackage untouched;
        QVERIFY2(inspectPackage(u.paths.root,appKey(),untouched,error),qPrintable(error));
        QCOMPARE(untouched.files,old.files);
        QCOMPARE(contents(u.settings),config);
        QCOMPARE(contents(u.paths.root+"/notes.txt"),"do not remove");
        if (wrongVersion) {
            QCOMPARE(service.state(),State::Failed);
            QVERIFY(!service.install(error));
            return;
        }
        QVERIFY2(service.state()==State::Ready,qPrintable(service.error()));
        QVERIFY2(service.install(error),qPrintable(error));
        QCOMPARE(service.state(),State::Idle);
        QVERIFY2(inspectPackage(u.paths.root,appKey(),installed,error),qPrintable(error));
        QCOMPARE(u.paths.previousVersion(),"0.8.5");
        QVERIFY(refreshRegistration(u.paths)); QCOMPARE(u.paths.previousVersion(),QString());
        QVERIFY2(probeStart(u.paths.program(),error),qPrintable(error));
        clearUpdateLeftovers(u.paths.root);
        QCOMPARE(contents(u.settings),config);
        QCOMPARE(contents(u.paths.root+"/notes.txt"),"do not remove");
        QCOMPARE(installed.version,QCoreApplication::applicationVersion());
        QCOMPARE(installed.key,appKey());
        QVERIFY(u.paths.registered()); QVERIFY(prepareRemoval(u.paths,error));
    }
    void activeProfile() {
#ifdef Q_OS_WIN
        User u; QVERIFY(u.make()); QVERIFY(u.save());
        auto p=prepare(u.paths,u.source,false); QVERIFY(p.problem.isEmpty());
        const auto before=contents(u.settings);
        QLocalServer running;
        running.setSocketOptions(QLocalServer::UserAccessOption);
        QVERIFY(running.listen(instanceName(u.paths.config)));
        QVERIFY(!prepare(u.paths,u.source,false).problem.isEmpty());
        QVERIFY(!prepare(u.paths,u.source,true).problem.isEmpty());
        // A portable copy opened while the wizard was being filled out.
        QVERIFY(!commit(p,p.suggested,ok).ok);
        QVERIFY(!running.hasPendingConnections());
        QCOMPARE(contents(u.settings),before); QVERIFY(!u.paths.registered());
        running.close();
        QVERIFY(commit(p,p.suggested,ok).ok);
        QVERIFY(running.listen(instanceName(u.paths.config)));
        QString error;
        QVERIFY(!prepareRemoval(u.paths,error));
        QVERIFY(u.paths.registered()); QVERIFY(QFileInfo::exists(u.paths.launcher()));
        running.close();
        QVERIFY(prepareRemoval(u.paths,error));
#endif
    }
    void protectedFilePreservesBothPrograms() {
#ifdef Q_OS_WIN
        User u; QVERIFY(u.make()); QVERIFY(u.save());
        auto plan=prepare(u.paths,u.source,true);
        QVERIFY(plan.problem.isEmpty()); QVERIFY(commit(plan,plan.suggested,ok).ok);
        const auto before=contents(u.settings);
        const auto shortcut=contents(u.paths.launcher());
        const auto login=contents(u.paths.login);
        const auto receipt=contents(u.paths.receipt());
        QVERIFY(!receipt.isEmpty());
        const auto file=[](const QString& path){return QDir::toNativeSeparators(path+"/runtime/licenses/NSIS.txt").toStdWString();};
        const auto portable=file(u.source),live=file(u.paths.root);
        // The last file can be read and hashed but cannot be deleted.
        QVERIFY(SetFileAttributesW(portable.c_str(),FILE_ATTRIBUTE_READONLY));
        const auto status=retirePortable(u.paths);
        QVERIFY(SetFileAttributesW(portable.c_str(),FILE_ATTRIBUTE_NORMAL));
        QCOMPARE(status,Retirement::Busy);
        QString error; InstallPackage verified;
        QVERIFY(inspectPackage(u.source,appKey(),verified,error));
        QCOMPARE(contents(u.paths.receipt()),receipt);
        QCOMPARE(contents(u.source+"/runtime/migration.json"),receipt);
        const auto lock=CreateFileW(live.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
        QVERIFY(lock!=INVALID_HANDLE_VALUE);
        const auto removed=prepareRemoval(u.paths,error);
        CloseHandle(lock);
        QVERIFY(!removed);
        QVERIFY(u.paths.registered());
        QCOMPARE(contents(u.paths.launcher()),shortcut);
        QCOMPARE(contents(u.paths.login),login);
        QCOMPARE(contents(u.settings),before);
        QCOMPARE(contents(u.paths.receipt()),receipt);
        QVERIFY(inspectPackage(u.paths.root,appKey(),verified,error));
        QCOMPARE(retirePortable(u.paths),Retirement::Complete);
        QVERIFY(prepareRemoval(u.paths,error));
#endif
    }
    void removeImmediatelyAfterAutomaticUpdate() {
        User u; QVERIFY(u.make()); QVERIFY(u.save());
        QVERIFY(bundle(u.paths.root,"0.8.5"));
        InstallPackage old;
        QString error;
        QVERIFY(inspectPackage(u.paths.root,appKey(),old,error));
        QVERIFY(recordVersion(u.paths,old));
        const auto work=updateWorkDirectory(u.paths.root);
        QVERIFY(put(work+"/my-clip.mp4","keep me"));
        QVERIFY2(applyUpdate(u.source,u.paths.root,appKey()+".exe",error),qPrintable(error));
        QCOMPARE(QDir(work).entryList({"old-*"},QDir::Dirs).size(),1);
        // No subsequent launch to clean up the old files.
        QVERIFY2(prepareRemoval(u.paths,error),qPrintable(error));
        QCOMPARE(QDir(work).entryList(QDir::AllEntries|QDir::NoDotAndDotDot),QStringList{"my-clip.mp4"});
        QCOMPARE(contents(work+"/my-clip.mp4"),"keep me");
    }
    void uninstallBeforeFirstLaunch() {
        User u; QVERIFY(u.make()); QVERIFY(u.save());
        const auto p=prepare(u.paths,u.source,true);
        QVERIFY(commit(p,p.suggested,ok).ok);
        const auto marker=u.source+"/runtime/migration.json";
        QVERIFY(QFileInfo::exists(marker)); QVERIFY(QFileInfo::exists(u.paths.receipt()));
        QVERIFY(!prepare(u.paths,u.source,false).problem.isEmpty());
        QString error;
        QVERIFY2(prepareRemoval(u.paths,error),qPrintable(error));
        QVERIFY(!QFileInfo::exists(u.paths.receipt())); QVERIFY(!QFileInfo::exists(marker));
        QCOMPARE(retirePortable(u.paths),Retirement::None);
        InstallPackage old;
        QVERIFY(inspectPackage(u.source,appKey(),old,error,true));
    }
    void differentSourceCannotBeRemoved() {
        User u; QVERIFY(u.make()); QVERIFY(u.save());
        auto p=prepare(u.paths,u.source,true);
        QVERIFY(commit(p,p.suggested,ok).ok);
        QVERIFY(put(u.source+"/runtime/ffmpeg.exe","replaced"));
        QCOMPARE(retirePortable(u.paths),Retirement::Unsafe);
        QVERIFY(QFileInfo::exists(u.source+"/"+appKey()+".exe"));
        QCOMPARE(contents(u.source+"/runtime/ffmpeg.exe"),"replaced");
    }
};
QTEST_GUILESS_MAIN(InstallTests)
#include "install_tests.moc"
