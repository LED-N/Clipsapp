#include "studio.h"
#include "core/variant.h"
#include <QFileInfo>
#include <QQuickItem>
#include <QScreen>

namespace clipsapp::quick {
void Studio::message(const QString& title,const QString& detail,const QString& icon,
                     const QString& action,std::function<void()> callback,bool sample) {
    const auto& config=sample?m_config:m_saved;
    if (!config.clipSavedNotification || m_stopping) return;
    if (m_isolated || (!sample && isActive() && visibility()!=Minimized && visibility()!=FullScreen)) {
        toast(title,detail,icon,action,std::move(callback)); return;
    }
    const auto body=icon=="camera"?QFileInfo(detail).fileName():detail;
    if (!config.studioNotification && m_tray && QSystemTrayIcon::isSystemTrayAvailable()) {
        m_trayTimeout.start(8000);
        refreshTray();
        m_tray->showMessage(title,body,QSystemTrayIcon::NoIcon,3000);
        return;
    }
    // A non-activating tool window exists only during this particular alert.
    // It has no capture hook, input surface, polling timer or persistent layer.
    dismissAlert();
    auto* overlay=new QQuickView(engine(),nullptr);
    m_alert=overlay;
    overlay->setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
                      Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput | Qt::NoDropShadowWindowHint);
    overlay->setColor(Qt::transparent);
    auto* output=sample?screen():QGuiApplication::primaryScreen();
#ifdef Q_OS_WIN
    if (!sample) {
        const auto id=config.activeProfile()->video.targetId;
        if (id.startsWith("screen:")) for (auto* monitor:QGuiApplication::screens())
            if (id.contains(monitor->name(),Qt::CaseInsensitive)) { output=monitor; break; }
    }
#endif
    if (output) overlay->setScreen(output);
    overlay->setResizeMode(QQuickView::SizeRootObjectToView);
    overlay->setSource(QUrl("qrc:/Studio/Alert.qml"));
    auto* root=overlay->rootObject();
    if (!root || !output) { dismissAlert(); return; }
    root->setProperty("heading",title);
    root->setProperty("body",body);
    root->setProperty("glyph",icon=="warn"?"warn":"logo");
    const auto area=output->availableGeometry();
    overlay->setPosition(area.right()-overlay->width()-19,area.bottom()-overlay->height()-19);
    overlay->show();
    QTimer::singleShot(3280,overlay,[this,overlay]{if (m_alert==overlay) dismissAlert();});
}
void Studio::dismissAlert() {
    if (!m_alert) return;
    auto* old=m_alert.data();
    m_alert.clear();
    old->hide();
    old->deleteLater();
}
}
