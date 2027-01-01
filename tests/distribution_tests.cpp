#include <QTest>
#include "quick_metrics.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QQuickItem>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUuid>
#include "quick/studio.h"
#include "quick/update_exit.h"
#include "quick/installer.h"
#include "platform/install.h"
#include "core/clip_library.h"
#include "core/variant.h"

namespace clipsapp {
std::shared_ptr<CaptureBackend> createSyntheticCaptureBackend(const RecordingProfile&);
}
using namespace clipsapp;
using namespace clipsapp::quick;

namespace {
bool put(const QString& path,const QByteArray& data) {
    QFile f(path);
    return QDir().mkpath(QFileInfo(path).absolutePath()) && f.open(QIODevice::WriteOnly) && f.write(data)==data.size();
}
QQuickItem* visual(QQuickItem* root,const QString& id) {
    if (!root || !root->isVisible()) return nullptr;
    if (root->objectName()==id) return root;
    for (auto* child:root->childItems()) if (auto* found=visual(child,id)) return found;
    return nullptr;
}
bool click(Studio& window,const QString& id) {
    auto* button=visual(window.rootObject(),id);
    if (!button || !button->isEnabled()) return false;
    QTest::mouseClick(&window,Qt::LeftButton,Qt::NoModifier,button->mapToScene(button->boundingRect().center()).toPoint());
    return true;
}
bool picture(Studio& window,const QString& name) {
    const auto folder=QCoreApplication::applicationDirPath()+"/ui-previews";
    return QDir().mkpath(folder) && window.grabWindow().save(folder+"/qml-updates-"+name+".png");
}
struct Fixture {
    QTemporaryDir directory;
    QString profile,base;
    QUrl feed;
    bool make(bool custom=false) {
        if (!directory.isValid()) return false;
        base=directory.filePath("build/qa-setup/test-"+QUuid::createUuid().toString(QUuid::Id128));
        if (!put(base+"/isolated.txt","Clipsapp installer integration test")) return false;
        auto dest=install::testLocations(base);
        if (!dest) return false;
        if (custom) dest->root=base+"/Clipsapp été";
        profile=dest->config;
        auto settings=AppConfig::defaults();
        settings.libraryPath=directory.filePath("Media");
        settings.setUpdateMode("manual");
        settings.motion=1;
        settings.clipSavedSound=settings.clipSavedNotification=settings.recordSound=settings.stopSound=false;
        auto& current=*settings.activeProfile();
        current.video.targetId="synthetic"; current.video.fps=30;
        current.video.width=1920; current.video.height=1080; current.video.preset.clear();
        current.video.bitrateMbps=5;
        for (auto& source:current.sources) { source.enabled=true; source.targetId="synthetic"; }
        QString error;
        if (!QDir().mkpath(settings.libraryPath) || !ConfigStore(profile).save(settings,error)) return false;
        InstallPackage pack;
        pack.key=appKey(); pack.version=QCoreApplication::applicationVersion(); pack.root=dest->root;
        if (!put(dest->program(),"test") || !put(dest->root+"/"+InstallPackage::catalogue(),"{}") ||
            !install::recordVersion(*dest,pack)) return false;
        // An invalid fingerprint exercises the failure path, never execute a test payload.
        const auto archive=base+"/"+appKey()+"-windows-x64.zip";
        if (!put(archive,"test")) return false;
        const QJsonObject asset{{"name",QFileInfo(archive).fileName()},{"size",4},
            {"digest","sha256:"+QString(64,'0')},{"browser_download_url",QUrl::fromLocalFile(archive).toString()}};
        feed=QUrl::fromLocalFile(base+"/release.json");
        return put(feed.toLocalFile(),QJsonDocument(QJsonObject{{"tag_name","v99.0.0"},{"assets",QJsonArray{asset}}}).toJson());
    }
};
}
class DistributionTests final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        QCoreApplication::setApplicationVersion(CLIPSAPP_VERSION);
    }
    void backdrop() {
        Fixture f; QVERIFY(f.make());
        Studio window(f.profile,true);
        QVERIFY(window.initialize());
        auto* background=visual(window.rootObject(),"sceneBackdrop");
        QVERIFY(background);
        const auto choice=qgetenv("CLIPSAPP_QA_BACKDROP");
        const auto full=QSize(1600,1000);
        const auto compact=QSize(640,400);
        const auto natural=background->property("sourceSize").toSize();
        QCOMPARE(natural,window.software()?full:compact);
        if (choice=="full") background->setProperty("sourceSize",full);
        QuickMetrics trace;
        trace.attach(window);
        window.setFlag(Qt::WindowTransparentForInput);
        window.setPosition(window.screen()->availableGeometry().topLeft()-QPoint(window.width()-2,window.height()-2));
        window.show();
        QTRY_VERIFY_WITH_TIMEOUT(window.isExposed(),2000);
        trace.settle(1100);
        if (!choice.isEmpty()) {
            trace.memory("ready");
            trace.measure("still",[]{},1250);
            trace.memory("settled");
            window.hide();
            trace.settle(2400); trace.memory("hidden");
            return;
        }
        if (window.software()) return;
        const auto small=window.grabWindow().convertToFormat(QImage::Format_RGB32);
        background->setProperty("sourceSize",full);
        QTest::qWait(310);
        const auto large=window.grabWindow().convertToFormat(QImage::Format_RGB32);
        QVERIFY(!small.isNull()); QCOMPARE(large.size(),small.size());
        qint64 diff=0,pixels=0,above=0; int maximum=0;
        for (int y=0;y<small.height();++y) {
            const auto* a=reinterpret_cast<const QRgb*>(small.constScanLine(y));
            const auto* b=reinterpret_cast<const QRgb*>(large.constScanLine(y));
            for (int x=0;x<small.width();++x) {
                const auto delta=std::max({std::abs(qRed(a[x])-qRed(b[x])),std::abs(qGreen(a[x])-qGreen(b[x])),
                                           std::abs(qBlue(a[x])-qBlue(b[x]))});
                ++pixels; diff+=delta;
                above+=delta>2; maximum=std::max(maximum,delta);
            }
        }
        qInfo()<<"Gradient mean"<<double(diff)/pixels<<"max"<<maximum<<"outliers"<<above<<"pixels"<<pixels;
        QVERIFY(double(diff)/pixels<.45);
        QVERIFY(above<pixels/10000);
    }
    void cancelWizard() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto base=directory.filePath("build/qa-setup/test-"+QUuid::createUuid().toString(QUuid::Id128));
        QVERIFY(put(base+"/isolated.txt","Clipsapp installer integration test"));
        const auto places=install::testLocations(base); QVERIFY(places);
        QVERIFY(put(base+"/scenario.json",R"({"action":"cancel"})"));
        install::Plan plan;
        plan.paths=*places;
        plan.config=AppConfig::defaults();
        SetupWizard wizard(std::move(plan),{},false);
        QSignalSpy completed(&wizard,&SetupWizard::completed);
        QCOMPARE(wizard.run(),int(SetupWizard::Declined));
        QCOMPARE(completed.size(),1);
        QVERIFY(!QFileInfo::exists(places->root));
        QVERIFY(!QFileInfo::exists(places->config));
        QVERIFY(!QFileInfo::exists(places->registration));
        QVERIFY(!QFileInfo::exists(places->login));
        QVERIFY(!QFileInfo::exists(places->launcher()));
    }
    void setupPreview_data() {
        QTest::addColumn<bool>("existing");
        QTest::newRow("new")<<false;
        QTest::newRow("update")<<true;
    }
    void setupPreview() {
        if (!qEnvironmentVariableIsSet("CLIPSAPP_QA_SETUP_PREVIEW"))
            QSKIP("Set CLIPSAPP_QA_SETUP_PREVIEW to capture the isolated setup wizard.");
        QFETCH(bool,existing);
        Fixture f;
        if (existing) {
            QVERIFY(f.make());
        } else {
            QVERIFY(f.directory.isValid());
            f.base=f.directory.filePath("build/qa-setup/test-"+QUuid::createUuid().toString(QUuid::Id128));
            QVERIFY(put(f.base+"/isolated.txt","Clipsapp installer integration test"));
        }
        const auto places=install::testLocations(f.base); QVERIFY(places);
        install::Plan plan;
        plan.paths=*places;
        plan.source=f.base+"/Source";
        plan.reinstall=plan.paths.registered();
        QCOMPARE(plan.reinstall,existing);
        const auto actionEn=plan.reinstall?QString("Update"):QString("Install");
        const auto actionFr=plan.reinstall?QString("Mettre à jour"):QString("Installer");
        plan.config=AppConfig::defaults();
        plan.config.libraryPath=f.base+"/Media";
        const auto path=plan.paths.root;
        const bool existed=QFileInfo::exists(path);
        SetupWizard wizard(std::move(plan),{},false);
        wizard.setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput);
        wizard.setPosition(-28000,-28000);
        wizard.setSource(QUrl("qrc:/Studio/Setup.qml"));
        QCOMPARE(wizard.status(),QQuickView::Ready);
        wizard.show();
        QTest::qWait(550);
        const auto* label=visual(wizard.rootObject(),"setupFolderPath");
        QVERIFY(label);
        QCOMPARE(label->property("text").toString(),QDir::toNativeSeparators(path));
        const auto folder=QCoreApplication::applicationDirPath()+"/ui-previews";
        QVERIFY(QDir().mkpath(folder));
        const auto prefix=folder+(existing?"/qml-update-setup-":"/qml-setup-");
        QVERIFY(wizard.grabWindow().save(prefix+"default.png"));
        auto* confirm=visual(wizard.rootObject(),"confirmSetup"); QVERIFY(confirm);
        auto* en=visual(wizard.rootObject(),"setupEnglish"); QVERIFY(en);
        auto* fr=visual(wizard.rootObject(),"setupFrench"); QVERIFY(fr);
        const auto checkLanguage=[&](bool english) {
            QCOMPARE(en->property("variant").toInt(),english?2:3);
            QCOMPARE(fr->property("variant").toInt(),english?3:2);
        };
        // The displayed language is highlighted even before the user confirms it.
        checkLanguage(true);
        QCOMPARE(confirm->property("text").toString(),actionEn);
        QVERIFY(!confirm->property("available").toBool());
        for (bool english:{false,true}) {
            auto* lang=english?en:fr;
            QTest::mouseClick(&wizard,Qt::LeftButton,Qt::NoModifier,lang->mapToScene(lang->boundingRect().center()).toPoint());
            QTest::qWait(200);
            checkLanguage(english);
            QCOMPARE(confirm->property("text").toString(),english?actionEn:actionFr);
            QVERIFY(confirm->property("available").toBool());
            QVERIFY(wizard.grabWindow().save(prefix+(english?"en.png":"fr.png")));
        }
        wizard.hide();
        wizard.setSource({});
        QCOMPARE(QFileInfo::exists(path),existed);
    }
    void chooseSetupLocation_data() {
        QTest::addColumn<QString>("via");
        QTest::addColumn<QString>("selection");
        QTest::addColumn<bool>("reset");
        QTest::newRow("icon")<<"setupFolderIcon"<<"Clipsapp été"<<false;
        QTest::newRow("path")<<"setupFolderPath"<<"Programmes"<<false;
        QTest::newRow("button")<<"setupBrowse"<<"Mon application"<<false;
        QTest::newRow("cancel picker")<<"setupBrowse"<<""<<false;
        QTest::newRow("return to default")<<"setupFolderIcon"<<"Clipsapp été"<<true;
        QTest::newRow("protect library")<<"setupBrowse"<<"Clips"<<false;
    }
    void chooseSetupLocation() {
        QFETCH(QString,via); QFETCH(QString,selection); QFETCH(bool,reset);
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto base=directory.filePath("build/qa-setup/test-"+QUuid::createUuid().toString(QUuid::Id128));
        QVERIFY(put(base+"/isolated.txt","Clipsapp installer integration test"));
        const auto places=install::testLocations(base); QVERIFY(places);
        const auto selected=selection.isEmpty()?QString():base+"/"+selection;
        if (!selected.isEmpty()) QVERIFY(QDir().mkpath(selected));
        if (selection=="Programmes") QVERIFY(put(selected+"/autre.txt","keep"));
        const QJsonObject scenario{{"action","cancel"},{"via",via},{"folder",selected},{"reset",reset}};
        QVERIFY(put(base+"/scenario.json",QJsonDocument(scenario).toJson()));
        install::Plan plan;
        plan.paths=*places; plan.source=base+"/source";
        plan.config=AppConfig::defaults(); plan.config.libraryPath=base+"/Clips";
        SetupWizard wizard(std::move(plan),{},false);
        bool enabled=false,canReset=false;
        connect(&wizard,&SetupWizard::completed,&wizard,[&]{
            const auto* confirm=visual(wizard.rootObject(),"confirmSetup");
            enabled=confirm && confirm->property("available").toBool();
            canReset=visual(wizard.rootObject(),"setupDefault")!=nullptr;
        });
        QSignalSpy changes(&wizard,&SetupWizard::locationChanged);
        QCOMPARE(wizard.run(),int(SetupWizard::Declined));
        QCOMPARE(changes.size(),selected.isEmpty()?0:reset?2:1);
        const auto target=selected.isEmpty() || reset?places->root:
            selection=="Programmes"?selected+"/"+appKey():selected;
        QCOMPARE(wizard.location(),QDir::toNativeSeparators(target));
        QCOMPARE(enabled,selection!="Clips");
        QCOMPARE(wizard.locationError().isEmpty(),selection!="Clips");
        QCOMPARE(canReset,target!=places->root);
        QVERIFY(!QFileInfo::exists(places->root));
        QVERIFY(!QFileInfo::exists(places->config));
        QVERIFY(!QFileInfo::exists(places->registration));
        QVERIFY(!QFileInfo::exists(places->login));
        QVERIFY(!QFileInfo::exists(places->launcher()));
        if (selection=="Programmes") QVERIFY(!QFileInfo::exists(target));
    }
    void liveMemory() {
        Fixture f; QVERIFY(f.make());
        Studio window(f.profile,true);
        QVERIFY(window.initialize()); window.show();
        auto* scene=visual(window.rootObject(),"scene"); QVERIFY(scene);
        scene->setProperty("page",20);
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"diagnostic-memory"),2500);
        const auto info=window.memoryUsage();
        qInfo()<<"Diagnostic RAM"<<info;
