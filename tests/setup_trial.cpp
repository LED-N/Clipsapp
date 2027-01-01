// Manual rehearsal only. No account install, registry, autostart, network,
// global shortcut, real library or user-supplied path is needed.
#include "quick/studio.h"
#include "platform/install.h"
#include "core/i18n.h"
#include "core/variant.h"
#include "ui/theme.h"
#include <QApplication>
#include <QCryptographicHash>
#include <QEventLoop>
#include <QTest>
#include <memory>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QMouseEvent>
#include <QProcess>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QScreen>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>

void includeStudioCache();
using namespace clipsapp;
using namespace clipsapp::quick;

namespace {
QString path(const QString& dir,const QString& name) { return QDir(dir).filePath(name); }
bool put(const QString& name,const QByteArray& data) {
    QFile f(name);
    return plainPath(name) && QDir().mkpath(QFileInfo(name).absolutePath()) &&
        f.open(QIODevice::NewOnly|QIODevice::WriteOnly) && f.write(data)==data.size();
}
bool run(const QString& exe,const QStringList& args,const QString& cwd,bool sdk=false,int expected=0,const QString& scratch={}) {
    QProcess child;
    auto env=QProcessEnvironment::systemEnvironment();
    env.remove("QT_PLUGIN_PATH"); env.remove("QML_IMPORT_PATH"); env.remove("QML2_IMPORT_PATH");
    const auto windows=env.value("SystemRoot");
    if (!scratch.isEmpty()) {
        if (!plainPath(scratch) || !QFileInfo(scratch).isDir()) return false;
        env.insert("TEMP",QDir::toNativeSeparators(scratch));
        env.insert("TMP",QDir::toNativeSeparators(scratch));
    }
    env.insert("PATH",(sdk?QDir::toNativeSeparators(QCoreApplication::applicationDirPath())+";":QString())+
                        windows+"/System32;"+windows);
    child.setProcessEnvironment(env);
    child.setWorkingDirectory(cwd);
    child.start(exe,args);
    if (!child.waitForStarted(10000) || !child.waitForFinished(120000)) {
        qWarning().noquote()<<"Programme d’essai indisponible"<<QFileInfo(exe).fileName()<<child.errorString();
        return false;
    }
    if (child.exitCode()!=expected) qWarning().noquote()<<QFileInfo(exe).fileName()<<child.exitCode()<<child.readAllStandardError().left(300);
    return child.exitStatus()==QProcess::NormalExit && child.exitCode()==expected;
}

const QString product="Clipsapp";
const QString fileName=product+".exe";
const QString archive=product+"-windows-x64.zip";
const QString setupName=product+"-Setup-x64.exe";
QString buildDir() { return QCoreApplication::applicationDirPath(); }
// Accept only a local build already exercised by test-setup.ps1. These hashes
// detect stale builds, they do not authenticate downloads.
QString verifiedPackage(QByteArray& zipDigest,QByteArray& setupDigest) {
    QFile report(QDir::cleanPath(buildDir()+"/../qa05/setup/validation.json"));
    if (!plainPath(report.fileName()) || !report.open(QIODevice::ReadOnly) || report.size()>65536) return {};
    const auto proof=QJsonDocument::fromJson(report.readAll()).object();
    if (proof.value("mode").toString()!="isolated" || proof.value("realAccount").toBool(true) ||
        proof.value("version").toString()!=QCoreApplication::applicationVersion()) return {};
    zipDigest=proof.value("zip").toString().toLatin1().toLower();
    setupDigest=proof.value("setup").toString().toLatin1().toLower();
    if (zipDigest.size()!=64 || setupDigest.size()!=64) return {};
    for (const auto* folder:{"/package-check/installer","/../../dist"}) {
        const auto dir=QDir::cleanPath(buildDir()+folder);
        const auto zip=path(dir,archive),exe=path(dir,setupName);
        if (plainPath(zip) && plainPath(exe) && fileDigest(zip)==zipDigest && fileDigest(exe)==setupDigest)
            return dir;
    }
    return {};
}
bool unpack(const QString& zip,const QString& to,const QByteArray& digest) {
    if (!plainPath(zip) || fileDigest(zip)!=digest || !plainPath(to) ||
        QFileInfo::exists(to) || !QDir().mkpath(to)) return false;
    const auto tar=path(qEnvironmentVariable("SystemRoot"),"System32/tar.exe");
    return run(tar,{"-xf",QDir::toNativeSeparators(zip),"-C",QDir::toNativeSeparators(to)},to);
}
using Notice=std::function<void(int,QString)>;
struct Exercise {
    QTemporaryDir work{QDir::cleanPath(buildDir()+"/../essai-XXXXXX")};
    const QString lab=work.filePath("build/qa-setup/test-"+QUuid::createUuid().toString(QUuid::Id128));
    const bool migration;
    bool deferred=false;
    QString source,profileId,witness;
    install::Plan plan;
    explicit Exercise(bool fromOld):migration(fromOld){}
    QString folder(int choice) const {
        return choice==1?path(lab,"Applications"):choice==2?path(lab,"Logiciels/Clipsapp perso"):QString();
    }
    QString prepare(const Notice& note) {
        if (!work.isValid() || !plainPath(work.path()) || !containsPath(work.path(),lab) ||
            !put(path(lab,"isolated.txt"),"Clipsapp installer integration test")) return "Impossible de préparer le dossier temporaire.";
        const auto cfg=install::testLocations(lab);
        if (!cfg || !cfg->isTest() || cfg->registered()) return "Le profil temporaire est indisponible.";
        if (!put(path(folder(1),"voisin.txt"),"keep") || !QDir().mkpath(folder(2)))
            return "Impossible de préparer les deux dossiers d’essai.";
        QByteArray nextZip,setupExe;
        const auto dist=verifiedPackage(nextZip,setupExe);
        if (dist.isEmpty()) return "Validez au préalable le setup et le ZIP locaux avec scripts/test-setup.ps1.";
        source=path(lab,"portable");
        if (migration) {
            note(12,"Préparation du portable d’essai");
            if (!put(path(source,"runtime/manifest.txt"),"Clipsapp.exe\nDesinstaller Clipsapp.bat\nruntime/manifest.txt\n") ||
                !put(path(source,"Desinstaller Clipsapp.bat"),"@rem Fixture") ||
                !QDir().mkpath(path(source,".update/download")))
                return "Impossible de préparer le portable d’essai.";
            QString why;
            note(31,"Préparation du profil temporaire");
            auto config=AppConfig::defaults();
            config.libraryPath=path(source,"Mes clips");
            config.autoReplay="off";config.launchAtLogin=false;config.startMenuShortcut=true;
            config.setUpdateMode("notify");
            config.theme.accent="#b293fa";
            config.replayGames={"JeuTemoin.exe"};
            profileId=config.activeProfileId;
            witness=path(config.libraryPath,"temoin.txt");
            if (!put(witness,"personal") || !ConfigStore(cfg->config).save(config,why))
                return "Impossible de créer les préférences et le fichier témoin.";
        } else {
            // /VERIFY unpacks and checks the actual setup without installing.
            note(15,"Contrôle du démarrage de l’installateur local");
            const auto exe=path(dist,setupName);
            const auto scratch=path(lab,"temp");
            if (!plainPath(exe) || fileDigest(exe)!=setupExe || !QDir().mkpath(scratch) ||
                !run(exe,{"/VERIFY"},lab,false,0,scratch))
                return "L’installateur local est absent, différent ou n’a pas démarré.";
        }
        note(49,"Vérification du ZIP de transition");
        const auto extracted=migration?path(source,".update/new"):path(lab,"nouveau");
        if (!unpack(path(dist,archive),extracted,nextZip))
            return "Le ZIP de transition est absent ou son empreinte a changé.";
        InstallPackage pack;
        QString error;
        if (!inspectPackage(path(extracted,product),product,pack,error,true)) return error;
        if (pack.version!=QCoreApplication::applicationVersion()) return "Le ZIP correspond à une autre version.";
        if (migration) {
            // Run the actual 0.8.5 updater against a synthetic portable tree.
            note(76,"Application du ZIP par l’ancien moteur de mise à jour");
            const auto program=path(source,fileName);
            if (!QFile::copy(path(buildDir(),"clipsapp_legacy_trial.exe"),program) ||
                !run(program,{},source,true)) return "Le moteur portable n’a pas appliqué le ZIP local.";
        } else source=path(extracted,product);
        note(94,"Préparation de l’assistant");
        InstallPackage checked;
        if (!inspectPackage(source,product,checked,error) || checked.files!=pack.files)
            return "Les fichiers préparés ne correspondent pas au ZIP.";
        plan=install::prepare(*cfg,source,migration);
        return plan.problem;
    }
    bool isolated() const {
        return plan.paths.isTest() && plan.paths.testRoot==lab && containsPath(lab,source) &&
            plainPath(source) && install::testLocations(lab).has_value();
    }
    QString defer(const Notice& note) {
        if (!migration || !isolated()) return "Dossier temporaire invalide.";
        const auto script=path(lab,"scenario.json");
        const auto preview=path(lab,"choices.png");
        if (!plainPath(preview) || QFileInfo::exists(preview)) return "Le dossier d’essai contient déjà un aperçu.";
        const auto config=fileDigest(ConfigStore(plan.paths.config).filePath());
        const auto exe=path(source,fileName);
        const auto before=fileDigest(exe);
        const auto input=QByteArrayLiteral(R"({"action":"cancel"})");
        note(25,"Report de l’installation dans le profil temporaire");
        if (config.isEmpty() || before.isEmpty() || !put(script,input))
            return "Impossible de préparer le contrôle du report.";
        if (!run(exe,QStringList{"--setup-test-root",lab}+wizardArgs(),source,false,1))
            return "Le programme n’a pas reporté la migration.";
        note(77,"Vérification du profil et de la copie portable");
        const auto live=install::testLocations(lab);
        InstallPackage pack;
        QString error;
        if (!live || !live->isTest() || live->registered() || QFileInfo::exists(live->receipt()) ||
            QFileInfo::exists(live->launcher()) || fileDigest(ConfigStore(live->config).filePath())!=config ||
            fileDigest(exe)!=before || !inspectPackage(source,product,pack,error) ||
            fileDigest(witness)!=QCryptographicHash::hash("personal",QCryptographicHash::Sha256).toHex() ||
            !plainPath(script) || fileDigest(script)!=QCryptographicHash::hash(input,QCryptographicHash::Sha256).toHex() ||
            !QFile::remove(script)) return "Le report n’a pas conservé la copie portable et le profil d’essai.";
        // The isolated wizard creates an exclusive image on each run.
        if (!plainPath(preview) || !QFileInfo(preview).isFile() || !QFile::remove(preview))
            return "L’aperçu temporaire du report est indisponible.";
        deferred=true;
        return {};
    }
    QStringList wizardArgs() const {
        if (!migration) return {"--setup"};
        return deferred?QStringList{"--migrate-portable"}:QStringList{"--updated-from","0.8.5"};
    }
    QString apply(int choice,const install::Choices& choices,const Notice& note) const {
        if (!isolated()) return "Dossier temporaire invalide.";
        QJsonObject scenario{{"action","install"},{"login",choices.login},{"shortcut",choices.shortcut},
                             {"replay",choices.replay},{"updates",choices.updates},{"language",choices.language}};
        const auto destination=choice==0?plan.paths.defaultRoot():install::pickedRoot(plan.paths,folder(choice));
        if (choice) scenario.insert("folder",folder(choice));
        if (!put(path(lab,"scenario.json"),QJsonDocument(scenario).toJson())) return "Choix d’essai inaccessibles.";
        const QStringList isolated{"--setup-test-root",lab};
        const auto args=wizardArgs();
        note(18,"Installation dans le dossier temporaire");
        if (!run(path(source,fileName),isolated+args,source)) return "Le programme de test n’a pas terminé son installation.";
        note(58,"Contrôle des préférences et du dossier choisi");
        const auto live=install::testLocations(lab);
        if (!live || !live->isTest() || !live->sameRoot(destination) || !live->registered() ||
            QFileInfo::exists(live->launcher())!=choices.shortcut ||
            QSettings(live->login,QSettings::IniFormat).contains(product)!=choices.login)
            return "Les raccourcis ou le dossier du profil d’essai ne correspondent pas aux choix.";
        QString error; AppConfig config;
        if (!ConfigStore(live->config).load(config,error) || config.autoReplay!=choices.replay ||
            config.launchAtLogin!=choices.login || config.startMenuShortcut!=choices.shortcut ||
            config.updateMode()!=choices.updates || config.language!=choices.language)
            return "Les choix de l’assistant n’ont pas tous été repris.";
        note(76,"Vérification du premier démarrage");
        if (migration) {
            if (config.activeProfileId!=profileId || config.theme.accent!=plan.config.theme.accent ||
                config.libraryPath!=QFileInfo(witness).absolutePath()) return "La reprise du profil est incomplète.";
            if (!QFileInfo::exists(live->receipt()) || !QFileInfo::exists(path(source,fileName)))
                return "Le portable doit rester disponible jusqu’au premier démarrage.";
            if (!run(live->program(),isolated+QStringList{"--finish-test-migration"},live->root))
                return "Le contrôle du démarrage ou le retrait du portable a échoué.";
            if (QFileInfo::exists(path(source,fileName)) || QFileInfo::exists(live->receipt()) ||
                QFileInfo::exists(path(source,"runtime")) || QFileInfo::exists(path(source,".update")) ||
                fileDigest(witness)!=QCryptographicHash::hash("personal",QCryptographicHash::Sha256).toHex())
                return "Les fichiers laissés par la migration sont inattendus.";
        } else if (!install::probeStart(live->program(),error)) return error;
        note(94,"Vérification des fichiers installés");
        InstallPackage pack;
        if (!inspectPackage(live->root,product,pack,error,true) ||
            fileDigest(path(folder(1),"voisin.txt"))!=QCryptographicHash::hash("keep",QCryptographicHash::Sha256).toHex())
            return "Les fichiers installés ou le dossier voisin ont changé.";
        return {};
    }
};
}

