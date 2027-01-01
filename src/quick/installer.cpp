#include "installer.h"
#include "core/i18n.h"
#include "studio.h"
#include "core/variant.h"
#include "ui/theme.h"
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QScopedValueRollback>
#include <QJsonDocument>
#include <QMouseEvent>
#include <QProcess>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QScreen>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

void includeStudioCache();
namespace clipsapp::quick {
SetupWizard::SetupWizard(install::Plan plan,QString previousVersion,bool channel)
    : m_plan(std::move(plan)),m_previous(std::move(previousVersion)),m_channel(channel) {
    includeStudioCache();
    auto& language=UiLanguage::instance();
    language.select(true);
    rootContext()->setContextProperty("i18n",&language);
    setTitle(trText("Installation de %1").arg(appName()));
    setIcon(appIcon());
    setColor(themeFromSettings(m_plan.config.theme).background);
    const auto test=m_plan.paths.isTest();
    setFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowSystemMenuHint |
             (test ? Qt::Tool | Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput : Qt::WindowFlags()));
    setResizeMode(QQuickView::SizeRootObjectToView);
    const auto* screen=QGuiApplication::primaryScreen();
    const auto room=screen?screen->availableGeometry():QRect(0,0,1280,720);
    auto size=QSize(760,690);
    if (!test && (size.width()>room.width()-20 || size.height()>room.height()-20))
        size.scale(room.size()-QSize(20,20),Qt::KeepAspectRatio);
    resize(size);
    setPosition(test?QPoint(-28000,-28000):room.center()-QPoint(width()/2,height()/2));
    const auto runtime=QDir(QCoreApplication::applicationDirPath()).filePath("runtime/qml");
    if (QDir(runtime).exists()) engine()->addImportPath(runtime);
    engine()->addImageProvider("art",new Art);
    rootContext()->setContextProperty("studio",this);
    if (!m_plan.problem.isEmpty()) {m_phase=3;m_detail=trText(m_plan.problem);}
    else m_locationError=install::destinationError(m_plan);
    connect(&m_task,&QFutureWatcher<install::Result>::finished,this,[this] {
        const auto result=m_task.result();
        m_phase=result.ok?2:3;
        m_detail=result.error;
        emit changed();
        if (m_plan.paths.isTest()) QTimer::singleShot(460,this,[this] {
            if (!saveView("result")) m_failed=true;
            finish();
        });
    });
}

QVariantMap SetupWizard::palette() const { return themeData(m_plan.config.theme); }
int SetupWizard::motion() const {
    if (m_plan.config.motion) return m_plan.config.motion;
#ifdef Q_OS_WIN
    BOOL active=TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&active,0) && !active) return 3;
