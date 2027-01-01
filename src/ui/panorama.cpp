#include <QStackedWidget>
#include "panorama.h"
#include "theme.h"
#include <QApplication>
#include <QPainter>
#include <QPushButton>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QMouseEvent>
#include <QMenu>
#include <QStyle>
#include <QVariantAnimation>
#include <cmath>

namespace clipsapp {
int motion::duration(int ms) {
    if (mode == 3 || (!mode && !qApp->style()->styleHint(QStyle::SH_Widget_Animate))
        || qApp->arguments().join(' ').contains("--preview") || qApp->arguments().contains("--smoke-test")) return 0;
    return mode == 2 ? std::min(ms,115) : ms;
}
void motion::highlight(QPainter& p,QRectF r,qreal radius) {
    p.save();p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(tk::accentSoft);
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(r,radius,radius);
    p.restore();
}
namespace {
class Transition final : public QWidget {
public:
    QPixmap previous;
    QPoint origin;
    double phase = 0;
    bool radial;
    Transition(QWidget* host, bool wave) : QWidget(host), radial(wave) {
        setObjectName("panorama-transition");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setGeometry(host->rect());
        origin = host->mapFromGlobal(QCursor::pos());
        if (!rect().contains(origin)) origin = rect().center();
        previous = host->grab();
        auto* animation = new QVariantAnimation(this);
        animation->setDuration(motion::duration(radial ? 520 : 330));
        animation->setStartValue(0.); animation->setEndValue(1.);
        animation->setEasingCurve(QEasingCurve::OutCubic);
        connect(animation,&QVariantAnimation::valueChanged,this,[this](QVariant v){ phase=v.toDouble(); update(); });
        connect(animation,&QVariantAnimation::finished,this,[this]{ hide(); deleteLater(); });
        show(); raise(); animation->start();
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        if (!radial || motion::mode==2) {
            p.setOpacity(1-phase);
            p.drawPixmap(motion::mode==2?0:-qRound(phase*22),0,previous);
            return;
        }
        const double radius=phase*std::hypot(std::max(origin.x(),width()-origin.x()),std::max(origin.y(),height()-origin.y()));
        QPainterPath path; path.addRect(rect()); path.addEllipse(origin,radius,radius);
        p.setClipPath(path); p.drawPixmap(0,0,previous);
        p.setClipping(false); p.setRenderHint(QPainter::Antialiasing);
        auto edge=tk::accent; edge.setAlphaF(.34*(1-phase)); p.setPen(QPen(edge,3)); p.drawEllipse(QPointF(origin),radius,radius);
    }
};
class Highlight : public QWidget {
public:
    using QWidget::QWidget;
    void paintEvent(QPaintEvent*) override {
        QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
        motion::highlight(p,QRectF(rect()).adjusted(1,1,-1,-1),width()<110?18:11);
    }
};
}
void motion::reveal(QWidget* host, bool radial) {
    if (!host || !host->isVisible() || !duration(200) || host->window()->isMinimized()) return;
    if (auto* old=host->findChild<QWidget*>("panorama-transition",Qt::FindDirectChildrenOnly)) { old->hide(); old->deleteLater(); }
    auto* overlay=new Transition(host,radial);
    if(auto* stack=qobject_cast<QStackedWidget*>(host))
        QObject::connect(stack,&QStackedWidget::currentChanged,overlay,[overlay]{overlay->raise();});
}
void motion::glide(QWidget* from, QWidget* to) {
    if (!from || !to || from==to || !from->isVisible() || !to->isVisible() || !duration(240)) return;
    if(mode==2)return;
    auto* parent=to->parentWidget();
    QRect start(from->mapTo(parent,QPoint()),from->size());
    if(auto* old=parent->findChild<QWidget*>("panorama-slide",Qt::FindDirectChildrenOnly)){
        start=old->geometry();old->setObjectName({});delete old;
    }
    auto* slide=new Highlight(parent);slide->setObjectName("panorama-slide");
    slide->setAttribute(Qt::WA_TransparentForMouseEvents);
    slide->setGeometry(start);
    auto* a=new QVariantAnimation(slide);
    a->setStartValue(0.);a->setEndValue(1.);a->setDuration(duration(385));a->setEasingCurve(QEasingCurve::InOutCubic);
    to->setProperty("movingPill",true);to->update();
    QObject::connect(slide,&QObject::destroyed,to,[to]{to->setProperty("movingPill",false);to->update();});
    QObject::connect(a,&QVariantAnimation::valueChanged,slide,[slide,start,end=to->geometry()](QVariant v){
        double t=v.toDouble(),bulge=std::sin(t*3.14159265);
        const auto center=start.center()+(end.center()-start.center())*t;
        QSize size=start.size()*(1-t)+end.size()*t;
        size.rwidth()-=qRound(5*bulge);size.rheight()+=qRound(std::min(32.,std::abs(start.y()-end.y())*.24)*bulge);
        QRect r(QPoint(),size);r.moveCenter(center);slide->setGeometry(r);
    });
    QObject::connect(a,&QVariantAnimation::finished,slide,&QObject::deleteLater);
    slide->show();slide->lower();a->start();
}
PadDiagram::PadDiagram(){
    setObjectName("pad-diagram"); setMinimumHeight(190); setMaximumHeight(300); setCursor(Qt::PointingHandCursor);
    setToolTip(QStringLiteral("Cliquez sur les touches du dessin ou utilisez Associer pour les détecter sur la manette."));
}
QRectF PadDiagram::target() const {
    QSizeF size=base.size(); size.scale(this->size(),Qt::KeepAspectRatio);
    return {(width()-size.width())/2.,(height()-size.height())/2.,size.width(),size.height()};
}
void PadDiagram::setState(QString model,int mask) {
    if (model!=m_model || accent!=tk::accent) {
        m_model=model; accent=tk::accent; keys.clear();
        const auto stem=":/pad05/"+model;
        base=QImage(stem+".png");
        QFile f(stem+".json"); if (!f.open(QIODevice::ReadOnly)) return;
        const int mapping[]={8,9,16,17,0,3,1,2,5,4,6,7,15,13,12,14,18,19};
        for (auto v:QJsonDocument::fromJson(f.readAll()).array()) {
            auto a=v.toArray(); int id=a[0].toInt();
            if (id>=16 && (model=="xbox" || model=="steam")) continue;
            if (id>=18) continue;
            QImage patch(stem+QString::number(id)+".png");
            patch=patch.convertToFormat(QImage::Format_ARGB32);
            for (int y=0;y<patch.height();++y) {
                auto* line=reinterpret_cast<QRgb*>(patch.scanLine(y));
                for (int x=0;x<patch.width();++x) if (qAlpha(line[x])) {
                    auto c=QColor::fromRgba(line[x]);
                    if(c.hue()>130 && c.hue()<193) {
                        auto tint=accent; tint.setHsl(accent.hslHue(),accent.hslSaturation(),c.lightness(),c.alpha());
                        line[x]=tint.rgba();
                    }
                }
            }
            keys.append({1<<mapping[id],QRect(a[1].toInt(),a[2].toInt(),a[3].toInt(),a[4].toInt()),QPoint(a[5].toInt(),a[6].toInt()),patch});
        }
    }
    m_active=mask; update();
}
void PadDiagram::paintEvent(QPaintEvent*) {
    if(base.isNull())return;
    if(accent!=tk::accent)setState(m_model,m_active);
    QPainter p(this); p.setRenderHint(QPainter::SmoothPixmapTransform);
    auto r=target();p.translate(r.topLeft());p.scale(r.width()/base.width(),r.height()/base.height());
    QRadialGradient glow(base.rect().center(),480);auto color=tk::accent;color.setAlpha(39);glow.setColorAt(0,color);color.setAlpha(0);glow.setColorAt(1,color);
    p.fillRect(base.rect(),glow);p.drawImage(0,0,base);
    for(const auto& k:keys)if(m_active&k.bit)p.drawImage(k.origin,k.pixels);
}
void PadDiagram::mousePressEvent(QMouseEvent* e) {
    if(base.isNull()||e->button()!=Qt::LeftButton)return;
    const auto pt=((e->position()-target().topLeft())*(base.width()/target().width())).toPoint();
    for(const auto& k:keys) if(k.hit.contains(pt)){ if(toggle)toggle(k.bit);return; }
}
namespace {
class WaveButton : public QPushButton {
public:
    int track;
    explicit WaveButton(int i,QWidget* owner):QPushButton(owner),track(i){setCursor(Qt::PointingHandCursor);}
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        auto c=tk::track(track);if(!isEnabled())c=tk::muted;
        p.setBrush(tk::mix(tk::surface,c,underMouse()?.19:.06));p.setPen(tk::mix(tk::surface,c,hasFocus()?.95:.36));
        p.drawRoundedRect(rect().adjusted(1,1,-1,-1),18,18);
        p.setPen(QPen(c,1.7,Qt::SolidLine,Qt::RoundCap));
        for(int i=14;i<width()-25;i+=3) {
            double t=double(i-14)/std::max(1,width()-39);
            double a=1+(4+7*std::sin(t*3.14))*std::abs(std::sin(i*.18)*std::cos(i*.49));
            p.drawLine(QPointF(i,height()/2.-a),QPointF(i,height()/2.+a));
        }
        p.drawLine(width()-19,18,width()-10,18);p.drawLine(width()-14,14,width()-10,18);p.drawLine(width()-14,22,width()-10,18);
    }
};
}
Routing::Routing(QList<int> destinations,QStringList names):dest(destinations),tracks(names) {
    setMinimumWidth(94);setMaximumWidth(228);setMouseTracking(true);setFocusPolicy(Qt::StrongFocus);
    setObjectName("routing");setFixedHeight(pitch*std::max(dest.size(),tracks.size()));
    for(int i=0;i<dest.size();++i) {
        auto* b=new WaveButton(dest[i],this);controls.append(b);b->setObjectName("route-"+QString::number(i));
        b->setAccessibleName("Piste de destination · "+tracks.value(dest[i]));
        b->setToolTip(QStringLiteral("Piste de destination · ")+tracks.value(dest[i])+QStringLiteral("\nCliquez ici ou déplacez le point de droite vers une autre piste."));
        connect(b,&QPushButton::clicked,this,[this,i,b]{
            QMenu m(this);
            for (int j=0;j<tracks.size();++j) {
                auto* a=m.addAction(tracks[j]);a->setCheckable(true);a->setChecked(j==dest[i]);
                connect(a,&QAction::triggered,this,[this,i,j]{if(route)route(i,j);});
            }
            m.exec(b->mapToGlobal(QPoint(0,b->height())));
        });
    }
}
void Routing::resizeEvent(QResizeEvent*) {
    for(int i=0;i<controls.size();++i) controls[i]->setGeometry(12,i*pitch+pitch/2-18,std::clamp(width()-42,46,116),36);
}
QPoint Routing::output(int source) const {
    int total=dest.count(dest[source]),n=0;
    for(int i=0;i<source;++i)if(dest[i]==dest[source])++n;
    return {width()-9,pitch*dest[source]+pitch/2+qRound((n-(total-1)/2.)*std::min(23.,94./std::max(1,total-1)))};
}
int Routing::hit(QPoint p)const {
    for(int i=0;i<dest.size();++i)if((output(i)-p).manhattanLength()<14)return i;
    return -1;
}
void Routing::paintEvent(QPaintEvent*) {
    QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
    for(int j=0;j<tracks.size();++j){
        p.setPen(tk::lineStrong);p.setBrush(tk::rail);p.drawEllipse(QPoint(width()-9,j*pitch+pitch/2),5,5);
    }
    for(int i=0;i<dest.size();++i) {
        QPoint a(6,i*pitch+pitch/2), b=i==dragging?end:output(i);auto c=isEnabled()?tk::track(dest[i]):tk::muted;
        QPainterPath cable(a);int x=controls[i]->geometry().right()-5;cable.lineTo(x,a.y());
        cable.cubicTo((x+width())/2,a.y(),(x+width())/2,b.y(),b.x(),b.y());
        p.setPen(QPen(tk::lineStrong,5));p.drawPath(cable);p.setPen(QPen(c,1.8));p.drawPath(cable);
        for(auto point:{a,b}){p.setBrush(tk::field);p.drawEllipse(point,6,6);p.setBrush(c);p.drawEllipse(point,2,2);}
    }
}
void Routing::mousePressEvent(QMouseEvent* e) {
    if(e->button()==Qt::LeftButton && (dragging=hit(e->pos()))>=0){setFocus();end=e->pos();setCursor(Qt::ClosedHandCursor);update();}
}
void Routing::mouseMoveEvent(QMouseEvent* e){
    if(dragging<0){setCursor(hit(e->pos())<0?Qt::ArrowCursor:Qt::OpenHandCursor);return;}
    end={std::clamp(e->pos().x(),5,width()-6),e->pos().y()};update();
}
void Routing::mouseReleaseEvent(QMouseEvent* e) {
    int source=dragging;dragging=-1;unsetCursor();update();
    const int row=e->pos().y()/pitch;
    if(source>=0 && route && e->pos().x()>=width()/2 && e->pos().y()>=0 && row<tracks.size())route(source,row);
}
void Routing::keyPressEvent(QKeyEvent* e) {
    if(e->key()==Qt::Key_Escape){dragging=-1;unsetCursor();update();}else QWidget::keyPressEvent(e);
}
}
