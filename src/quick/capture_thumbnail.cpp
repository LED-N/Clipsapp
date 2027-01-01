#include "capture_thumbnail.h"
#include <QPainter>
#include <QQuickWindow>
#include <QtConcurrent/QtConcurrentRun>
#ifdef Q_OS_WIN
#include "platform/windows_video.h"
#include "platform/windows_audio.h"
#include <windows.h>
#include <dwmapi.h>
#endif

namespace clipsapp::quick {
CaptureThumbnail::CaptureThumbnail(QQuickItem* parent) : QQuickPaintedItem(parent) {
    m_tick.setInterval(1100);
    connect(&m_tick,&QTimer::timeout,this,&CaptureThumbnail::refresh);
    connect(this,&QQuickItem::visibleChanged,this,&CaptureThumbnail::refresh);
    connect(this,&QQuickItem::windowChanged,this,[this] {
        reset();
        refresh();
    });
    connect(&m_read,&QFutureWatcher<QImage>::finished,this,[this] {
        auto result=m_read.future();
        auto image=result.takeResult();
        const auto serial=std::exchange(m_pending,0);
        if (!m_tick.isActive()) return;
        if (serial!=m_serial) { refresh(); return; }
        if (m_image!=image) { m_image=std::move(image); update(); }
        showPreview(!m_image.isNull());
    });
}
CaptureThumbnail::~CaptureThumbnail() { reset(); }
void CaptureThumbnail::showPreview(bool ready) {
    if (m_ready==ready) return;
    m_ready=ready;
    emit readyChanged();
}
void CaptureThumbnail::reset() {
    ++m_serial;
    m_tick.stop();
    disconnect(m_layout);
#ifdef Q_OS_WIN
    if (m_thumbnail) DwmUnregisterThumbnail(m_thumbnail);
#endif
    m_thumbnail=m_source=nullptr;
    m_last=m_clip={};
    if (!m_image.isNull()) { m_image={}; update(); }
    showPreview(false);
}
void CaptureThumbnail::setTarget(const QString& target) {
    if (m_target==target) return;
    reset();
    m_target=target;
    emit targetChanged();
    refresh();
}
void CaptureThumbnail::paint(QPainter* painter) {
    if (m_image.isNull()) return;
    QRectF dest(QPointF(),QSizeF(m_image.size()).scaled(size(),Qt::KeepAspectRatio));
    dest.moveCenter(boundingRect().center());
    painter->drawImage(dest,m_image);
}
void CaptureThumbnail::refresh() {
#ifdef Q_OS_WIN
    if (m_target.isEmpty() || !window() || !isVisible()) { reset(); return; }
    if (!m_tick.isActive()) m_tick.start();
    if (m_target.startsWith("screen:")) {
        if (m_pending) return;
        m_pending=m_serial;
        m_read.setFuture(QtConcurrent::run([id=m_target] { return sourceThumbnail(id); }));
        return;
    }
    if (!m_target.startsWith("window:")) return;
    if (m_thumbnail && !IsWindow(static_cast<HWND>(m_source))) { reset(); m_tick.start(); }
    if (!m_thumbnail) {
        HWND source=nullptr;
        try { source=reinterpret_cast<HWND>(quintptr(windowsVideoOptions(m_target).mid(5).toULongLong())); }
        catch (const std::exception&) { return; }
        const auto host=reinterpret_cast<HWND>(window()->winId());
        if (!source || host==source || FAILED(DwmRegisterThumbnail(host,source,&m_thumbnail))) return;
        m_source=source;
        m_layout=connect(window(),&QQuickWindow::afterAnimating,this,&CaptureThumbnail::place);
    }
    SIZE size{};
    if (FAILED(DwmQueryThumbnailSourceSize(m_thumbnail,&size)) || size.cx<=0 || size.cy<=0) {
        reset(); m_tick.start(); return;
    }
    m_size=QSize(size.cx,size.cy);
    place();
#endif
}
void CaptureThumbnail::place() {
#ifdef Q_OS_WIN
    if (!m_thumbnail || m_size.isEmpty() || !window()) return;
    const auto ratio=window()->devicePixelRatio();
    const auto pixels=[ratio](QQuickItem* item) {
        const auto rect=item->mapRectToScene(item->boundingRect());
        return QRectF(rect.topLeft()*ratio,rect.size()*ratio).toRect();
    };
    const auto box=pixels(this);
    QRect dest(QPoint(),m_size.scaled(box.size(),Qt::KeepAspectRatio));
    dest.moveCenter(box.center());
    auto clip=dest;
    for (auto* parent=parentItem();parent;parent=parent->parentItem())
        if (parent->clip()) clip=clip.intersected(pixels(parent));
    if (dest==m_last && clip==m_clip) return;
    m_last=dest; m_clip=clip;
    DWM_THUMBNAIL_PROPERTIES props{};
    props.dwFlags=DWM_TNP_VISIBLE;
    props.fVisible=!clip.isEmpty();
    if (props.fVisible) {
        props.dwFlags|=DWM_TNP_RECTDESTINATION|DWM_TNP_RECTSOURCE;
        props.rcDestination={clip.left(),clip.top(),clip.right()+1,clip.bottom()+1};
        const auto x=[&](int n){ return MulDiv(n-dest.x(),m_size.width(),dest.width()); };
        const auto y=[&](int n){ return MulDiv(n-dest.y(),m_size.height(),dest.height()); };
        props.rcSource={x(clip.left()),y(clip.top()),x(clip.right()+1),y(clip.bottom()+1)};
    }
    showPreview(SUCCEEDED(DwmUpdateThumbnailProperties(m_thumbnail,&props)) && props.fVisible);
#endif
}
}