#endif
    return 1;
}
QVariantMap SetupWizard::setup() const {
    const auto& c=m_plan.suggested;
    const auto& p=m_plan.paths;
    return {{"name",appName()},{"version",QCoreApplication::applicationVersion()},
            {"defaultLocation",QDir::toNativeSeparators(p.defaultRoot())},{"migration",m_plan.migration},
            {"reinstall",m_plan.reinstall},{"existing",m_plan.existing},{"online",m_channel},
            {"login",c.login},{"shortcut",c.shortcut},{"replay",c.replay},{"updates",c.updates},
            {"games",!m_plan.config.replayGames.isEmpty()}};
}
void SetupWizard::chooseLanguage(bool english) {
    if (m_phase==1 || m_browsing) return;
    m_languageChosen=true;
    UiLanguage::instance().select(english);
    engine()->retranslate();
    setTitle(trText("Installation de %1").arg(appName()));
    if (m_phase==0) {
        const auto problem=install::destinationError(m_plan);
        if (m_locationError!=problem) { m_locationError=problem; emit locationChanged(); }
    } else if (!m_plan.problem.isEmpty()) {
        m_detail=trText(m_plan.problem);
        emit changed();
    }
}
QString SetupWizard::location() const { return QDir::toNativeSeparators(m_plan.paths.root); }
void SetupWizard::setLocation(const QString& path) {
    m_plan.paths.root=path;
    m_locationError=install::destinationError(m_plan);
    emit locationChanged();
}
void SetupWizard::restoreLocation() {
    if (m_phase==0 && !m_browsing && !m_plan.reinstall) setLocation(m_plan.paths.defaultRoot());
}
void SetupWizard::browse() {
    if (m_phase!=0 || m_browsing || m_plan.reinstall) return;
    QScopedValueRollback<bool> picking(m_browsing,true);
    QString folder;
    if (m_plan.paths.isTest()) {
        // Only the OS picker result is substituted in the isolated tests.
        folder=m_testPick;
        m_testPick.clear();
    } else {
        // Start in the closest existing parent. Opening or dismissing the
        // picker should never create the proposed installation directory.
        auto start=m_locationError.isEmpty()?m_plan.paths.root:m_plan.paths.defaultRoot();
        while (!QFileInfo(start).isDir()) {
            const auto up=QFileInfo(start).absolutePath();
            if (start==up) { start=QDir::homePath(); break; }
            start=up;
        }
        QFileDialog dialog(nullptr,trText("Choisir le dossier de ")+appName(),start);
        dialog.setFileMode(QFileDialog::Directory);
        dialog.setOptions(QFileDialog::ShowDirsOnly|QFileDialog::DontResolveSymlinks);
        dialog.setWindowModality(Qt::ApplicationModal);
        dialog.winId();
        if (auto* handle=dialog.windowHandle()) handle->setTransientParent(this);
        if (dialog.exec()==QDialog::Accepted) folder=dialog.selectedFiles().value(0);
    }
    if (!folder.isEmpty()) setLocation(install::pickedRoot(m_plan.paths,folder));
}
void SetupWizard::submit(bool login,bool shortcut,const QString& replay,const QString& updates) {
    if (!m_languageChosen || m_phase!=0 || m_browsing || m_task.isRunning() || !m_plan.problem.isEmpty()) return;
    // A folder can change while the native picker or the wizard is open.
    const auto error=install::destinationError(m_plan);
    if (m_locationError!=error) {m_locationError=error;emit locationChanged();}
    if (!error.isEmpty()) return;
    if (!m_plan.existing) m_plan.config=AppConfig::defaults();
    const install::Choices choices{login,shortcut,replay,updates,englishUi()?"en":"fr"};
    m_phase=1; m_detail=trText("Préparation des fichiers"); emit changed();
    // Closing this view is disabled until commit returns, including during
    // rollback. The worker never touches a GUI object directly.
    m_task.setFuture(QtConcurrent::run([this,plan=m_plan,choices]{
        const auto progress=[this](int value,const QString& message) {
            QMetaObject::invokeMethod(this,[this,value,message] {
                if (m_phase!=1) return;
                m_progress=value; m_detail=message; emit changed();
            },Qt::QueuedConnection);
        };
        return install::commit(plan,choices,install::probeStart,progress);
    }));
}
void SetupWizard::closeEvent(QCloseEvent* event) {
    event->ignore();
    finish();
}
void SetupWizard::finish(bool open) {
    if (m_phase==1 || m_browsing) return;
    if (open && m_phase==2 && !m_plan.paths.isTest()) {
        QStringList args;
        if (m_plan.migration && !m_previous.isEmpty()) args << "--updated-from" << m_previous;
        if (!QProcess::startDetached(m_plan.paths.program(),args,m_plan.paths.root)) {
            m_detail=trText("Installation terminée. Ouvrez l’application depuis son dossier pour terminer la vérification.");
            emit changed();
            return;
        }
    }
    emit completed(m_failed || m_phase==3?Error:m_phase==2?Success:Declined);
}