class Trial final : public QQuickView {
    Q_OBJECT
    Q_PROPERTY(QVariantMap palette READ palette NOTIFY changed)
    Q_PROPERTY(int motion READ motion CONSTANT)
    Q_PROPERTY(QVariantMap setup READ setup NOTIFY changed)
    Q_PROPERTY(QString location READ location NOTIFY changed)
    Q_PROPERTY(QString locationError READ locationError CONSTANT)
    Q_PROPERTY(int phase READ phase CONSTANT)
    Q_PROPERTY(int stage READ stage NOTIFY changed)
    Q_PROPERTY(int progress READ progress NOTIFY changed)
    Q_PROPERTY(QString detail READ detail NOTIFY changed)
    Q_PROPERTY(bool migration READ migration NOTIFY changed)
    Q_PROPERTY(bool picking READ picking NOTIFY changed)
    Q_PROPERTY(int destination READ destination NOTIFY changed)
public:
    explicit Trial(bool check):m_check(check) {
        includeStudioCache();
        setTitle("Clipsapp · Essai isolé"); setIcon(appIcon());
        setFlags(Qt::Window|Qt::FramelessWindowHint|Qt::WindowSystemMenuHint|
            (check?Qt::Tool|Qt::WindowDoesNotAcceptFocus|Qt::WindowTransparentForInput:Qt::WindowFlags()));
        setColor(QColor("#0e1417"));
        setResizeMode(QQuickView::SizeRootObjectToView);
        const auto room=QGuiApplication::primaryScreen()->availableGeometry();
        QSize size(760,730);
        if (!check && (size.width()>room.width()-20 || size.height()>room.height()-20))
            size.scale(room.size()-QSize(20,20),Qt::KeepAspectRatio);
        resize(size);
        setPosition(check?QPoint(-28000,-28000):room.center()-QPoint(width()/2,height()/2));
        engine()->addImportPath(QDir::cleanPath(buildDir()+"/../../.tools/qml"));
        engine()->addImportPath("qrc:/");
        engine()->addImageProvider("art",new Art);
        rootContext()->setContextProperty("studio",this);
        rootContext()->setContextProperty("i18n",&UiLanguage::instance());
        connect(engine(),&QQmlEngine::warnings,this,[this](const QList<QQmlError>& issues) {
            for (const auto& issue:issues) qWarning().noquote()<<issue.toString();
            m_warnings=true;
        });
        connect(&m_task,&QFutureWatcher<QString>::finished,this,[this]{
            const auto outcome=m_task.result();
            m_detail=outcome;
            m_progress=100;
            if (!outcome.isEmpty()) m_stage=5;
            else if (m_stage==1) m_stage=2;
            else if (m_stage==6) m_stage=7;
            else m_stage=4;
            emit changed();
        });
        setSource(QUrl("qrc:/tests/Trial.qml"));
    }
    ~Trial() override {
        m_task.waitForFinished();
        setSource({});
    }
    QVariantMap palette() const {
        ThemeSettings theme;
        if (m_migration && m_stage!=0) theme.accent="#b293fa";
        return themeData(theme);
    }
    int motion() const { return 1; }
    int phase() const { return 0; }
    int stage() const { return m_stage; }
    int progress() const { return m_progress; }
    QString detail() const { return m_detail; }
    bool migration() const { return m_migration; }
    bool picking() const { return m_picking; }
    int destination() const { return m_choice; }
    QString locationError() const { return {}; }
    QString location() const { return display(m_choice); }
    Q_INVOKABLE QString display(int i) const {
        switch (i) {
        case 1:return "D:\\Applications\\Clipsapp";
        case 2:return "D:\\Logiciels\\Clipsapp perso";
        default:return "C:\\Users\\Essai\\AppData\\Local\\Programs\\Clipsapp";
        }
    }
    QVariantMap setup() const {
        const auto c=m_stage==2?m_case->plan.suggested:install::Choices{};
        return {{"name",appName()},{"version",QCoreApplication::applicationVersion()},
            {"defaultLocation",display(0)},{"migration",m_migration},{"existing",m_migration},
            {"reinstall",false},{"online",false},{"login",c.login},{"shortcut",c.shortcut},
            {"replay",c.replay},{"updates",c.updates},{"games",m_migration}};
    }
    Q_INVOKABLE void moveWindow() { if (!m_check) startSystemMove(); }
    Q_INVOKABLE void chooseLanguage(bool english) {
        UiLanguage::instance().select(english);
        engine()->retranslate();
    }
    Q_INVOKABLE void browse() { if (m_stage==2) { m_picking=true;emit changed(); } }
    Q_INVOKABLE void restoreLocation() { selectFolder(0); }
    Q_INVOKABLE void selectFolder(int n) {
        if (m_stage!=2 || n<0 || n>2) return;
        m_choice=n; m_picking=false; emit changed();
    }
    Q_INVOKABLE void start(bool fromPortable) {
        if (m_stage!=0 || m_task.isRunning()) return;
        m_case=std::make_unique<Exercise>(fromPortable);
        m_choice=0; m_migration=fromPortable;
        launch(1,[this](const Notice& note){ return m_case->prepare(note); });
    }
    Q_INVOKABLE void submit(bool login,bool shortcut,const QString& replay,const QString& updates) {
        if (m_stage!=2 || m_picking || m_task.isRunning()) return;
        const install::Choices choices{login,shortcut,replay,updates,englishUi()?"en":"fr"};
        launch(3,[this,choices](const Notice& note){ return m_case->apply(m_choice,choices,note); });
    }
    Q_INVOKABLE void resume() {
        if (m_stage!=7 || m_task.isRunning()) return;
        m_choice=0; m_stage=2; emit changed();
    }
    Q_INVOKABLE void finish(bool) {
        if (m_picking) { selectFolder(m_choice); return; }
        if (m_task.isRunning() || m_stage==1 || m_stage==3 || m_stage==6) return;
        if (m_stage==2 && m_migration) {
            launch(6,[this](const Notice& note){ return m_case->defer(note); });
            return;
        }
        if (!m_stage) { close();return; }
        m_stage=0; m_progress=0; m_detail.clear(); m_choice=0; emit changed();
        m_case.reset();
    }
    int verify();
signals:
    void changed();
protected:
    void closeEvent(QCloseEvent* event) override {
        if (m_task.isRunning()) event->ignore(); else event->accept();
    }
private:
    void launch(int stage,std::function<QString(const Notice&)> work) {
        m_stage=stage; m_progress=2; m_detail="Préparation de l’essai"; emit changed();
        m_task.setFuture(QtConcurrent::run([this,stage,work]{
            return work([this,stage](int n,QString text){
                QMetaObject::invokeMethod(this,[this,n,text,stage]{
                    if (m_stage==stage) {m_progress=n; m_detail=text; emit changed();}
                },Qt::QueuedConnection);
            });
        }));
    }
    std::unique_ptr<Exercise> m_case;
    QFutureWatcher<QString> m_task;
    QString m_detail;
    bool m_check=false,m_warnings=false,m_picking=false,m_migration=false;
    int m_stage=0,m_choice=0,m_progress=0;
};

