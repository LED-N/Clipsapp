#include "whats_new.h"
#include "panorama.h"
#include <QPainterPath>
#include <QShortcut>
#include <cmath>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
namespace clipsapp {
QString inlineMarkdown(const QString& text) {
    QString html = text.toHtmlEscaped();
    // French spacing: a colon or a guillemet never starts or ends a line alone.
    for (const auto& [from, to] : std::initializer_list<std::pair<const char*, const char*>>{{"« ", "«&nbsp;"}, {" »", "&nbsp;»"}, {" :", "&nbsp;:"}, {" ;", "&nbsp;;"}, {" ?", "&nbsp;?"}, {" !", "&nbsp;!"}})
        html.replace(QString::fromUtf8(from), QString::fromUtf8(to));
    static const QRegularExpression code(QStringLiteral("`([^`]+)`")), strong(QStringLiteral("\\*\\*(.+?)\\*\\*")), link(QStringLiteral("\\[([^\\]]+)\\]\\(([^)\\s]+)\\)"));
    html.replace(code, QStringLiteral("<span style=\"font-family: Consolas, monospace; background-color: {chip}; color: {text};\">&nbsp;\\1&nbsp;</span>"));
    html.replace(strong, QStringLiteral("<b style=\"color: {text};\">\\1</b>"));
    html.replace(link, QStringLiteral("<a style=\"color: {accent}; text-decoration: none;\" href=\"\\2\">\\1</a>"));
    return themed(html);
}
namespace {
class Cover final:public QWidget{
public:
    QImage still;
    explicit Cover(QImage art):still(std::move(art)){setMinimumHeight(265);}
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.setRenderHints(QPainter::Antialiasing|QPainter::SmoothPixmapTransform);
        QPainterPath edge;edge.addRoundedRect(QRectF(rect()).adjusted(.5,.5,-.5,-.5),18,18);p.setClipPath(edge);
        auto bg=tk::mix(tk::window,tk::accent,.115);
        p.fillPath(edge,bg);
        const int half=width()/2;
        QRectF scene(width()*.39,0,width()*.61,height());
        if(!still.isNull()){
            QSizeF enlarged=still.size();enlarged.scale(scene.size(),Qt::KeepAspectRatioByExpanding);
            QRectF dst(QPointF(),enlarged);dst.moveCenter(scene.center());p.drawImage(dst,still);
        }
        else {
            QRadialGradient light(width()*.84,height()*.23,width()*.5);
            light.setColorAt(0,tk::mix(tk::accent,tk::info,.4));light.setColorAt(1,tk::surface);
            p.fillRect(scene,light);
        }
        QLinearGradient fade(0,0,width(),0);
        fade.setColorAt(0,bg);fade.setColorAt(.42,bg);bg.setAlpha(224);fade.setColorAt(.5,bg);bg.setAlpha(16);fade.setColorAt(.76,bg);p.fillPath(edge,fade);
        const int w=std::min(464,half-62);
        p.translate(width()-w-32,height()-128);
        p.setPen(QColor(255,255,255,55));p.setBrush(QColor(9,13,16,232));p.drawRoundedRect(QRect(0,0,w,101),13,13);
        p.setPen(Qt::NoPen);int count=std::max(3,(w-22)/38);double cell=(w-22.)/count;
        for(int i=0;i<count;++i){
            QRectF tile(12+cell*i,12,cell-2,34);QPainterPath clip;clip.addRoundedRect(tile,4,4);
            p.save();p.setClipPath(clip);p.fillRect(tile,tk::accentSoft);
            if(!still.isNull())p.drawImage(tile,still,QRectF(still.width()*.5*i/count,0,still.width()*.48,still.height()));
            p.restore();
        }
        for(int row=0;row<2;++row){
            p.setPen(QPen(row?tk::track(1):tk::accent,1.35));
            for(int i=13;i<w-11;i+=2){int h=1+int(7*std::abs(std::sin(i*.042+row)*std::cos(i*.29+row)));int y=61+20*row;p.drawLine(i,y-h,i,y+h);}
        }
        p.setBrush(Qt::NoBrush);p.setPen(QPen(tk::accent,2));p.drawRoundedRect(QRect(w/4,9,w/2,84),5,5);
        p.setPen(QPen(Qt::white,1.4));p.drawLine(w*.58,6,w*.58,97);
    }
};
QLabel* type(const QString& text,int size,int weight=QFont::Normal,bool wrap=false) {
    auto* out=label(text,"",wrap);out->setFont(uiFont(size,weight));return out;
}
void retire(QWidget* w){if(w){w->hide();w->deleteLater();}}
}
JournalPage::JournalPage(QWidget* parent):QWidget(parent),versions(bundledChangelog()){
    setObjectName("whats-new");
    auto* across=new QHBoxLayout(this);across->setContentsMargins(0,0,0,0);across->setSpacing(0);
    auto* side=new QFrame;side->setObjectName("version-rail");side->setFixedWidth(260);
    setThemedStyleSheet(side,"QFrame#version-rail{background:{header};border-right:1px solid {line};}");
    auto* nav=new QVBoxLayout(side);nav->setContentsMargins(17,32,17,28);nav->setSpacing(10);
    nav->addWidget(type("Versions",26,QFont::Bold));nav->addSpacing(12);nav->addWidget(caption("Sur ce PC"));
    for(int i=0;i<versions.size();++i){
        bool here=versions[i].version==QStringLiteral(CLIPSAPP_VERSION);
        if(i==1){nav->addSpacing(5);nav->addWidget(separator());nav->addWidget(caption("Précédentes"));}
        auto* b=new Button(here?"ok":"history","v"+versions[i].version+(here?"      Installée":""),Button::Ghost,Button::Large);
        b->setObjectName("release-"+versions[i].version);b->setSpread(true);b->setCheckable(true);b->setFixedHeight(46);
        nav->addWidget(b);choices<<b;
        connect(b,&QPushButton::clicked,this,[this,i]{motion::reveal(scroll);openVersion(i);});
    }
    nav->addStretch();
    auto* back=new Button("back","Retour aux clips",Button::Secondary,Button::Large);nav->addWidget(back);
    connect(back,&QPushButton::clicked,this,[this]{emit navigate(0);});
    across->addWidget(side);scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
    scroll->setObjectName("whats-new-scroll");scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);across->addWidget(scroll,1);
    auto* esc=new QShortcut(Qt::Key_Escape,this);esc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(esc,&QShortcut::activated,this,[this]{emit navigate(-1);});
}
void JournalPage::openInstalled(const QImage& cover,const QString& from) {
    artwork=cover;previous=from;
    int current=0;for(int i=0;i<versions.size();++i)if(versions[i].version==QStringLiteral(CLIPSAPP_VERSION))current=i;
    openVersion(current);
}
void JournalPage::openVersion(int index) {
    if(index<0||index>=versions.size())return;
    release=index;const auto& version=versions[index];
    for(int i=0;i<choices.size();++i){choices[i]->setChecked(i==index);choices[i]->setTextColor(i==index?tk::accent:tk::text);}
    sections=parseReleaseNotes(version.notes);
    for(auto& group:sections)for(auto& para:group.paragraphs){NoteItem item;item.text=para;group.items.append(item);}
    section=sections.size()>1&&sections[1].title.contains("Amélioration")?1:0;part=0;
    retire(scroll->takeWidget());details=nullptr;
    auto* body=new QWidget;page=new QVBoxLayout(body);page->setContentsMargins(36,34,36,32);page->setSpacing(19);
    auto* top=new QHBoxLayout;top->setSpacing(20);page->addLayout(top);
    top->addWidget(type("Journal des versions",33,QFont::Bold));top->addWidget(new Tag("v"+version.version,Tag::Ok));
    top->addStretch();auto* close=new Button("x",QString());close->setObjectName("whats-new-close");close->setToolTip("Fermer le journal · Échap");top->addWidget(close);
    connect(close,&QPushButton::clicked,this,[this]{emit navigate(-1);});
    if(!previous.isEmpty()&&version.version==QStringLiteral(CLIPSAPP_VERSION))
        page->addWidget(label("Mise à jour installée, à la place de la version "+previous+".","t2"));
    const auto story=journalStory(version.version);
    auto* hero=new Cover(artwork);page->addWidget(hero);
    auto* row=new QHBoxLayout(hero);row->setContentsMargins(34,24,16,24);auto* left=new QVBoxLayout;left->setSpacing(14);row->addLayout(left,5);row->addStretch(4);
    auto* lead=new QHBoxLayout;lead->addWidget(new IconLabel(story.glyph,tk::accent,20));auto* cap=caption("À la une");setThemedStyleSheet(cap,"color:{accent};");lead->addWidget(cap);lead->addStretch();left->addLayout(lead);
    left->addWidget(type(story.name,30,QFont::Bold,true));auto* intro=type(story.summary,16,QFont::Normal,true);left->addWidget(intro);left->addStretch();
    auto* go=new Button("arrow",story.action,Button::Primary,Button::Large);go->setObjectName("journal-action");go->setMinimumWidth(222);left->addWidget(go,0,Qt::AlignLeft);
    connect(go,&QPushButton::clicked,this,[this,story]{emit navigate(story.target);});
    if(version.version=="1.0.0") {
        auto* highlights=new QHBoxLayout;highlights->setSpacing(16);page->addLayout(highlights);
        const auto feature=[&](QString glyph,QString title,QString detail,int dest){
            auto* b=new QPushButton;b->setObjectName("story-"+glyph);b->setCursor(Qt::PointingHandCursor);
            setThemedStyleSheet(b,"QPushButton{background:{surface};border:1px solid {line};border-radius:16px;}QPushButton:hover{border-color:{accent};}");
            auto* v=new QVBoxLayout(b);v->setContentsMargins(18,16,18,16);v->setSpacing(12);
            auto* h=new QHBoxLayout;h->addWidget(new IconLabel(glyph,tk::accent,19));h->addWidget(type(title,17,QFont::DemiBold,true),1);h->addWidget(new IconLabel("arrow",tk::text2,16));v->addLayout(h);
            auto* desc=label(detail,"t2",true);desc->setFont(uiFont(14));v->addWidget(desc,1);
            b->setAccessibleName(title);b->setMinimumHeight(112);b->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
            for(auto* child:b->findChildren<QWidget*>())child->setAttribute(Qt::WA_TransparentForMouseEvents);
            highlights->addWidget(b,1);connect(b,&QPushButton::clicked,this,[this,dest]{emit navigate(dest);});
        };
        feature("flag","Signets","Marquez un instant en pleine partie.",27);
        feature("wave","Réduction du bruit","Atténuez le souffle par piste.",7);
        feature("export","Export sans perte","Gardez l’image si le début reste intact.",3);
    }
    page->addStretch();refreshDetails();scroll->setWidget(body);body->setAutoFillBackground(false);
    scroll->verticalScrollBar()->setValue(0);
}
void JournalPage::refreshDetails(){
    if(sections.isEmpty())return;
    if(details){page->removeWidget(details);retire(details);}
    details=new QWidget;page->insertWidget(page->count()-1,details);
    auto* rows=new QVBoxLayout(details);rows->setContentsMargins(0,0,0,0);rows->setSpacing(0);
    auto* tabs=new QHBoxLayout;rows->addLayout(tabs);tabs->setSpacing(8);
    for(int i=0;i<sections.size();++i){
        auto* button=new Button(sections[i].title+"   "+QString::number(sections[i].items.size()),Button::Ghost);
        button->setCheckable(true);button->setChecked(i==section);button->setTextColor(i==section?tk::accent:tk::text2);
        button->setObjectName("notes-tab-"+QString::number(i));button->setFixedHeight(40);tabs->addWidget(button);
        connect(button,&QPushButton::clicked,this,[this,i]{section=i;part=0;refreshDetails();});
    }
    tabs->addStretch();
    const auto& group=sections[section];const int pages=std::max(1,(int(group.items.size())+3)/4);
    tabs->addWidget(type(QString("%1  /  %2").arg(part+1).arg(pages),14,QFont::Medium));tabs->addSpacing(16);
    for(int step:{-1,1}){
        auto* b=new Button(step<0?"prev":"next",QString());b->setEnabled(part+step>=0&&part+step<pages);
        b->setToolTip(step<0?"Page précédente":"Page suivante");tabs->addWidget(b);
        connect(b,&QPushButton::clicked,this,[this,step]{part+=step;refreshDetails();});
    }
    rows->addSpacing(14);
    for(int i=part*4;i<group.items.size()&&i<part*4+4;++i){
        const auto& item=group.items[i];rows->addWidget(separator());
        auto* line=new QHBoxLayout;line->setContentsMargins(12,13,12,13);line->setSpacing(18);
        if(!item.lead.isEmpty()){auto* key=type(item.lead,15,QFont::DemiBold,true);line->addWidget(key,1,Qt::AlignTop);}
        auto html=inlineMarkdown(item.text);
        for(const auto& note:item.details)html+="<br>• "+inlineMarkdown(note);
        if(!item.where.isEmpty())html+="<br>"+inlineMarkdown(item.where);
        auto* text=label(html,"t2",true);text->setTextFormat(Qt::RichText);text->setFont(uiFont(15));
        line->addWidget(text,4);rows->addLayout(line);
    }
}
}
