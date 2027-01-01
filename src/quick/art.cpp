#include "art.h"
#include "shelf.h"
#include "ui/theme.h"
#include <cmath>
#include <QImageReader>
#include <QUrl>
#include <QPainter>
#include <QPainterPath>

namespace clipsapp::quick {
namespace {
QColor colorAt(const QStringList& parts, int i) { return QColor("#" + parts.value(i)); }
QImage landscape(const QStringList& parts, QSize size) {
    const auto back = colorAt(parts,2), accent = colorAt(parts,3), end = colorAt(parts,4), ink = colorAt(parts,5);
    const int style = parts.value(1).toInt();
    const bool mini = size.width() <= 400;
    QImage image(size,QImage::Format_RGB32);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(size.width()/1600.,size.height()/1000.);
    const auto gradient = [](int top, int bottom, QColor a, QColor b) {
        QLinearGradient g(0,top,0,bottom); g.setColorAt(0,a); g.setColorAt(1,b); return g;
    };
    QLinearGradient base;
    const auto radians = parts.value(6).toInt() * 3.14159265358979 / 180.;
    const QPointF direction(std::cos(radians),std::sin(radians));
    const auto v = direction * (800 * std::abs(direction.x()) + 500 * std::abs(direction.y()));
    base.setStart(QPointF(800,500) - v); base.setFinalStop(QPointF(800,500) + v);
    base.setColorAt(0,back); base.setColorAt(1,end);
    p.fillRect(0,0,1600,1000,base);
    auto haze = [&](int x, int y, int r, QColor col, double a) {
        QRadialGradient g(x,y,r); col.setAlphaF(a); g.setColorAt(0,col); col.setAlpha(0); g.setColorAt(1,col);
        p.fillRect(x-r,y-r,2*r,2*r,g);
    };
    if (style == 1) {
        haze(260,30,820,accent,mini?.63:.22);
        haze(1460,145,780,ink,mini?.48:.19);
        haze(800,865,600,accent,mini?.31:.09);
        p.setOpacity(mini?.46:.125);
        QLinearGradient band(390,190,1440,60);
        auto fade = accent; fade.setAlpha(0);
        band.setColorAt(0,fade); band.setColorAt(.33,accent); band.setColorAt(.67,ink); fade.setAlpha(21); band.setColorAt(1,fade);
        QPainterPath swash({225,-92}); swash.quadTo(669,524,1041,112); swash.quadTo(1321,-137,1640,292);
        swash.lineTo(1640,5); swash.lineTo(1685,-100); swash.closeSubpath(); p.fillPath(swash,band);
        p.setPen(QPen(band,mini ? 4. : 1.04));
        for (int i=0;i<16;++i) {
            const double u=i*8;
            QPainterPath line({-30,176+u}); line.cubicTo(515,-360+u*1.6,694,605-u*1.48,1120,100-u*.63);
            line.quadTo(1390,-81+u,1660,288+u); p.drawPath(line);
        }
        p.setPen(QPen(band,1.4));
        for (int i=0;i<9;++i) {
            QPainterPath line({230,1050}); line.cubicTo(690,540+i*15,1230,1270-i*13,1650,630+i*14); p.drawPath(line);
        }
    } else if (style == 2) {
        haze(1150,5,670,accent,mini?.43:.19); haze(590,965,630,ink,mini?.37:.065);
        quint64 seed = 147;
        const auto rng = [&] { seed = seed*16807 % 2147483647; return seed/2147483647.; };
        for (int i=0;i<(mini ? 54 : 186);++i) {
            const auto x=1600*rng(), y=(mini?620:960)*rng(), radius=.5+rng()*.92, r=radius*(mini?7:1);
            p.setPen(Qt::NoPen); p.setBrush(tk::mix(back,ink,(mini?.42:.15)+rng()*.46)); p.drawEllipse(QPointF(x,y),r,r);
            if (radius>1.31 && !mini) {
                auto c=ink; c.setAlpha(71); p.setPen(QPen(c,.6)); p.drawLine(QLineF(x-3,y,x+3,y)); p.drawLine(QLineF(x,y-3,x,y+3));
            }
        }
        if (mini) p.translate(0,-318);
        p.setPen(Qt::NoPen);
        p.setBrush(gradient(613,1000,tk::mix(back,accent,mini?.39:.10),back));
        p.drawPolygon(QPolygonF{{-50,895},{194,726},{355,822},{486,753},{552,765},{698,661},{998,800},{1250,623},{1650,804},{1650,1490},{-50,1490}});
        p.setBrush(gradient(795,1000,tk::mix(back,accent,mini?.23:.08),back));
        p.drawPolygon(QPolygonF{{-50,807},{235,925},{503,815},{838,928},{1145,797},{1430,883},{1680,785},{1680,1460},{-50,1460}});
    } else {
        haze(310,10,940,accent,mini?.33:.095); haze(1410,15,650,accent,mini?.28:.04);
        if (mini) {
            auto c=accent; c.setAlpha(66); p.setPen(QPen(c,8));
            for (int i=0;i<6;++i) {
                const double y=320+i*80.;
                p.drawPolyline(QPolygonF{{-30,y},{500,y},{850,y-350},{1650,y-350}});
            }
        }
    }
    return image;
}
}
QImage rounded(const QImage& source, qreal aspect, qreal relativeRadius, qreal zoom) {
    if (source.isNull() || relativeRadius <= 0 || !std::isfinite(aspect) || aspect <= 0) return source;
    const auto w=std::min(source.width(), std::max(1,qRound(source.height()*aspect)));
    const auto h=std::min(source.height(), std::max(1,qRound(w/aspect)));
    const auto radius=std::min(std::min(w,h)*.5,h*relativeRadius);
    auto image = source.copy((source.width()-w)/2,(source.height()-h)/2,w,h)
                      .convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (zoom>1 && w>1 && h>1) {
        const auto size=QSizeF(w/zoom,h/zoom);
        QPainter p(&image);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawImage(image.rect(),source,QRectF((source.width()-size.width())*.5,(source.height()-size.height())*.5,
                                               size.width(),size.height()));
    }
    QPainter p(&image);
    p.setCompositionMode(QPainter::CompositionMode_Clear);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath corners;
    corners.addRect(0,0,w,h);
    corners.addRoundedRect(QRectF(0,0,w,h),radius,radius);
    p.fillPath(corners,Qt::black);
    return image;
}
SoftwareReveal::SoftwareReveal(QQuickItem* parent) : QQuickPaintedItem(parent) {
    connect(this,&SoftwareReveal::revealChanged,this,[this]{ update(); });
}
void SoftwareReveal::paint(QPainter* painter) {
    if (m_image.isNull()) return;
    painter->drawImage(boundingRect(),m_image);
    if (m_radius<=0) return;
    // The mask is applied to the held image only. No live backdrop is sampled.
    const auto outer=m_radius+30;
    auto edge=m_tint;
    edge.setAlphaF(.12);
    QRadialGradient ring(m_centre,outer);
    ring.setColorAt(std::max(0.,1-60/outer),Qt::transparent);
    ring.setColorAt(m_radius/outer,edge);
    ring.setColorAt(1,Qt::transparent);
    const QRectF box(m_centre.x()-outer,m_centre.y()-outer,2*outer,2*outer);
    painter->fillRect(box,ring);
    painter->setCompositionMode(QPainter::CompositionMode_DestinationOut);
    QRadialGradient mask(m_centre,m_radius+12);
    mask.setColorAt(std::max(0.,(m_radius-3)/(m_radius+12)),Qt::white);
    mask.setColorAt(1,Qt::transparent);
    painter->fillRect(box,mask);
}
Art::Art(Index& index) : QQuickImageProvider(Image), m_index(&index) {}
QImage Art::requestImage(const QString& id, QSize* size, const QSize& requested) {
    const auto args = id.split('/');
    const auto type = args.value(0);
    QImage result;
    if (type=="round" && args.size()==5) {
        const auto source=QUrl::fromEncoded(QByteArray::fromBase64(args[4].toLatin1(),QByteArray::Base64UrlEncoding));
        if (source.isLocalFile() || source.scheme()=="qrc") {
            QImageReader reader(source.isLocalFile()?source.toLocalFile():":"+source.path());
            reader.setAutoTransform(true);
            auto original=reader.size();
            if (original.isValid() && requested.width()>0 && original.width()>requested.width())
                reader.setScaledSize(original.scaled(requested.width(),original.height(),Qt::KeepAspectRatio));
            result=reader.read();
        } else if (source.scheme()=="image" && source.host()=="art" && !source.path().startsWith("/round/")) {
            result=requestImage(source.path().mid(1),nullptr,requested);
        }
        result=rounded(result,args[1].toInt()/1024.,args[2].toInt()/1024.,args[3].toInt()/1024.);
    } else if (type=="icon") {
        const auto length = std::clamp(requested.width(), 16, 512);
        result = QImage(length,length,QImage::Format_ARGB32_Premultiplied);
        result.fill(Qt::transparent);
        QPainter p(&result);
        p.setRenderHint(QPainter::Antialiasing);
        const auto name=args.value(1);
        auto color=colorAt(args,2);
        if (name=="logo") {
            p.scale(length/24.,length/24.);
            p.setPen(Qt::NoPen); p.setBrush(color); p.drawRoundedRect(QRectF(0,0,24,24),8,8);
            p.setBrush(colorAt(args,3)); p.drawRoundedRect(QRectF(6.5,6.5,2.4,11),1.2,1.2);
            p.drawPolygon(QPolygonF{{11,6.6},{18.4,12},{11,17.4}});
        } else paintIcon(p,name,QRectF(0,0,length,length),color);
    } else if (type=="insignia") {
        const auto key=args.value(1);
        result=QImage(84,84,QImage::Format_ARGB32_Premultiplied);
        result.fill(Qt::transparent);
        QPainter p(&result);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(3,3); p.setPen(Qt::NoPen);
        p.setBrush(QColor(key=="novastrike"?"#202539":key=="turboball"?"#5241bd":"#d55d28"));
        p.drawRoundedRect(QRectF(0,0,28,28),7,7);
        p.setBrush(Qt::white);
        if (key=="novastrike") {
            p.setBrush(QColor("#95f2ed"));
            p.drawPolygon(QPolygonF{{4,20},{12,6},{15.6,6},{11.3,14},{16,14},{14,17.6},{9.3,17.6},{8,20}});
            p.setBrush(Qt::white);
            p.drawPolygon(QPolygonF{{12.5,22},{16.7,14.5},{13,14.5},{18,6},{22,6},{18.6,11.6},{23,11.6}});
        } else if (key=="turboball") {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(Qt::white,1.35,Qt::SolidLine,Qt::RoundCap));
            p.drawLine(QPointF(3.5,16.3),QPointF(6.7,16.3)); p.drawLine(QPointF(5,19.5),QPointF(9,19.5));
            p.translate(15.6,13); p.drawEllipse(QPointF(),7.4,7.4);
            for (int i=0;i<3;++i) {
                QPainterPath edge; edge.quadTo({-2.,-3.5},{.7,-7.3});
                edge.moveTo(2.5,-1.6); edge.quadTo({1.,-4.}, {3.8,-6.25});
                p.drawPath(edge); p.rotate(120);
            }
        } else {
            p.drawPolygon(QPolygonF{{3,19},{12,8},{15,8},{6,19}});
            p.drawPolygon(QPolygonF{{9,19},{18,8},{24,8},{15,19}});
        }
    } else if (type=="pad") {
        // Each stored crop contains the original shading and the exact contours of
        // a single button. Only the mint pixels follow the user's accent.
        if (QStringList{"xbox","steam","ds4","ps"}.contains(args.value(1))) {
            result=QImage(":/pad05/"+args[1]+QString::number(args.value(2).toInt())+".png").convertToFormat(QImage::Format_ARGB32);
            const auto accent=colorAt(args,3);
            for (int y=0;y<result.height();++y) {
                auto* line=reinterpret_cast<QRgb*>(result.scanLine(y));
                for (int x=0;x<result.width();++x) if (qAlpha(line[x])) {
                    const auto pixel=QColor::fromRgba(line[x]);
                    if (pixel.hue()>130 && pixel.hue()<193)
                        line[x]=QColor::fromHsl(accent.hslHue(),accent.hslSaturation(),pixel.lightness(),pixel.alpha()).rgba();
                }
            }
        }
    } else if (type=="land") {
        result=landscape(args,requested.isValid()?requested:QSize(1600,1000));
    } else if (type=="preview" && m_index) {
        const auto key=QString::fromUtf8(QByteArray::fromBase64(args.value(1).toLatin1(),QByteArray::Base64UrlEncoding));
        if (auto* stored=m_index->cache.resident(key)) result=stored->image;
    } else if (type=="badge") result=badges.value(args.value(1));
    else if (frame) result=frame(id);
    if (result.isNull()) { result=QImage(1,1,QImage::Format_ARGB32_Premultiplied); result.fill(Qt::transparent); }
    if (size) *size=result.size();
    return result;
}
}