static QQuickItem* visual(QQuickItem* root,const QString& id) {
    if (!root || !root->isVisible() || !root->isEnabled()) return nullptr;
    if (root->objectName()==id) return root;
    for (auto* child:root->childItems()) if (auto* found=visual(child,id)) return found;
    return nullptr;
}
int Trial::verify() {
    const auto out=path(buildDir(),"ui-previews");
    if (!m_check || !plainPath(out) || !QDir().mkpath(out)) return 8;
    QFile log(path(out,"essai.txt"));
    if (!plainPath(log.fileName()) || !log.open(QIODevice::WriteOnly|QIODevice::Truncate)) return 9;
    const auto record=[&](QString text){log.write(text.toUtf8()+"\n");log.flush();};
    const auto click=[&](QString id){
        auto* button=visual(rootObject(),id);
        if (!button) { record("Introuvable "+id);return false; }
        QTest::mouseClick(this,Qt::LeftButton,Qt::NoModifier,button->mapToScene(button->boundingRect().center()).toPoint());
        QTest::qWait(160);
        return true;
    };
    const auto picture=[&](QString name) {
        QTest::qWait(320);
        const auto file=path(out,"essai-"+name+".png");
        return plainPath(file) && grabWindow().save(file);
    };
    const auto wait=[&](int stage) {
        const auto done=QTest::qWaitFor([&]{return m_stage==stage || m_stage==5;},150000);
        record("Étape "+QString::number(m_stage)+" "+m_detail);
        if (m_stage==5) picture("erreur");
        return done && m_stage==stage;
    };
    if (status()!=Ready || !picture("accueil")) return 10;
    for (const int which:{1,2,3}) {
        if (!click(which==2?"newInstall":"fromPortable") || !wait(2)) return 11;
        const auto folder=m_case->work.path();
        if (which==1) {
            if (!picture("portable") || !click("setupLogin") || !click("cancelSetup") ||
                !wait(7) || !picture("report") || !click("resume") || m_stage!=2 ||
                m_case->work.path()!=folder) return 12;
            record("Report confirmé, reprise sur le même profil");
        }
        if (!click(which==2?"setupEnglish":"setupFrench") || englishUi()!=(which==2)) return 18;
        if (which==3) {
            if (!click("setupBrowse") || !m_picking || !click("folder-2") || m_choice!=2 ||
                !click("setupDefault") || m_choice!=0 || !click("setupShortcut") ||
                !click("setupGames") || !click("update-manual") || !picture("jeux")) return 13;
        } else {
            if (!click("setupFolderIcon") || !m_picking || !picture("dossier") ||
                !click(which==1?"folder-1":"folder-2") || m_choice!=which ||
                !click("setupReplay") || !click("setupLogin") || !click("update-auto") ||
                !picture(which==1?"choix":"neuve")) return 13;
        }
        auto* panel=visual(rootObject(),"setupPanel");
        if (!panel || panel->property("login").toBool()!=(which!=3) ||
            panel->property("shortcut").toBool()!=(which!=3) ||
            panel->property("replay").toString()!=(which==3?"games":"launch") ||
            panel->property("updates").toString()!=(which==3?"manual":"auto")) return 17;
        const auto last=which==3?"defaut":which==1?"migration":"installation";
        if (!click("confirmSetup") || !wait(4) || !picture(last)) return 14;
        if (!click("again") || m_stage!=0 || QFileInfo::exists(folder)) return 15;
        if (which==3) record("Dossier par défaut, jeux choisis et mode manuel confirmés");
        else record(which==1?"Migration terminée et retirée":"Installation terminée et retirée");
    }
    record(m_warnings?"Avertissement QML":"OK");
    return m_warnings?16:0;
}

int main(int argc,char** argv) {
    qputenv("QML_DISABLE_DISK_CACHE","1");
    qputenv("QSG_RHI_DISABLE_SHADER_DISK_CACHE","1");
    QApplication app(argc,argv);
    app.setApplicationName("Essai local de Clipsapp");
    app.setApplicationVersion(CLIPSAPP_VERSION);
    app.setStyle("Fusion");
    const auto check=app.arguments().contains("--check");
    Trial window(check);
    if (window.status()!=QQuickView::Ready) return 7;
    window.show();
    return check?window.verify():app.exec();
}

#include "setup_trial.moc"
