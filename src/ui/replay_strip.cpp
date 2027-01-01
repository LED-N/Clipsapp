#include "replay_strip.h"
#include "widgets.h"
#include "panorama.h"
#include <QCheckBox>
#include <QHBoxLayout>
#include <QStackedWidget>
#include <QPainter>
#include <QTimer>
#include <QVariantAnimation>
#include <cmath>
namespace clipsapp {
namespace {
QString clockText(int value, bool hours=false) {
    return (hours || value>=3600 ? QStringLiteral("%1:").arg(value/3600,2,10,QChar('0')) : QString()) +
        QStringLiteral("%1:%2").arg(value/60%60,2,10,QChar('0')).arg(value%60,2,10,QChar('0'));
}
class StatusBox final : public QWidget {
public:
    bool on=false;
    QColor ink;
    QVariantAnimation line;
    StatusBox() {
        setFixedSize(211,54);
        connect(&line,&QVariantAnimation::valueChanged,this,[this]{update();});
    }
    void display(bool active,QColor color){
        if(active!=on && isVisible() && motion::duration(440)) {
            line.stop();line.setEasingCurve(QEasingCurve::InOutCubic);
            line.setDuration(motion::duration(470));line.setStartValue(0.);line.setEndValue(1.);line.start();
        }
        if(active!=on||ink!=color){on=active;ink=color;update();}
    }
    void enterEvent(QEnterEvent*) override{update();}
    void leaveEvent(QEvent*) override{update();}
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        QPainterPath edge;edge.addRoundedRect(QRectF(rect()).adjusted(1,1,-1,-1),14,14);
        QLinearGradient fill(0,0,0,height());
        fill.setColorAt(0,tk::mix(tk::window,on?ink:tk::text,on?.089:.061));
        fill.setColorAt(1,tk::mix(tk::window,on?ink:tk::text,on?.036:.027));p.fillPath(edge,fill);
        const auto color=on?tk::mix(tk::lineStrong,ink,underMouse()?.88:.48):underMouse()?tk::mix(tk::window,tk::accent,.62):tk::mix(tk::window,tk::text,.24);
        const bool running=line.state()==QAbstractAnimation::Running;
        p.setPen(QPen(running?(on?tk::lineStrong:ink):color,1.15));p.drawPath(edge);
        if(running) {
            p.setPen(QPen(on?ink:tk::lineStrong,1.8,Qt::SolidLine,Qt::RoundCap));
            p.drawPath(edge.trimmed(0,line.currentValue().toDouble()));
        }
        if(objectName()=="replay-status"){p.setPen(tk::lineStrong);p.drawLine(width()-50,14,width()-50,height()-14);}
    }
};
}
class CaptureControl final : public QCheckBox {
public:
    QString primary,secondary;
    QColor ink;
    CaptureControl(){setCursor(Qt::PointingHandCursor);setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);}
    bool hitButton(const QPoint& pt) const override{return rect().contains(pt);}
    void display(bool active,const QString& title,const QString& detail,QColor color) {
        QSignalBlocker block(this);setChecked(active);
        static_cast<StatusBox*>(parentWidget())->display(active,color);
        if(primary!=title||secondary!=detail||ink!=color) {
            primary=title;secondary=detail;ink=color;setAccessibleDescription(primary+" · "+secondary);update();
        }
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        QColor col=isChecked()?ink:tk::text;
        if(!isEnabled())col=tk::text3;
        const bool rec=objectName()=="record-switch";
        p.setPen(QPen(col,1.6));
        if(rec){p.drawEllipse(QPoint(22,25),8,8);if(isChecked())p.fillRect(18,21,8,8,col);}
        else{p.setBrush(isChecked()?ink:tk::text3);p.setPen(Qt::NoPen);p.drawEllipse(QPoint(15,15),4,4);}
        p.setPen(col);p.setFont(uiFont(15,QFont::DemiBold));
        p.drawText(rec?43:27,20,p.fontMetrics().elidedText(primary,Qt::ElideRight,width()-(rec?48:30)));
        p.setPen(tk::text2);p.setFont(rec?uiFont(14):monoFont(13));p.drawText(rec?43:13,41,p.fontMetrics().elidedText(secondary,Qt::ElideRight,width()-(rec?45:14)));
        if(hasFocus()&&property("keyboardFocus").toBool()){p.setPen(tk::info);p.setBrush(Qt::NoBrush);p.drawRoundedRect(rect().adjusted(1,1,-1,-1),11,11);}
    }
};
ReplayStrip::ReplayStrip(QWidget* parent):QFrame(parent) {
    setObjectName("strip");setFixedHeight(72);
    auto* layout=new QHBoxLayout(this);layout->setContentsMargins(23,0,24,1);layout->setSpacing(14);
    auto* brand=label("Clipsapp","title");brand->setFont(uiFont(22,QFont::Bold));layout->addWidget(brand);layout->addSpacing(41);
    m_search=new QStackedWidget; m_search->setMaximumWidth(535);m_search->setFixedHeight(41);layout->addWidget(m_search,4);layout->addStretch(1);
    m_fix=new Button(QStringLiteral("Écran entier"),Button::Secondary,Button::Small);m_fix->setObjectName("replay-capture-screen");layout->addWidget(m_fix);
    m_retry=new Button("refresh",QString(),Button::Ghost);m_retry->setToolTip(QStringLiteral("Réessayer"));m_retry->setObjectName("replay-retry");layout->addWidget(m_retry);
    m_openSettings=new Button("settings",QString(),Button::Ghost);m_openSettings->setToolTip(QStringLiteral("Voir les réglages"));m_openSettings->setObjectName("replay-open-settings");layout->addWidget(m_openSettings);
    auto add=[&](QString name,QWidget*& box,CaptureControl*& button){
        box=new StatusBox;box->setObjectName(name+"-status");layout->addWidget(box);
        auto* inside=new QHBoxLayout(box);inside->setContentsMargins(2,2,3,2);inside->setSpacing(0);
        button=new CaptureControl;button->setObjectName(name+"-switch");inside->addWidget(button,1);return inside;
    };
    auto* replay=add("replay",m_status,m_replaySwitch);m_replaySwitch->setAccessibleName("Replay");
    m_primary=new Button("save",QString(),Button::Ghost);m_primary->setObjectName("replay-primary");m_primary->setFixedSize(44,40);m_primary->setAccessibleName("Sauvegarder le clip");replay->addWidget(m_primary);
    auto* divider=separator(true);divider->setFixedHeight(36);layout->addWidget(divider);
    add("record",m_recordStatus,m_recordSwitch);m_recordSwitch->setAccessibleName("Enregistrement");
    connect(m_replaySwitch,&QCheckBox::clicked,this,[this](bool on){if(on)emit startRequested();else emit stopRequested();refresh();});
    connect(m_recordSwitch,&QCheckBox::clicked,this,[this]{emit recordRequested();refresh();});
    connect(m_primary,&QPushButton::clicked,this,&ReplayStrip::saveRequested);
    connect(m_fix,&QPushButton::clicked,this,&ReplayStrip::fullScreenRequested);
    connect(m_retry,&QPushButton::clicked,this,&ReplayStrip::startRequested);
    connect(m_openSettings,&QPushButton::clicked,this,&ReplayStrip::settingsRequested);refresh();
}
void ReplayStrip::attachSearch(QWidget* clips,QWidget* shots) {
    for(auto* w:{clips,shots}){w->setMinimumWidth(120);w->setMaximumWidth(535);static_cast<QStackedWidget*>(m_search)->addWidget(w);}
}
void ReplayStrip::showSearch(bool shots){static_cast<QStackedWidget*>(m_search)->setCurrentIndex(shots?1:0);}
void ReplayStrip::resizeEvent(QResizeEvent* e){QFrame::resizeEvent(e);refresh();}
void ReplayStrip::apply(const ReplayView& v){m_view=v;refresh();}
void ReplayStrip::saved(){
    m_success=true;refresh();QTimer::singleShot(1350,this,[this]{m_success=false;refresh();});
}
void ReplayStrip::refresh(){
    const auto& v=m_view;
    const bool running=v.state==ReplayView::Running,starting=v.state==ReplayView::Starting,stopping=v.state==ReplayView::Stopping,failed=v.state==ReplayView::Error;
    const bool replay=(running||starting)&&v.replay,record=(running||starting)&&v.recording;
    const bool warn=replay&&!v.warning.isEmpty();
    const auto span=clockText(std::min(int(v.seconds+.25),int(v.capacity)))+" / "+clockText(int(v.capacity));
    m_replaySwitch->display(replay,failed?"Replay indisponible":stopping?QStringLiteral("Arrêt…"):replay?(starting?QStringLiteral("Démarrage…"):warn?"Replay · !":"Replay actif"):QStringLiteral("Replay arrêté"),
        failed?v.error:replay?span:clockText(0)+" / "+clockText(int(v.capacity)),warn?tk::warn:tk::accent);
    m_replaySwitch->setEnabled(!stopping&&(replay||v.canStart));
    m_replaySwitch->setToolTip(tip(starting&&replay?QStringLiteral("Annuler le démarrage du replay"):replay?QStringLiteral("Arrêter le replay"):QStringLiteral("Démarrer le replay"),failed?v.error:warn?v.warning:replay?v.liveSummary:v.canStart?v.profileSummary:v.blockedReason,{}, {},v.cadenceHint));
    m_primary->setIconName(m_success?"check":v.saving?"clock":"save");m_primary->setTextColor(tk::accent);
    m_primary->setEnabled(running&&replay&&v.canSave&&!v.saving);
    m_primary->setToolTip(tip("Sauvegarder le clip",!replay?QStringLiteral("Démarrez le replay pour sauvegarder un clip."):v.saving?QStringLiteral("Écriture en cours…"):!v.canSave?QStringLiteral("En attente de la première image"):QString(),{},v.hotkey));
    m_recordStatus->setVisible(v.canRecord);
    m_recordSwitch->display(record,"Enregistrement",record?clockText(int(v.recordingSeconds),true):QStringLiteral("Arrêté"),tk::danger);
    m_recordSwitch->setEnabled(!failed&&!stopping&&(v.state!=ReplayView::Idle||v.canStart));
    m_recordSwitch->setToolTip(tip(record?QStringLiteral("Arrêter et sauvegarder l’enregistrement"):QStringLiteral("Démarrer l’enregistrement"),record?QString::number(v.recordingBytes/1048576)+" Mio":QString(),{},v.recordHotkey));
    m_fix->setVisible(warn&&v.canFixWarning);m_retry->setVisible(failed);m_retry->setEnabled(v.canStart);m_openSettings->setVisible(failed);
}
}
