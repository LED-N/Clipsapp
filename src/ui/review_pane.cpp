#include "review_pane.h"
#include "widgets.h"
#include <QPainter>
#include <QMouseEvent>
#include <QDoubleSpinBox>
#include <QVBoxLayout>
#include <QSlider>
#include <QComboBox>
#include <QFileInfo>
#include <QSet>
#include <QScreen>
#include <QElapsedTimer>

namespace clipsapp {
class ReviewFrame final : public QWidget {
public:
    QImage live;
    QString notice;
    QTimer settle;
    std::function<void(double)> seek;
    std::function<void()> open;
    double ratio=0;
    void mouseMoveEvent(QMouseEvent* e)override {
        if(e->buttons())return;
        ratio=e->position().x()/std::max(1,width());
        if(!settle.isActive())settle.start(140);
    }
    void leaveEvent(QEvent*)override{settle.stop();}
    void mousePressEvent(QMouseEvent* e)override{settle.stop();if(e->button()==Qt::LeftButton&&open)open();}
    ReviewFrame(){
        setMouseTracking(true);setCursor(Qt::PointingHandCursor);
        settle.setSingleShot(true);connect(&settle,&QTimer::timeout,this,[this]{if(isVisible()&&seek)seek(ratio);});
        setMinimumHeight(72); setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Expanding); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this); p.setRenderHint(QPainter::SmoothPixmapTransform); p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen); p.setBrush(Qt::black); p.drawRoundedRect(rect(),8,8);
        const auto draw=[&](const QImage& image, QRect r) {
            if (image.isNull()) return;
            QRect box(QPoint(),image.size().scaled(r.size(),Qt::KeepAspectRatio)); box.moveCenter(r.center());
            p.drawImage(box,image);
        };
        QPainterPath edge;edge.addRoundedRect(rect(),10,10);p.setClipPath(edge);
        draw(live,rect());
        if (!notice.isEmpty()) { p.setPen(Qt::white); p.drawText(rect().adjusted(10,4,-10,-4),Qt::AlignCenter|Qt::TextWordWrap,notice); }
    }
};
// Range endpoints are in the original media time base, just like the editor.
// Draw only the ruler here. Selecting a file never starts a waveform analysis.
class RangeBar final : public QWidget {
public:
    qint64 length=0,from=0,to=0,at=0;
    QTimer tick;
    QElapsedTimer clock;
    qint64 syncAt=0;
    double painted=0;
    void cursor(double value) {
        const double pos=7+value*(width()-14)/std::max<qint64>(1,length);
        if (qAbs(pos-painted)<.03) return;
        const double old=painted; painted=pos;
        update(QRect(int(qMin(old,pos))-3,8,int(qAbs(old-pos))+8,30));
    }
    void follow(qint64 position,bool playing) {
        at=position;
        if(!playing || !length || !isVisible()) {
            tick.stop(); clock.invalidate(); cursor(at); return;
        }
        if(!tick.isActive()) {
            const auto hz=screen()?screen()->refreshRate():60.;
            tick.start(qBound(7,qRound(1000/qMax(60.,hz)),17));
        }
        // Only the marker is interpolated. Playback time and edits stay authoritative.
        if (clock.isValid() && at==syncAt) return;
        syncAt=at; clock.restart();
    }
    QList<qint64> flags;
    std::function<void(qint64,qint64)> trim;
    std::function<void(qint64)> seek;
    RangeBar(){
        tick.setTimerType(Qt::PreciseTimer);
        connect(&tick,&QTimer::timeout,this,[this]{
            if (!isVisible() || !length || !clock.isValid()) {tick.stop();return;}
            cursor(qMin(double(to),syncAt+qMin(28.,clock.nsecsElapsed()/1000000.)));
        });
        setObjectName("quick-range"); setFixedHeight(39); setMouseTracking(true);
        setToolTip(QStringLiteral("Glissez les poignées pour raccourcir. Cliquez pour avancer ou atteindre un signet."));
    }
    int xAt(qint64 t) const { return 7+qRound(t*double(width()-14)/std::max<qint64>(1,length)); }
    void paintEvent(QPaintEvent*) override {
        if (!length) return;
        QPainter p(this); p.setRenderHint(QPainter::Antialiasing); p.setPen(Qt::NoPen);
        p.setBrush(tk::lineStrong); p.drawRoundedRect(QRect(7,15,width()-14,16),4,4);
        int a=xAt(from),b=xAt(to);
        p.setBrush(tk::accentLine); p.drawRoundedRect(QRect(a,15,b-a,16),3,3);
        for(int i=1;i<40;++i) {
            const int x=xAt(length*i/40); p.fillRect(x,i%5?21:17,1,i%5?4:12,tk::mix(tk::text,tk::control,0.65));
        }
        for(auto t:flags) paintIcon(p,"flag",QRectF(xAt(t)-6,0,12,12),tk::warn);
        for(int x:{a,b}) {
            p.setBrush(tk::accent); p.drawRoundedRect(QRect(x-5,10,10,26),3,3);
            p.fillRect(x-1,18,2,10,tk::onAccent);
        }
        if (!tick.isActive()) painted=7+at*double(width()-14)/std::max<qint64>(1,length);
        p.fillRect(QRectF(painted-1,10,2,26),tk::text);
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (!length || e->button()!=Qt::LeftButton) return;
        int x=qRound(e->position().x());
        if (e->position().y()<14) for(auto t:flags) if (qAbs(x-xAt(t))<=7) { seek(t); return; }
        const int a=qAbs(x-xAt(from)),b=qAbs(x-xAt(to));
        drag=std::min(a,b)>8 ? 0 : a<b ? 1:2; move(x);
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        const int x=qRound(e->position().x());
        if (e->buttons() & Qt::LeftButton) move(x);
        else setCursor(qMin(qAbs(x-xAt(from)),qAbs(x-xAt(to)))<=8?Qt::SizeHorCursor:Qt::PointingHandCursor);
    }
    void mouseReleaseEvent(QMouseEvent*) override { drag=-1; }
private:
    int drag=-1;
    void move(int x) {
        const auto t=qBound<qint64>(0,qRound64((x-7)*double(length)/std::max(1,width()-14)),length);
        if(drag==0) seek(t);
        if(length<50) return;
        if(drag==1) trim(qMin(t,to-50),to);
        if(drag==2) trim(from,qMax(t,from+50));
    }
};
ClipSpan ReviewPane::around(qint64 duration,qint64 at,qint64 length) {
    length=qBound<qint64>(0,length,duration);
    const auto start=qBound<qint64>(0,at-length/2,duration-length);
    return {start,start+length};
}
ReviewPane::ReviewPane(bool images) : m_images(images) {
    setObjectName(images?"photo-review":"clip-review");
    setMinimumWidth(396); setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
    setThemedStyleSheet(this,QStringLiteral("QFrame#clip-review, QFrame#photo-review { background:{surface}; border:1px solid {line}; border-radius:12px; }"));
    auto* panel=new QWidget(this);panel->setObjectName("review-tools");
    auto* layout=new QVBoxLayout(panel);layout->setSpacing(6);layout->setContentsMargins(0,0,0,0);
    auto* top=new QHBoxLayout; layout->addLayout(top);
    auto* heading=new QVBoxLayout; heading->setSpacing(4); if(images){layout->insertLayout(0,heading);top->addStretch();}else top->addLayout(heading,1);
    m_title=new ElideLabel({},"clip"); m_title->setFont(uiFont(20,QFont::Bold)); heading->addWidget(m_title);
    m_detail=new ElideLabel({},"small"); heading->addWidget(m_detail);
    auto add=[&](QString icon,QString text,QString name,auto signal,Button::Variant variant=Button::Ghost){
        auto* b=new Button(icon,text,variant,Button::Small);b->setObjectName(name);top->addWidget(b);
        connect(b,&QPushButton::clicked,this,signal);return b;
    };
    if(!images)add("compress","Compresser","review-compress",&ReviewPane::compressRequested);
    add("star",{},"review-favorite",&ReviewPane::favoriteRequested)->setToolTip("Favori (F)");
    add("lock",{},"review-lock",&ReviewPane::protectionRequested);
    add("trash","Corbeille","review-trash",&ReviewPane::trashRequested,Button::Danger);
    add("more",{},"review-more",&ReviewPane::menuRequested)->setToolTip("Autres actions");
    auto* wide=new Button("window",{},Button::Ghost); wide->setToolTip("Agrandir ou réduire l’aperçu"); top->addWidget(wide);
    connect(wide,&QPushButton::clicked,this,&ReviewPane::expandRequested);
    auto* close=new Button("x",{},Button::Ghost); close->setToolTip("Masquer l’aperçu"); top->addWidget(close);
    connect(close,&QPushButton::clicked,this,&ReviewPane::closeRequested);
    m_frame=new ReviewFrame;m_frame->setParent(this);m_frame->setObjectName("review-picture");
    m_frame->open=[this]{pause();emit viewRequested(m_path);};
    if(!images)m_frame->seek=[this](double ratio){
        if(ready()&&!m_player.snapshot().playing)m_player.seek(m_edit.startMs+qRound64(ratio*(m_edit.endMs-m_edit.startMs)));
    };
    m_controls=new QWidget; auto* transport=new QVBoxLayout(m_controls); transport->setContentsMargins(0,0,0,0); transport->setSpacing(6);
    layout->addWidget(m_controls); m_controls->setVisible(!images);
    auto* playRow=new QHBoxLayout; playRow->setSpacing(5); transport->addLayout(playRow);
    m_play=new Button("play",{},Button::Primary,Button::Small); m_play->setObjectName("preview-play"); m_play->setToolTip("Lecture / Pause"); playRow->addWidget(m_play);
    m_time=monoLabel("00:00 / 00:00"); playRow->addWidget(m_time); playRow->addStretch();
    auto* mute=new Button("speaker",{},Button::Ghost,Button::Small); mute->setToolTip("Couper ou rétablir le son"); mute->setCheckable(true); playRow->addWidget(mute);
    auto* volumeSlider=new QSlider(Qt::Horizontal); volumeSlider->setRange(0,100); volumeSlider->setFixedWidth(64); volumeSlider->setObjectName("preview-volume"); playRow->addWidget(volumeSlider);
    connect(volumeSlider,&QSlider::valueChanged,this,[this,mute](int value){ mute->setChecked(false); m_player.setVolume(value/100.); });
    connect(mute,&QPushButton::toggled,this,[this,mute,volumeSlider](bool muted){ mute->setIconName(muted?"muted":"speaker"); m_player.setVolume(muted?0:volumeSlider->value()/100.); });
    auto* full=new Button("expand",{},Button::Ghost,Button::Small); full->setToolTip("Plein écran"); playRow->addWidget(full);
    connect(full,&QPushButton::clicked,this,[this]{pause();emit viewRequested(m_path);});
    connect(m_play,&QPushButton::clicked,this,[this]{m_player.setPlaying(!m_player.snapshot().playing);});
    m_bar=new RangeBar; transport->addWidget(m_bar);
    m_bar->trim=[this](qint64 a,qint64 b){setRange(a,b);};
    m_bar->seek=[this](qint64 t){m_player.seek(t);};
    m_fields=new QWidget;
    auto* range=new QHBoxLayout(m_fields); range->setContentsMargins(0,0,0,0); range->setSpacing(7); transport->addWidget(m_fields);
    auto spin=[&](QString text,QString id){
        auto* field=new QDoubleSpinBox; field->setObjectName(id); field->setDecimals(2); field->setSingleStep(.1); field->setKeyboardTracking(false);
        field->setButtonSymbols(QAbstractSpinBox::NoButtons); field->setAlignment(Qt::AlignCenter); field->setFixedWidth(69);
        field->setAccessibleName(text+" en secondes"); range->addWidget(label(text,"small")); range->addWidget(field); return field;
    };
    m_from=spin("Début","quick-from"); m_to=spin("Fin","quick-to");
    connect(m_from,&QDoubleSpinBox::valueChanged,this,[this](double v){setRange(qRound64(v*1000),m_edit.endMs);});
    connect(m_to,&QDoubleSpinBox::valueChanged,this,[this](double v){setRange(m_edit.startMs,qRound64(v*1000));});
    range->addStretch(); m_length=label({},"small"); range->addWidget(m_length);
    m_reset=new Button("undo",{},Button::Ghost,Button::Small); m_reset->setObjectName("quick-reset"); m_reset->setToolTip("Rétablir le clip entier"); range->addWidget(m_reset);
    connect(m_reset,&QPushButton::clicked,this,[this]{setRange(0,m_info.durationMs);});
    auto* quick=new QHBoxLayout; range->addLayout(quick);
    m_around=new Button("cut","Coupe rapide",Button::Secondary,Button::Small); m_around->setObjectName("quick-trim"); quick->addWidget(m_around,1);
    auto* seconds=new ChoiceBox; for(int n:{6,12,20,30,60}) seconds->addItem(QString::number(n)+" s",n); seconds->setCurrentIndex(1); quick->addWidget(seconds);
    connect(m_around,&QPushButton::clicked,this,[this,seconds]{
        auto center=m_at;
        qint64 distance=m_info.durationMs+1;
        for(auto mark:m_bar->flags) if(qAbs(m_at-mark)<distance) { center=mark; distance=qAbs(m_at-mark); }
        const auto kept=around(m_info.durationMs,center,seconds->currentData().toInt()*1000);
        setRange(kept.fromMs,kept.toMs); m_player.seek(kept.fromMs);
    });
    auto* actions=new QHBoxLayout; layout->addLayout(actions);
    auto* classify=new Button("tag","Classer",Button::Ghost);actions->addWidget(classify);
    if(!images){
        auto* flags=new Button("flag","Signets",Button::Ghost);
        flags->setObjectName("review-bookmarks");flags->setToolTip("Ouvrir les signets dans le montage");
        actions->insertWidget(0,flags);
        connect(flags,&QPushButton::clicked,this,[this]{pause();emit bookmarksRequested();});
    }
    connect(classify,&QPushButton::clicked,this,&ReviewPane::classifyRequested);
    auto* open=new Button(images?"crop":"edit",images?"Annoter":"Montage",Button::Primary);open->setObjectName(images?"review-edit-image":"review-edit");
    if(images)top->insertWidget(0,full);
    m_share=new Button(images?"copy":"share",images?"Copier l’image":"Discord",Button::Secondary);
    m_share->setObjectName(images?"review-copy":"review-discord"); actions->addWidget(m_share,1);actions->addWidget(open,1);
    if(images){actions->setObjectName("picture-actions");open->setText("Annoter et recadrer");layout->addStretch();}
    connect(open,&QPushButton::clicked,this,[this]{pause();emit editRequested(m_path);});
    connect(m_share,&QPushButton::clicked,this,[this]{pause();emit shareRequested(m_path);});
    connect(&m_player,&ClipPlayer::changed,this,&ReviewPane::syncPlayer);
    m_wait.setSingleShot(true); m_wait.setInterval(125);
    connect(&m_wait,&QTimer::timeout,this,[this,volumeSlider,mute] {
        if(!isVisible() || m_path.isEmpty()) return;
        if(!volumeSlider->property("initialized").toBool()){
            volumeSlider->setValue(volume?volume():80);
            volumeSlider->setProperty("initialized",true);
        }
        m_player.setVolume(mute->isChecked()?0:volumeSlider->value()/100.);
        m_player.load(m_path);
    });
}
void ReviewPane::resizeEvent(QResizeEvent* event){
    QFrame::resizeEvent(event);
    const bool tight=width()<965;
    if(m_images){
        const bool portrait=height()>=510;
        auto* panel=findChild<QWidget*>("review-tools");
        auto* actions=findChild<QHBoxLayout*>("picture-actions");
        if(actions)actions->setDirection(portrait?QBoxLayout::TopToBottom:QBoxLayout::LeftToRight);
        if(auto* trash=findChild<QPushButton*>("review-trash")){
            trash->setText({});trash->setToolTip("Corbeille");
        }
        m_detail->show();
        if(portrait){
            const int h=std::min(qRound((width()-36)*9./16.),height()-298);
            m_frame->setGeometry(18,18,width()-36,h);
            panel->setGeometry(18,h+38,width()-36,height()-h-54);
        }else{
            const int thumb=std::min(width()/3,width()-475);
            m_frame->setGeometry(16,12,std::max(70,thumb),height()-24);
            panel->setGeometry(thumb+34,12,width()-thumb-50,height()-24);
        }
        return;
    }
    const auto left=std::min(std::clamp(int(width()*.32),150,410),std::max(120,width()-582));
    m_frame->setGeometry(16,12,left,height()-24);
    auto* panel=findChild<QWidget*>("review-tools");
    panel->setGeometry(left+34,12,width()-left-50,height()-24);
    if(auto* b=findChild<QPushButton*>("review-bookmarks"))b->setText(tight?QString():"Signets");
    m_length->setVisible(!tight);
    m_detail->setVisible(!tight);
    if(auto* b=findChild<QPushButton*>("review-compress")){b->setText(tight?QString():"Compresser");b->setToolTip("Compresser");}
    if(auto* b=findChild<QPushButton*>("review-trash")){b->setText(tight?QString():"Corbeille");b->setToolTip("Corbeille");}
    m_around->setText(tight?QString():"Coupe rapide");
}
ReviewPane::~ReviewPane(){ disconnect(&m_player,nullptr,this,nullptr); m_player.close(); }
void ReviewPane::remember() {
    if(ready()) m_places.insert(m_key,new Place{m_at,m_edit.startMs,m_edit.endMs});
}
void ReviewPane::suspend(){
    m_frame->settle.stop();m_wait.stop(); remember();
    m_path.clear(); m_key.clear(); m_info={}; m_edit={}; m_at=0;
    m_player.close(); m_frame->live={};  m_frame->update();
    m_controls->setEnabled(false); m_bar->length=0; m_bar->follow(0,false); m_bar->update();
}
void ReviewPane::pause(){ if(m_player.snapshot().playing) m_player.setPlaying(false); }
void ReviewPane::follow(qint64 at){ if(ready()) m_player.seek(at); }
void ReviewPane::setSharing(bool busy){ for(auto* b:findChildren<QPushButton*>())if(b->objectName()=="review-compress"||b->objectName()=="review-trash")b->setEnabled(!busy); m_sharing=busy; m_share->setEnabled(!busy && (m_images||ready())); }
void ReviewPane::select(QString file,QString key,QString title,QString detail,QImage still){
    m_title->setFullText(title); m_detail->setFullText(detail);
    if(key==m_key && file==m_path && !m_images) return;
    if(file!=m_path || key!=m_key) suspend();
    m_path=file; m_key=key; setSharing(m_sharing);
    m_frame->notice.clear();
    if(m_images) { m_frame->live=still; m_frame->notice=still.isNull() ? QStringLiteral("Aperçu en attente") : QString(); }
    else {
        m_time->setText("— / —"); m_length->clear(); m_frame->notice=QStringLiteral("Ouverture…");
        m_wait.start();
    }
    m_frame->update();
}
void ReviewPane::syncPlayer(){
    if(m_path.isEmpty() || m_images) return;
    auto s=m_player.snapshot();
    if(!s.error.isEmpty()){
        m_frame->notice=s.error; m_frame->update(); m_controls->setEnabled(false); m_share->setEnabled(false); return;
    }
    if(!s.loaded) return;
    if(!ready()){
        m_info=s.info;
        m_edit=defaultEdit(m_info,mix?mix(m_path):TrackMix());
        m_bar->length=m_info.durationMs;
        m_bar->flags=marks?marks(m_path):QList<qint64>();
        m_around->setText(width()<965?QString():m_bar->flags.isEmpty()?"Autour du curseur":"Autour du signet");
        m_around->setToolTip(m_bar->flags.isEmpty()?"Garder la durée choisie autour de la position de lecture":"Garder la durée choisie autour du signet le plus proche");
        if(auto* saved=m_places.object(m_key)){
            m_edit.startMs=saved->start; m_edit.endMs=saved->end; m_at=saved->at;
            if(!validateEdit(m_info,m_edit).isEmpty()) {m_edit=defaultEdit(m_info,mix?mix(m_path):TrackMix()); m_at=0;}
        }
        m_player.setEdit(m_edit);
        if(m_at) m_player.seek(m_at);
        m_controls->setEnabled(true); setSharing(m_sharing);
        refreshRange();
    } else m_at=s.positionMs;
    if(!s.image.isNull() && s.image.cacheKey()!=m_frame->live.cacheKey()){
        m_frame->live=s.image; m_frame->notice.clear(); m_frame->update();
    }
    m_play->setIconName(s.playing?"pause":"play");
    if(m_time->property("shownSecond").toLongLong()!=m_at/1000 || m_time->text().startsWith("—")){
        m_time->setProperty("shownSecond",m_at/1000);
        m_time->setText(timeText(m_at).section('.',0,0)+" / "+timeText(m_info.durationMs).section('.',0,0));
    }
    m_bar->follow(m_at,s.playing && !s.loading);
}
void ReviewPane::setRange(qint64 from,qint64 to){
    if(!ready()) return;
    const auto duration=m_info.durationMs;
    const bool startChanged=from!=m_edit.startMs;
    const auto minimum=qMin<qint64>(50,duration);
    to=qBound<qint64>(minimum,to,duration);
    from=qBound<qint64>(0,from,to-minimum);
    m_edit.startMs=from; m_edit.endMs=to;
    pause(); m_player.setEdit(m_edit);
    m_player.seek(startChanged || !trimmed() ? from : qMax(from,to-40));
    refreshRange();
}
void ReviewPane::refreshRange(){
    const QSignalBlocker first(m_from),last(m_to);
    m_from->setRange(0,qMax(0.,(m_edit.endMs-50)/1000.));
    m_to->setRange(qMin(m_edit.startMs+50,m_info.durationMs)/1000.,m_info.durationMs/1000.);
    m_from->setValue(m_edit.startMs/1000.); m_to->setValue(m_edit.endMs/1000.);
    m_bar->setToolTip(QStringLiteral("Début %1 · Fin %2 · Faites glisser les poignées").arg(timeText(m_edit.startMs),timeText(m_edit.endMs)));
    m_bar->from=m_edit.startMs; m_bar->to=m_edit.endMs; m_bar->update();
    m_length->setText(QString::number((m_edit.endMs-m_edit.startMs)/1000.,'f',2).replace('.',',')+" s");
    m_length->setToolTip("Durée conservée : "+timeText(m_edit.endMs-m_edit.startMs));
    m_reset->setEnabled(trimmed());
    m_share->setText("Discord");m_share->setToolTip(trimmed()?"Exporter l’extrait pour Discord":"Exporter le clip pour Discord");
}
}
