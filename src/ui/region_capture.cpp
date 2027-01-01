#include "region_capture.h"
#include "image_tools.h"
#include <QPainter>
#include <QScreen>
#include <QMouseEvent>
#include <QGuiApplication>
#include <algorithm>
namespace clipsapp {
RegionCapture::RegionCapture(QImage frozen, QScreen* screen)
    : QDialog(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint),
      m_frame(std::move(frozen)) {
    setObjectName("region-overlay");
    setAttribute(Qt::WA_DeleteOnClose);
    setAttribute(Qt::WA_QuitOnClose,false);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setCursor(Qt::CrossCursor); setScreen(screen);
    setGeometry(screen->geometry());
    m_frame.setDevicePixelRatio(1);
    connect(screen,&QScreen::geometryChanged,this,&QDialog::reject);
    connect(qApp,&QGuiApplication::screenRemoved,this,[this,screen](QScreen* removed){ if (removed==screen) reject(); });
}
QRect RegionCapture::nativeRect(const QRectF& rect, QSize logical, QSize native) {
    return selectionPixels(rect,logical,native);
}
bool RegionCapture::event(QEvent* e) {
    if (e->type()==QEvent::WindowDeactivate && isVisible()) { reject(); return true; }
    return QDialog::event(e);
}
void RegionCapture::mousePressEvent(QMouseEvent* e) {
    if (e->button()==Qt::RightButton) { reject(); return; }
    if (e->button()!=Qt::LeftButton) return;
    m_anchor=m_end=e->position(); m_drag=true; update();
}
void RegionCapture::mouseMoveEvent(QMouseEvent* e) {
    if (m_drag) { m_end=e->position(); update(); }
}
void RegionCapture::mouseReleaseEvent(QMouseEvent* e) {
    if (!m_drag || e->button()!=Qt::LeftButton) return;
    m_drag=false;
    const QRect target=nativeRect(QRectF(m_anchor,e->position()),size(),m_frame.size());
    if (target.isEmpty()) { update(); return; }
    const QImage crop=m_frame.copy(target);
    accept();
    emit selected(crop);
}
void RegionCapture::paintEvent(QPaintEvent*) {
    QPainter p(this); p.drawImage(rect(),m_frame);
    const auto area=QRectF(m_anchor,m_end).normalized().intersected(rect());
    p.save();
    if (m_drag) p.setClipRegion(QRegion(rect()).subtracted(QRegion(area.toAlignedRect())));
    p.fillRect(rect(), QColor(9,14,24,142)); p.restore();
    QString hint=QStringLiteral("Faites glisser pour capturer une zone    ·    Échap ou clic droit pour annuler");
    if (m_drag) {
        const auto native=nativeRect(area,size(),m_frame.size());
        hint=QStringLiteral("%1 × %2 px    ·    Relâchez pour capturer    ·    Échap pour annuler").arg(native.width()).arg(native.height());
        p.setPen(QPen(Qt::black,3)); p.drawRect(area);
        p.setPen(QPen(QColor("#73F1CA"),1.5)); p.drawRect(area);
    }
    p.setRenderHint(QPainter::Antialiasing);
    QFont f("Segoe UI"); f.setPixelSize(15); f.setWeight(QFont::DemiBold); p.setFont(f);
    const int w=std::min(width()-12,p.fontMetrics().horizontalAdvance(hint)+44);
    const QRect help((width()-w)/2, m_drag && area.top()<88 ? height()-68 : 24,w,44);
    p.setPen(QColor(255,255,255,65)); p.setBrush(QColor(17,21,30,243)); p.drawRoundedRect(help,10,10);
    p.setPen(Qt::white); p.drawText(help,Qt::AlignCenter,hint);
}
}