#ifdef Q_OS_WIN
        QVERIFY(info["total"].toLongLong()>0);
        QVERIFY(info["commit"].toLongLong()>0);
        QVERIFY(info["resident"].toLongLong()<=info["total"].toLongLong());
#endif
        QVERIFY(!info["active"].toBool()); QCOMPARE(info["buffer"].toLongLong(),0LL);
        auto* timer=window.rootObject()->findChild<QObject*>("diagnosticMemoryTimer");
        QVERIFY(timer); QTRY_VERIFY(timer->property("running").toBool());
        QTest::qWait(500);
        auto* card=visual(scene,"diagnostic-memory"); QVERIFY(card);
        QTest::mouseMove(&window,card->mapToScene(card->boundingRect().center()).toPoint());
        QTest::qWait(840); QVERIFY(picture(window,"ram"));
        window.hide(); QTRY_VERIFY(!timer->property("running").toBool());
        window.show(); QTRY_VERIFY(timer->property("running").toBool());
        QVERIFY(window.smokeReport().value("qmlWarnings").toArray().isEmpty());
    }
    void preferenceEditor() {
        Fixture f; QVERIFY(f.make());
        Studio window(f.profile,true);
        QVERIFY(window.initialize()); window.show();
        auto* scene=visual(window.rootObject(),"scene"); QVERIFY(scene);
        scene->setProperty("detail",4); scene->setProperty("page",6);
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"settings-updates"),2500);
        QTest::qWait(540);
        QVERIFY(picture(window,"system"));
        QVERIFY(click(window,"settings-updates"));
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"updatePanel"),1000);
        QTest::qWait(400);
        QVERIFY(!window.updates());
        QVERIFY(!visual(scene,"update-action"));
        QCOMPARE(window.options()["updateMode"].toString(),"manual");
        QVERIFY(click(window,"update-auto"));
        QTest::qWait(210); QVERIFY(picture(window,"preferences"));
        QCOMPARE(window.options()["updateMode"].toString(),"manual");
        QVERIFY(click(window,"update-save"));
        QTRY_COMPARE_WITH_TIMEOUT(window.options()["updateMode"].toString(),QString("auto"),800);
        QVERIFY(!window.dirty()); QVERIFY(!window.updates());
        AppConfig saved; QString error;
        QVERIFY(ConfigStore(f.profile).load(saved,error));
        QCOMPARE(saved.updateMode(),"auto");
        // Saving this preference cannot commit another unfinished change.
        window.preferences()->set("closeToTray",!saved.closeToTray);
        QVERIFY(window.dirty());
        QVERIFY(window.saveUpdateMode("manual"));
        AppConfig current;
        QVERIFY(ConfigStore(f.profile).load(current,error));
        QCOMPARE(current.updateMode(),"manual"); QCOMPARE(current.closeToTray,saved.closeToTray);
        QVERIFY(window.dirty()); QVERIFY(!window.saveUpdateMode("bad"));
        window.preferences()->set("closeToTray",saved.closeToTray);
        QVERIFY(!window.dirty());
        QVERIFY(!window.followTestFeed(f.base,QUrl("https://example.invalid")));
        QVERIFY(window.followTestFeed(f.base,f.feed));
        QVERIFY(!window.followTestFeed(f.base,f.feed));
        QVERIFY(click(window,"settings-updates")); QTest::qWait(360);
        QVERIFY(click(window,"update-action"));
        QTRY_COMPARE_WITH_TIMEOUT(window.updates()->state(),UpdateService::State::Available,3000);
        QTest::qWait(330); QVERIFY(picture(window,"available"));
        QVERIFY(click(window,"update-action"));
        QTRY_COMPARE_WITH_TIMEOUT(window.updates()->state(),UpdateService::State::Failed,3000);
        QVERIFY(!window.distribution()["error"].toString().isEmpty());
        QVERIFY(!window.distribution()["installPending"].toBool());
        QVERIFY(!window.relaunchRequested());
        QVERIFY(window.smokeReport().value("qmlWarnings").toArray().isEmpty());
    }
    void deferredExit() {
        Fixture f; QVERIFY(f.make());
        Studio window(f.profile,true);
        QVERIFY(window.initialize()); window.show();
        QVERIFY(window.followTestFeed(f.base,f.feed));
        auto* service=window.updates();
        using State=UpdateService::State;
        QVERIFY(window.saveUpdateMode("notify"));
        QTRY_COMPARE_WITH_TIMEOUT(service->state(),State::Available,3000);
        QVERIFY(!awaitAutomaticUpdate(window,true));
        QCOMPARE(service->state(),State::Available); QCOMPARE(service->receivedBytes(),0);
        QVERIFY(window.saveUpdateMode("auto"));
        // A previous cancellation must not be undone by closing.
        QVERIFY(!awaitAutomaticUpdate(window,false));
        QCOMPARE(service->state(),State::Available);
        bool clicked=false;
        QTimer::singleShot(0,&window,[&]{
            for (auto* w:QGuiApplication::topLevelWindows()) {
                auto* panel=qobject_cast<QQuickView*>(w);
                if (!panel || panel->objectName()!="updateAtExit") continue;
                auto* skip=visual(panel->rootObject(),"skipUpdate");
                clicked=skip && QMetaObject::invokeMethod(skip,"clicked");
            }
        });
        QVERIFY(!awaitAutomaticUpdate(window,true));
        QVERIFY(clicked);
        QCOMPARE(service->state(),State::Available); QCOMPARE(service->receivedBytes(),0);
        QVERIFY(!window.relaunchRequested());
        QVERIFY(!awaitAutomaticUpdate(window,true)); // Bad fingerprint
        QCOMPARE(service->state(),State::Failed);
        QVERIFY(window.smokeReport().value("qmlWarnings").toArray().isEmpty());
    }
    void deferredDuringFileJob() {
        Fixture f; QVERIFY(f.make());
        const auto folder=screenshotsDirectory(f.directory.filePath("Media"))+"/Test";
        QVERIFY(QDir().mkpath(folder));
        const auto shot=folder+"/sample.png";
        QImage photo(320,180,QImage::Format_RGB32); photo.fill(Qt::green);
        QVERIFY(photo.save(shot));
        // Keep a real file job in flight past the idle timer, entirely in the fixture.
        auto gate=std::make_shared<QSemaphore>();
        Studio window(f.profile,true,[gate,shot](const QString& path,QString&) {
            return path==shot && gate->tryAcquire(1,15000) && QFile::rename(path,path+".recycled");
        });
        QSemaphoreReleaser unblockOnFailure(*gate);
        QVERIFY(window.initialize()); window.show();
        QVERIFY(window.followTestFeed(f.base,f.feed));
        QTRY_COMPARE_WITH_TIMEOUT(window.shots().count(),1,5000);
        window.trashFiles({shot},false);
        QVERIFY(window.filesBusy());
        auto* service=window.updates();
        using State=UpdateService::State;
        QVERIFY(window.saveUpdateMode("auto"));
        QTRY_COMPARE_WITH_TIMEOUT(service->state(),State::Available,3000);
        QTest::qWait(2200);
        QVERIFY(window.filesBusy());
        QVERIFY(window.distribution()["waiting"].toBool());
        QCOMPARE(service->state(),State::Available);
        QCOMPARE(service->receivedBytes(),0);
        unblockOnFailure.cancel()->release();
        QTRY_VERIFY_WITH_TIMEOUT(!window.filesBusy(),4000);
        QVERIFY(QFileInfo::exists(shot+".recycled"));
        // It must resume by itself. The fixture intentionally has a bad digest.
        QTRY_COMPARE_WITH_TIMEOUT(service->state(),State::Failed,5500);
        QVERIFY(service->error().contains("publiée"));
        QVERIFY(!window.relaunchRequested());
    }
    void journalAfterRestart() {
        Fixture f; QVERIFY(f.make(true));
        Studio window(f.profile,true);
        QVERIFY(window.initialize()); window.show();
        auto* scene=visual(window.rootObject(),"scene"); QVERIFY(scene);
        window.announceUpdated("0.8.5");
        QTRY_COMPARE_WITH_TIMEOUT(scene->property("page").toInt(),26,3000);
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"journal"),3000);
        QCOMPARE(window.updatedFrom(),QString("0.8.5"));
        QVERIFY(window.smokeReport().value("qmlWarnings").toArray().isEmpty());
    }
    void deferredPackage_data() {
        QTest::addColumn<QString>("assetName");
        QTest::addColumn<bool>("oneClick");
        QTest::newRow("zip-only") << (appKey()+updateAssetSuffix()) << false;
        QTest::newRow("setup-only") << (appKey()+"-Setup-x64.exe") << false;
        QTest::newRow("zip-one-click") << (appKey()+updateAssetSuffix()) << true;
        QTest::newRow("setup-one-click") << (appKey()+"-Setup-x64.exe") << true;
    }
    void deferredPackage() {
        if (labBuild() || !qEnvironmentVariableIsSet("CLIPSAPP_QA_PACKAGE_FEED"))
            QSKIP("Set CLIPSAPP_QA_PACKAGE_FEED for an isolated test of the public package.");
        QFETCH(QString,assetName);
        QFETCH(bool,oneClick);
        QVERIFY(QDir().mkpath(QCoreApplication::applicationDirPath()+"/ui-previews"));
        Fixture f; QVERIFY(f.make(true));
        const auto dest=install::testLocations(f.base); QVERIFY(dest);
        QCOMPARE(dest->root,f.base+"/Clipsapp été");
        QVERIFY(!QFileInfo::exists(dest->defaultRoot()));
        const auto archive=QCoreApplication::applicationDirPath()+"/package-check/installer/"+assetName;
        QVERIFY(plainPath(archive) && QFileInfo::exists(archive));
        InstallPackage old;
        old.version="0.8.5"; old.root=dest->root; old.key=appKey();
        QVERIFY(install::recordVersion(*dest,old));
        const QJsonObject asset{{"name",QFileInfo(archive).fileName()},{"size",QFileInfo(archive).size()},
            {"digest","sha256:"+QString::fromLatin1(fileDigest(archive))},{"browser_download_url",QUrl::fromLocalFile(archive).toString()}};
        QVERIFY(put(f.feed.toLocalFile(),QJsonDocument(QJsonObject{
            {"tag_name","v"+QCoreApplication::applicationVersion()},{"assets",QJsonArray{asset}}}).toJson()));
        Studio window(f.profile,true);
        QVERIFY(window.initialize()); window.show();
        QVERIFY(window.followTestFeed(f.base,f.feed));
        auto* service=window.updates();
        using State=UpdateService::State;
        QVERIFY(window.saveUpdateMode(oneClick?"notify":"auto"));
        QTRY_COMPARE_WITH_TIMEOUT(service->state(),State::Available,3000);
        QCOMPARE(service->info().fileName,assetName);
        if (oneClick) {
            QVERIFY(!window.distribution()["installPending"].toBool());
            window.updateAction();
            QCOMPARE(service->state(),State::Downloading);
            QVERIFY(window.distribution()["installPending"].toBool());
            QTRY_VERIFY_WITH_TIMEOUT(!service->busy(),150000);
            QVERIFY2(service->state()==State::Ready,qPrintable(service->error()));
            // In isolation the intent must survive verification without quitting.
            QVERIFY(window.distribution()["installPending"].toBool());
            QVERIFY(window.isVisible());
            QVERIFY(!window.relaunchRequested());
            QCOMPARE(dest->previousVersion(),old.version);
            QVERIFY(window.smokeReport().value("qmlWarnings").toArray().isEmpty());
            return;
        }
        QVERIFY(window.distribution()["waiting"].toBool());
        bool seen=false;
        QTimer::singleShot(625,&window,[&]{
            for (auto* w:QGuiApplication::topLevelWindows()) {
                auto* panel=qobject_cast<QQuickView*>(w);
                if (!panel || panel->objectName()!="updateAtExit") continue;
                seen=panel->grabWindow().save(QCoreApplication::applicationDirPath()+"/ui-previews/qml-updates-exit.png");
            }
        });
        window.hide();
        QVERIFY2(awaitAutomaticUpdate(window,true),qPrintable(service->error()));
        QVERIFY(seen); QCOMPARE(service->state(),State::Ready);
        QVERIFY(!window.relaunchRequested());
        QVERIFY(window.smokeReport().value("qmlWarnings").toArray().isEmpty());
    }
    void policiesAndReplay() {
        Fixture f; QVERIFY(f.make());
        Studio window(f.profile,true,{},[](RecordingProfile p) {
            if (p.video.targetId!="synthetic") return std::shared_ptr<CaptureBackend>{};
            p.video.width=384; p.video.height=216;
            return createSyntheticCaptureBackend(p);
        });
        QVERIFY(window.initialize()); window.show();
        QVERIFY(window.followTestFeed(f.base,f.feed));
        using State=UpdateService::State;
        auto* service=window.updates();
        QSignalSpy offered(service,&UpdateService::available);
        QSignalSpy sweep(&window,&Studio::memoryReclaimed);
        QTest::qWait(4250); QCOMPARE(service->state(),State::Idle);
        QVERIFY(window.saveUpdateMode("notify"));
        QTRY_COMPARE_WITH_TIMEOUT(offered.size(),1,2500);
        QCOMPARE(service->state(),State::Available);
        QVERIFY(!window.distribution()["waiting"].toBool());
        QCOMPARE(service->receivedBytes(),0);
        window.toggleReplay();
        QTRY_VERIFY_WITH_TIMEOUT(window.capture()["active"].toBool(),4500);
        QVERIFY(window.saveUpdateMode("auto"));
        QVERIFY(window.distribution()["waiting"].toBool());
        QVERIFY(!awaitAutomaticUpdate(window,true));
        emit window.player().resourcesReleased();
        auto* scene=visual(window.rootObject(),"scene"); QVERIFY(scene);
        scene->setProperty("page",20);
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"diagnostic-memory"),2000);
        // Observe several live refreshes, past both the idle download delay
        // and the update notification. Keep checking the real card as well
        // as the backend so stale replay figures cannot pass this test.
        auto* timer=window.rootObject()->findChild<QObject*>("diagnosticMemoryTimer");
        QVERIFY(timer);
        QSignalSpy samples(timer,SIGNAL(triggered()));
        QVERIFY(samples.isValid());
        const auto shows=[scene](const QString& label) {
            auto* area=visual(scene,"diagnostic-memory");
            if (!area || !area->parentItem()) return false;
            for (auto* item:area->parentItem()->childItems())
                if (item->isVisible() && item->property("text").toString().startsWith(label)) return true;
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(samples.size()>=5,10800);
        QVERIFY(shows("Tampon du replay"));
        QVERIFY(picture(window,"ram-replay"));
        const auto memory=window.memoryUsage();
        QVERIFY(memory["active"].toBool()); QVERIFY(!memory["disk"].toBool());
        QVERIFY(memory["buffer"].toLongLong()>0);
        QCOMPARE(sweep.count(),0); QCOMPARE(service->state(),State::Available);
        QVERIFY(window.capture()["active"].toBool()); QCOMPARE(service->receivedBytes(),0);
        window.toggleReplay();
        QTRY_VERIFY_WITH_TIMEOUT(!window.capture()["busy"].toBool(),4500);
        QTRY_COMPARE_WITH_TIMEOUT(service->state(),State::Failed,5500);
        QTRY_VERIFY_WITH_TIMEOUT(shows("Replay arrêté"),3000);
        QVERIFY(service->error().contains("publiée"));
        QVERIFY(!window.relaunchRequested());
        QVERIFY(window.smokeReport().value("qmlWarnings").toArray().isEmpty());
    }
};
QTEST_MAIN(DistributionTests)
#include "distribution_tests.moc"
