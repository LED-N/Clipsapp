#include "update_exit.h"
#include "core/i18n.h"
#include "studio.h"
#include "core/variant.h"
#include <QEventLoop>
#include <QGuiApplication>
#include <QQuickItem>
#include <QScreen>

namespace clipsapp::quick {
bool awaitAutomaticUpdate(Studio& owner,bool pending) {
    using State=UpdateService::State;
    auto* service=owner.updates();
    if (!service || !owner.distribution()["automatic"].toBool() ||
        owner.capture()["busy"].toBool() || qGuiApp->isSavingSession() ||
        QCoreApplication::closingDown()) return false;
    const auto state=service->state();
    if (state==State::Ready) return true;
    if (state!=State::Downloading && state!=State::Unpacking &&
        !(pending && state==State::Available)) return false;

    // Replay may run for an entire session. Once shutdown has drained every
    // capture and file writer, offer a short, cancellable window for the
    // queued transfer. No extra scene, timer or application remains at idle.
    QQuickView panel(owner.engine(),nullptr);
    panel.setObjectName("updateAtExit");
    panel.setTitle(appName()+trText(" · Mise à jour"));
    panel.setIcon(owner.icon());
    panel.setColor(owner.color());
    const bool test=owner.flags().testFlag(Qt::WindowDoesNotAcceptFocus);
    panel.setFlags(Qt::Window|Qt::FramelessWindowHint|Qt::WindowSystemMenuHint|
                   (test?(Qt::Tool|Qt::WindowDoesNotAcceptFocus|Qt::WindowTransparentForInput):Qt::WindowFlags()));
    panel.setResizeMode(QQuickView::SizeViewToRootObject);
    panel.setSource(QUrl("qrc:/Studio/UpdateExit.qml"));
    if (panel.status()!=QQuickView::Ready || !panel.rootObject()) return false;
    if (test) panel.setPosition(-28000,-28000);
    else if (auto* screen=owner.screen()) {
        panel.setScreen(screen);
        panel.setPosition(screen->availableGeometry().center()-QPoint(panel.width()/2,panel.height()/2));
    }
    // A modal event loop is local to this shutdown step. The main window
    // has already stopped accepting work. Keep network and input responsive.
    QEventLoop loop;
    QObject::connect(&panel,&QWindow::visibleChanged,&loop,[&](bool shown){
        if (shown) return;
        // A queued local reply can finish in this same event dispatch.
        // Abort it before returning control to the dispatcher.
        if (service->busy()) service->cancel();
        loop.quit();
    });
    QObject::connect(service,&UpdateService::changed,&loop,[&]{if (!service->busy()) loop.quit();});
    QTimer::singleShot(180000,&loop,&QEventLoop::quit);
    panel.show();
    if (state==State::Available) QTimer::singleShot(0,&loop,[&]{
        if (panel.isVisible() && service->state()==State::Available) service->download();
        if (!service->busy()) loop.quit();
    });
    if (panel.isVisible() && (service->busy() || service->state()==State::Available)) loop.exec();
    const bool ready=panel.isVisible() && service->state()==State::Ready;
    panel.hide();
    if (service->busy()) service->cancel();
    return ready;
}
}