bool SetupWizard::saveView(const QString& name) {
    if (!m_plan.paths.isTest()) return false;
    const auto path=QDir(m_plan.paths.testRoot).filePath(name+".png");
    const auto image=grabWindow();
    return !image.isNull() && plainPath(path) && !QFile::exists(path) && image.save(path);
}
namespace {
// Inspect the visual tree, including items created by a Repeater.
QQuickItem* control(QQuickItem* item,const QString& id) {
    if (!item || !item->isEnabled() || !item->isVisible()) return nullptr;
    if (item->objectName()==id) return item;
    for (auto* child:item->childItems()) if (auto* found=control(child,id)) return found;
    return nullptr;
}
bool clickTestControl(SetupWizard* window,const QString& id) {
    auto* button=control(window->rootObject(),id);
    if (!button || button->width()<=0 || button->height()<=0) return false;
    const auto p=button->mapToScene(button->boundingRect().center());
    if (!window->rootObject()->contains(p)) return false;
    // Deliver to this off-desktop Qt window only. No global pointer input.
    for (auto event:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
        QMouseEvent click(event,p,window->mapToGlobal(p),Qt::LeftButton,
                          event==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
        // Qt Quick can leave the window event unaccepted after dispatch
        // to an item. Verify the resulting state / completed signal instead.
        QCoreApplication::sendEvent(window,&click);
    }
    return true;
}
}
void SetupWizard::runIsolated() {
    // Only the isolated test root has a driver. There is deliberately no
    // unattended install flag for the account running the normal setup.
    const auto fail=[this]{ m_failed=true; finish(); };
    if (!saveView("choices") || m_phase!=0) { fail(); return; }
    const auto path=QDir(m_plan.paths.testRoot).filePath("scenario.json");
    QFile input(path);
    if (!plainPath(path) || !input.open(QIODevice::ReadOnly) || input.size()>4096) { fail(); return; }
    const auto data=QJsonDocument::fromJson(input.readAll()).object();
    const auto language=data.value("language").toString("en");
    if (!englishUi() || (language!="en" && language!="fr") ||
        !clickTestControl(this,language=="en"?"setupEnglish":"setupFrench") ||
        !m_languageChosen || englishUi()!=(language=="en")) { fail(); return; }
    if (data.contains("folder")) {
        const auto button=data.value("via").toString("setupFolderIcon");
        m_testPick=data.value("folder").toString();
        if ((button!="setupFolderIcon" && button!="setupFolderPath" && button!="setupBrowse") ||
            !clickTestControl(this,button) || !m_testPick.isEmpty() ||
            (data.value("reset").toBool() && !clickTestControl(this,"setupDefault"))) {
            fail(); return;
        }
    }
    if (data.value("action")=="cancel") {
        if (!clickTestControl(this,"cancelSetup")) { fail(); return; }
        QTimer::singleShot(1400,this,[this]{m_failed=true;finish();});
        return;
    }
    if (data.value("action")!="install") { fail(); return; }
    auto* panel=rootObject()->findChild<QQuickItem*>("setupPanel");
    if (!panel) { fail(); return; }
    for (const auto* key:{"login","shortcut","replay","updates"}) {
        const auto choice=data.value(QLatin1String(key));
        const auto value=choice.toVariant(),before=panel->property(key);
        if (choice.isUndefined() || before==value) continue;
        const auto field=QLatin1String(key);
        QString id;
        if (field=="login") id="setupLogin";
        if (field=="shortcut") id="setupShortcut";
        if (field=="replay") id=(value=="games" || (value=="off" && before=="games"))?"setupGames":"setupReplay";
        if (field=="updates") id="update-"+value.toString();
        if (id.isEmpty() || !clickTestControl(this,id) || panel->property(key)!=value) {
            qWarning()<<"Choix de test inaccessible"<<id;
            fail(); return;
        }
    }
    QTimer::singleShot(360,this,[this] {
        if (!saveView("selection") || !clickTestControl(this,"confirmSetup") || m_phase!=1) {
            m_failed=true; finish();
        }
    });
}
int SetupWizard::run() {
    if (m_plan.paths.isTest()) connect(engine(),&QQmlEngine::warnings,this,[this](const QList<QQmlError>& issues) {
        for (const auto& issue:issues) qWarning().noquote()<<issue.toString();
        m_failed=true;
    });
    setSource(QUrl("qrc:/Studio/Setup.qml"));
    if (status()!=QQuickView::Ready || !rootObject()) return Error;
    int code=Error;
    QEventLoop loop;
    connect(this,&SetupWizard::completed,&loop,[&](int result){code=result;loop.quit();});
    show();
    if (m_plan.paths.isTest()) QTimer::singleShot(520,this,&SetupWizard::runIsolated);
    loop.exec();
    if (m_task.isRunning()) m_task.waitForFinished();
    hide();
    setSource({});
    return code;
}
}
