#include "panorama.h"
#include <QStorageInfo>
#include <QDesktopServices>
#include <QUrl>
#include <QPropertyAnimation>
#include "library_page.h"
#include "review_pane.h"
#include <QComboBox>
#include <QSplitter>
#include <QTimer>
#include <QShowEvent>
#include "clip_list.h"
#include "thumbnail_cache.h"
#include "widgets.h"
#include <QApplication>
#include <QDir>
#include <QHBoxLayout>
#include <QPainterPath>
#include <QScrollArea>
#include <QWheelEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QShortcut>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <algorithm>

namespace clipsapp {
namespace {
class SearchField final : public QWidget {
public:
    explicit SearchField(QLineEdit* field) : m_field(field) {
        setFixedHeight(40); setAttribute(Qt::WA_Hover); setCursor(Qt::IBeamCursor);
        auto* layout = new QHBoxLayout(this); layout->setContentsMargins(34, 0, 10, 0); layout->addWidget(field);
        field->setProperty("bare", true); field->installEventFilter(this); setFocusProxy(field);
        connect(field, &QLineEdit::textChanged, this, [this] { update(); });
    }
protected:
    bool eventFilter(QObject* watched, QEvent* event) override { if (event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut) update(); return QWidget::eventFilter(watched, event); }
    void mousePressEvent(QMouseEvent*) override { m_field->setFocus(Qt::MouseFocusReason); }
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this); painter.setRenderHint(QPainter::Antialiasing); const bool focus = m_field->hasFocus();
        painter.setPen(QPen(focus ? tk::accent : underMouse() ? tk::control : tk::lineStrong, focus ? 2 : 1)); painter.setBrush(tk::field);
        const double inset = focus ? 1 : 0.5; painter.drawRoundedRect(QRectF(rect()).adjusted(inset, inset, -inset, -inset), 11, 11);
        paintIcon(painter, QStringLiteral("search"), QRectF(10, 12, 16, 16), tk::text2);
        if (m_field->text().isEmpty() && !focus && width() >= 280) { const auto size = kbdSize(QStringLiteral("Ctrl F")); paintKbd(painter, QRectF(width() - 10 - size.width(), 11, size.width(), 18), QStringLiteral("Ctrl F"), tk::text3); }
    }
private:
    QLineEdit* m_field;
};
class SuggestionDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex& index) const override { return {200, index.data(Qt::UserRole + 2).toInt() == 2 ? 44 : 35}; }
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        painter->save(); painter->setRenderHint(QPainter::Antialiasing); const int kind = index.data(Qt::UserRole + 2).toInt(); QRectF row = QRectF(option.rect).adjusted(0, 0, 0, -1);
        if (kind == 2) { painter->fillRect(QRectF(row.left() + 6, row.top() + 4, row.width() - 12, 1), tk::line); row.setTop(row.top() + 9); }
        if (option.state & (QStyle::State_Selected | QStyle::State_MouseOver)) { painter->setPen(Qt::NoPen); painter->setBrush(tk::selected); painter->drawRoundedRect(row, 6, 6); }
        paintIcon(*painter, kind == 0 ? QStringLiteral("tag") : kind == 1 ? QStringLiteral("plus") : QStringLiteral("undo"), QRectF(row.left() + 10, row.center().y() - 8, 16, 16), tk::text2);
        painter->setFont(uiFont(13)); painter->setPen(tk::text); const auto note = index.data(Qt::UserRole + 1).toString();
        painter->drawText(row.adjusted(36, 0, -10, 0), Qt::AlignVCenter | Qt::AlignLeft, QFontMetrics(painter->font()).elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, int(row.width() - 46 - (note.isEmpty() ? 0 : 70))));
        if (!note.isEmpty()) { painter->setFont(uiFont(12)); painter->setPen(tk::text3); painter->drawText(row.adjusted(36, 0, -10, 0), Qt::AlignVCenter | Qt::AlignRight, note); }
        painter->restore();
    }
};
class KbdHint final : public QWidget {
public:
    explicit KbdHint(const QString& keys) : m_keys(keys) { setFixedSize(kbdSize(keys)); }
protected:
    void paintEvent(QPaintEvent*) override { QPainter painter(this); paintKbd(painter, rect(), m_keys, tk::text3); }
private:
    QString m_keys;
};
class PartialBox final : public QWidget {
public:
    PartialBox() { setFixedSize(18, 18); }
protected:
    void paintEvent(QPaintEvent*) override { QPainter painter(this); Toggle::paintBox(painter, rect(), true, true); }
};
QString clipCount(int count, bool images = false) { return QStringLiteral("%1 %2%3").arg(count).arg(images ? QStringLiteral("screenshot") : QStringLiteral("clip"), count > 1 ? QStringLiteral("s") : QString()); }
QStringList sortNames() { return {QStringLiteral("Plus récents"), QStringLiteral("Plus anciens"), QStringLiteral("Nom, de A à Z"), QStringLiteral("Plus lourds"), QStringLiteral("Nom, de Z à A"), QStringLiteral("Plus légers"), QStringLiteral("Plus longs"), QStringLiteral("Plus courts")}; }
// A filter of the library, as a pill: its name, and how many it holds.
class ChipButton final : public QPushButton {
public:
    QString glyph, count;QIcon game;
    ChipButton(QString title,int n,QString icon):QPushButton(title),glyph(icon),count(QString::number(n)){
        setFixedHeight(icon.isEmpty()?45:42);setCursor(Qt::PointingHandCursor);setCheckable(true);setToolTip(title);
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    }
    QSize minimumSizeHint() const override{return {100,41};}
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        if(underMouse()||isChecked()){p.setPen(Qt::NoPen);p.setBrush(isChecked()?tk::accentSoft:tk::raised);p.drawRoundedRect(rect(),11,11);}
        QColor tint=isChecked()?tk::accent:tk::text;
        if(!game.isNull()){
            p.save();QPainterPath clip;clip.addRoundedRect(QRectF(13,8,28,28),7,7);
            p.setClipPath(clip);p.setRenderHint(QPainter::SmoothPixmapTransform);game.paint(&p,QRect(13,8,28,28));p.restore();
        }
        else if(glyph.isEmpty()){
            auto hue=QColor::fromHsv(qHash(text())%360,138,220);
            p.setPen(Qt::NoPen);p.setBrush(hue.darker(165));p.drawRoundedRect(13,8,28,28,7,7);
            p.setFont(uiFont(12,QFont::Bold));p.setPen(Qt::white);p.drawText(QRect(13,8,28,28),Qt::AlignCenter,text().left(1).toUpper());
        }else paintIcon(p,glyph,QRectF(14,11,20,20),tint);
        p.setFont(uiFont(glyph.isEmpty()?14:15,isChecked()?QFont::DemiBold:QFont::Medium));p.setPen(tint);
        int pad=glyph.isEmpty()?49:43;
        if(glyph.isEmpty() && p.fontMetrics().horizontalAdvance(text())>width()-pad-34) p.setFont(uiFont(13));
        p.drawText(rect().adjusted(pad,0,-34,0),Qt::AlignVCenter|Qt::AlignLeft,p.fontMetrics().elidedText(text(),Qt::ElideRight,width()-pad-34));
        p.setFont(uiFont(14));p.setPen(isChecked()?tint:tk::text3);p.drawText(rect().adjusted(0,0,-10,0),Qt::AlignVCenter|Qt::AlignRight,count);
    }
};
class HeadButton final : public QPushButton {
public:
    HeadButton(const QString& text, bool right) : QPushButton(text), m_right(right) { setAttribute(Qt::WA_Hover); setCursor(Qt::PointingHandCursor); setFixedHeight(28); setFocusPolicy(Qt::TabFocus); setAccessibleName(QStringLiteral("Trier par ") + text.toLower()); }
    // 0: the list is not sorted by this column; 1: largest first; 2: smallest first.
    void setOrder(int order) { if (order == m_order) return; m_order = order; update(); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this); const bool on = m_order != 0; const auto font = uiFont(12, on ? QFont::DemiBold : QFont::Normal); painter.setFont(font); const QColor color = on || underMouse() ? tk::text : tk::text3; painter.setPen(color);
        const int textWidth = QFontMetrics(font).horizontalAdvance(text()); const double x = m_right ? width() - textWidth - (on ? 15 : 0) : 0;
        painter.drawText(QRectF(x, 0, textWidth + 2, height()), Qt::AlignVCenter | Qt::AlignLeft, text());
        if (on) paintIcon(painter, m_order == 1 ? QStringLiteral("down") : QStringLiteral("up"), QRectF(x + textWidth + 3, (height() - 12) / 2.0, 12, 12), color);
    }
private:
    bool m_right; int m_order = 0;
};
}

ClassifyPopup::ClassifyPopup(QWidget* parent) : QFrame(parent) {
    setObjectName("classify-popup"); setFixedWidth(316); hide();
    setThemedStyleSheet(this, QStringLiteral("QFrame#classify-popup { background: {raised}; border: 1px solid {lineHover}; border-radius: 10px; } QListWidget { background: transparent; border: none; }"));
    auto* layout = new QVBoxLayout(this); layout->setContentsMargins(1, 1, 1, 1); layout->setSpacing(0);
    auto* top = new QVBoxLayout; top->setContentsMargins(13, 13, 13, 10); top->setSpacing(10); m_title = label({}, "bold"); top->addWidget(m_title);
    m_field = new QLineEdit; m_field->setObjectName("classify-game"); m_field->setMaxLength(80); m_field->setPlaceholderText(QStringLiteral("Nom du jeu")); m_field->addAction(icon(QStringLiteral("tag")), QLineEdit::LeadingPosition);
    top->addWidget(m_field); layout->addLayout(top);
    m_list = new QListWidget; m_list->setItemDelegate(new SuggestionDelegate(m_list)); m_list->setFrameShape(QFrame::NoFrame); m_list->setMouseTracking(true); m_list->setFocusPolicy(Qt::NoFocus);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff); m_list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff); m_list->setContentsMargins(0, 0, 0, 0);
    auto* listHost = new QHBoxLayout; listHost->setContentsMargins(5, 0, 5, 6); listHost->addWidget(m_list); layout->addLayout(listHost);
    layout->addWidget(separator());
    auto* bottom = new QHBoxLayout; bottom->setContentsMargins(13, 10, 13, 11); bottom->setSpacing(8); m_note = label({}, "small"); m_note->setObjectName("classify-note"); bottom->addWidget(m_note, 1); bottom->addWidget(new KbdHint(QStringLiteral("Entrée")));
    layout->addLayout(bottom);
    m_field->installEventFilter(this);
    connect(m_field, &QLineEdit::textChanged, this, [this] { refill(); });
    connect(m_list, &QListWidget::itemClicked, this, [this] { accept(); });
}
void ClassifyPopup::open(int clipCount, const QList<QPair<QString, int>>& games, const QString& current, const QPoint& anchor) {
    const auto* page = qobject_cast<const LibraryPage*>(parentWidget()); m_images = page && page->kind() == LibraryPage::Screenshots;
    m_title->setText(QStringLiteral("Classer ") + ::clipsapp::clipCount(clipCount, m_images)); m_games = games; m_anchor = anchor;
    m_note->setText(clipCount > 1 ? QStringLiteral("Les fichiers vont dans le dossier du jeu.") : QStringLiteral("Le fichier va dans le dossier du jeu."));
    { QSignalBlocker blocker(m_field); m_field->setText(current); }
    refill(); show(); raise(); m_field->setFocus(Qt::PopupFocusReason); m_field->selectAll(); qApp->installEventFilter(this);
}
void ClassifyPopup::hideEvent(QHideEvent* event) { qApp->removeEventFilter(this); QFrame::hideEvent(event); }
void ClassifyPopup::refill() {
    const auto text = m_field->text().trimmed(); m_list->clear(); bool exact = false; int shown = 0;
    const auto add = [this](const QString& title, const QString& game, const QString& note, int kind) { auto* item = new QListWidgetItem(title, m_list); item->setData(Qt::UserRole, game); item->setData(Qt::UserRole + 1, note); item->setData(Qt::UserRole + 2, kind); };
    for (const auto& game : m_games) {
        if (game.first.compare(text, Qt::CaseInsensitive) == 0) exact = true;
        if (shown < 6 && (text.isEmpty() || game.first.contains(text, Qt::CaseInsensitive))) { add(game.first, game.first, clipCount(game.second, m_images), 0); ++shown; }
    }
    if (!text.isEmpty() && !exact) add(QStringLiteral("Créer « %1 »").arg(text), text, {}, 1);
    add(QStringLiteral("Revenir au dossier d'origine"), {}, {}, 2);
    // What is typed wins: an exact name first, otherwise the first suggestion, otherwise the new name.
    int preferred = 0; for (int row = 0; row < m_list->count(); ++row) if (m_list->item(row)->data(Qt::UserRole + 2).toInt() != 2 && m_list->item(row)->data(Qt::UserRole).toString().compare(text, Qt::CaseInsensitive) == 0) preferred = row;
    m_list->setCurrentRow(preferred);
    int listHeight = 0; for (int row = 0; row < m_list->count(); ++row) listHeight += m_list->sizeHintForRow(row);
    // The list sits in a layout of its own, which only counts its new height again once the whole is laid
    // out: sized before that, the popup kept the height of the previous list, and its foot ran over the games.
    m_list->setFixedHeight(listHeight + 2); layout()->activate(); resize(width(), layout()->totalSizeHint().height()); move(m_anchor.x() - width(), m_anchor.y() - height());
}
void ClassifyPopup::accept() {
    const auto* item = m_list->currentItem(); if (!item) return;
    const auto game = item->data(Qt::UserRole + 2).toInt() == 2 ? QString() : item->data(Qt::UserRole).toString(); hide(); emit chosen(game);
}
bool ClassifyPopup::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_field && event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Return || key == Qt::Key_Enter) { accept(); return true; }
        if (key == Qt::Key_Escape) { hide(); return true; }
        if (key == Qt::Key_Down || key == Qt::Key_Up) { const int count = m_list->count(); if (count) m_list->setCurrentRow((m_list->currentRow() + (key == Qt::Key_Down ? 1 : count - 1)) % count); return true; }
    } else if (event->type() == QEvent::MouseButtonPress && isVisible()) {
        auto* target = qobject_cast<QWidget*>(watched);
        if (target && target != this && !isAncestorOf(target) && target->window() == window()) hide();
    }
    return QFrame::eventFilter(watched, event);
}

LibraryPage::LibraryPage(ThumbnailCache* cache, Kind kind, QWidget* parent) : QWidget(parent), m_kind(kind), m_cache(cache) {
    const bool images = kind == Screenshots;
    setObjectName(images ? "screenshots-page" : "library-page");
    auto* root=new QHBoxLayout(this);root->setContentsMargins(0,0,0,0);root->setSpacing(0);
    auto* side=new QFrame;side->setObjectName("library-sidebar");m_side=side;side->setFixedWidth(232);
    setThemedStyleSheet(side,"QFrame#library-sidebar {background:qlineargradient(x1:0,y1:0,x2:0.6,y2:1,stop:0 {header},stop:0.55 {rail},stop:1 {header}); border-right:1px solid {line};}");
    root->addWidget(side);auto* layout = new QVBoxLayout;root->addLayout(layout,1); layout->setContentsMargins(0,0,0,0); layout->setSpacing(0);
    auto* head = new QHBoxLayout; head->setContentsMargins(34, 24, 34, 17); head->setSpacing(12);
    m_heading=new QWidget;auto* titles = new QHBoxLayout(m_heading); titles->setContentsMargins(0,0,0,0); titles->setSpacing(18); m_title = label(images ? QStringLiteral("Tous les screenshots") : QStringLiteral("Tous les clips"), "title"); m_subtitle = label({}, "t2"); m_subtitle->setObjectName(images ? "screenshots-summary" : "library-summary");
    m_title->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);
    m_subtitle->setFont(uiFont(13,QFont::Medium));m_subtitle->setFixedHeight(26);
    setThemedStyleSheet(m_subtitle,"background:{raised};border-radius:11px;padding:0 10px;color:{text2};");
    titles->addWidget(m_title);titles->addWidget(m_subtitle);titles->addStretch();
    head->addWidget(m_heading, 1);
    m_searchField = new QLineEdit; m_searchField->setObjectName(images ? "screenshots-search" : "library-search"); m_searchField->setPlaceholderText(images ? QStringLiteral("Rechercher un screenshot ou un jeu") : QStringLiteral("Rechercher un clip, un jeu ou un signet…")); m_searchField->setClearButtonEnabled(false);
    m_search = new SearchField(m_searchField); m_search->setFixedWidth(300); head->addWidget(m_search);
    m_sortButton = new Button(QStringLiteral("sort"), QStringLiteral("Plus récents")); m_sortButton->setObjectName("library-sort"); m_sortButton->setTrailingIcon(QStringLiteral("down")); m_sortButton->setSpread(true); m_sortButton->setFixedWidth(156); head->addWidget(m_sortButton);
    layout->addLayout(head);

    m_listHost = new QWidget; auto* host = new QVBoxLayout(m_listHost); host->setContentsMargins(26, 0, 10, 0); host->setSpacing(0);
    m_stack = new QStackedWidget; buildViews(layout, head);
    m_list = new ClipListView; m_list->setObjectName(images ? "screenshot-library" : "clip-library"); m_rows = new LibraryRowDelegate(m_list, cache); m_rows->setImages(images); m_list->setRowDelegate(m_rows); m_stack->addWidget(m_list);
    m_cards = new LibraryGridDelegate(m_list, cache); m_cards->setImages(images); m_rows->setDense(true); m_list->viewport()->installEventFilter(this); m_title->setFont(uiFont(29, QFont::Bold));

    m_empty = new QWidget; auto* emptyLayout = new QVBoxLayout(m_empty); emptyLayout->setContentsMargins(24, 24, 24, 24); emptyLayout->setSpacing(0); emptyLayout->addStretch();
    m_keys = new Keycaps(nullptr, true); m_keys->setEmptyText(QStringLiteral("Aucun raccourci choisi · Réglages → Capture")); emptyLayout->addWidget(m_keys, 0, Qt::AlignHCenter); emptyLayout->addSpacing(24);
    auto* emptyTitle = label(images ? QStringLiteral("Aucun screenshot pour l'instant") : QStringLiteral("Aucun clip pour l'instant")); emptyTitle->setFont(uiFont(20, QFont::Bold)); emptyTitle->setAlignment(Qt::AlignCenter); emptyLayout->addWidget(emptyTitle); emptyLayout->addSpacing(8);
    m_emptyText = label({}, "t2", true); m_emptyText->setFont(uiFont(14)); m_emptyText->setAlignment(Qt::AlignCenter); m_emptyText->setFixedWidth(520); emptyLayout->addLayout(centered(m_emptyText)); emptyLayout->addSpacing(22);
    auto* emptyActions = new QHBoxLayout; emptyActions->setSpacing(8); emptyActions->addStretch();
    m_startReplay = new Button(QStringLiteral("rec"), QStringLiteral("Démarrer le replay"), Button::Primary, Button::Large); m_startReplay->setObjectName("empty-start-replay"); emptyActions->addWidget(m_startReplay);
    auto* chooseFolder = new Button(QStringLiteral("folder"), QStringLiteral("Choisir un autre dossier"), Button::Secondary, Button::Large); chooseFolder->setObjectName("empty-choose-folder"); emptyActions->addWidget(chooseFolder); emptyActions->addStretch();
    emptyLayout->addLayout(emptyActions); emptyLayout->addSpacing(18);
    auto* formats = label(images ? QStringLiteral("Les images PNG, JPEG, WebP et BMP déposées dans le dossier « Screenshots » apparaissent aussi ici.") : QStringLiteral("Les vidéos MP4, MKV, WebM, MOV et AVI déposées dans ce dossier apparaissent aussi ici."), "small3"); formats->setAlignment(Qt::AlignCenter); emptyLayout->addWidget(formats); emptyLayout->addStretch();
    m_stack->addWidget(m_empty);
    // A screenshot is taken from a game, not from here: the empty list only says how.
    if (images) { m_startReplay->hide(); chooseFolder->hide(); m_startReplay->setObjectName("screenshots-empty-start"); chooseFolder->setObjectName("screenshots-empty-folder"); m_emptyText->setText(QStringLiteral("Pendant une partie, appuyez sur ce raccourci : l'image de l'écran arrive ici, en qualité native. Le bouton Screenshot de l'éditeur y range aussi l'image d'un clip.")); }

    m_noMatch = new QWidget; auto* noMatch = new QVBoxLayout(m_noMatch); noMatch->setSpacing(12); noMatch->addStretch();
    auto* noMatchTitle = label(images ? QStringLiteral("Aucun screenshot ne correspond") : QStringLiteral("Aucun clip ne correspond")); noMatchTitle->setFont(uiFont(16, QFont::Bold)); noMatchTitle->setAlignment(Qt::AlignCenter); noMatch->addWidget(noMatchTitle);
    auto* clearSearch = new Button(QStringLiteral("Réinitialiser les filtres")); noMatch->addWidget(clearSearch, 0, Qt::AlignHCenter); noMatch->addStretch(); m_stack->addWidget(m_noMatch);

    m_bar = card("bar"); m_bar->setParent(this); m_bar->setObjectName("library-selection-bar"); m_bar->setFixedHeight(56); m_bar->hide();
    auto* bar = new QHBoxLayout(m_bar); bar->setContentsMargins(16, 0, 10, 0); bar->setSpacing(8);
    auto* clear = new Button(QStringLiteral("x"), QString(), Button::Ghost); clear->setToolTip(QStringLiteral("Tout désélectionner (Échap)")); clear->setAccessibleName(QStringLiteral("Tout désélectionner"));
    auto* barTexts = new QVBoxLayout; barTexts->setSpacing(0); barTexts->setContentsMargins(4, 0, 0, 0); m_barTitle = label({}, "bold"); m_barTitle->setObjectName("library-selection-count"); m_barDetail = label({}, "small");
    auto* dragLine = new QHBoxLayout; dragLine->setSpacing(4); dragLine->addWidget(new IconLabel(QStringLiteral("grip"), tk::text2, 14)); dragLine->addWidget(m_barDetail, 1);
    barTexts->addStretch(); barTexts->addWidget(m_barTitle); barTexts->addLayout(dragLine); barTexts->addStretch();
    bar->addWidget(new PartialBox); bar->addLayout(barTexts); bar->addStretch();
    m_classify = new Button(QStringLiteral("tag"), QStringLiteral("Classer…")); m_classify->setObjectName("classify-clip"); bar->addWidget(m_classify);
    m_share = new Button(QStringLiteral("compress"), QStringLiteral("Compresser")); m_share->setObjectName("compress-library-selection"); m_share->setToolTip(tip(QStringLiteral("Compresser la sélection"), {}, {{QStringLiteral("Gagner de la place"), QStringLiteral("Les clips sont réencodés sans perte visible, et pèsent moins.")}, {QStringLiteral("Pour Discord"), QStringLiteral("Des copies à la taille de votre limite d'envoi.")}})); bar->addWidget(m_share);
    m_lock = new Button("lock",QString(),Button::Secondary);
    m_lock->setObjectName(images?"protect-screenshots":"protect-clips");
    bar->addWidget(m_lock);
    connect(m_lock,&QPushButton::clicked,this,[this]{emit protectionRequested(selectedPaths());});
    m_trash = new Button(QStringLiteral("trash"), QStringLiteral("Corbeille"), Button::Danger); m_trash->setObjectName("delete-library-clips"); bar->addWidget(m_trash);
    // A picture needs no copy for Discord: it is dragged, or copied, as it is.
    if (images) { m_share->hide(); m_share->setObjectName("screenshots-share"); m_classify->setObjectName("classify-screenshot"); m_trash->setObjectName("delete-screenshots"); m_bar->setObjectName("screenshots-selection-bar"); m_barTitle->setObjectName("screenshots-selection-count"); m_sortButton->setObjectName("screenshots-sort"); }
    auto* divider = separator(true); divider->setFixedHeight(28); bar->addSpacing(4); bar->addWidget(divider); bar->addSpacing(4); bar->addWidget(clear);
    m_popup = new ClassifyPopup(this);
    m_bar->installEventFilter(this); m_bar->setCursor(Qt::OpenHandCursor);

    connect(m_searchField, &QLineEdit::textChanged, this, [this] { refresh(); });
    connect(clearSearch, &QPushButton::clicked, this, [this] {
        m_dates->setCurrentIndex(0); m_searchField->clear(); setFilter(All); emit filterChosen(All,{});
    });
    connect(m_startReplay, &QPushButton::clicked, this, &LibraryPage::startReplayRequested);
    connect(chooseFolder, &QPushButton::clicked, this, &LibraryPage::chooseFolderRequested);
    connect(m_sortButton, &QPushButton::clicked, this, [this] {
        auto* menu = popupMenu(this); menu->setAttribute(Qt::WA_DeleteOnClose); menu->setMinimumWidth(m_sortButton->width());
        const QStringList names = sortNames();
        for (int index = 0; index < names.size(); ++index) {
            auto* action = menu->addAction(index == m_sort ? icon(QStringLiteral("check"), tk::accent) : QIcon(iconPixmap(QString(), tk::text, 16)), names[index]);
            connect(action, &QAction::triggered, this, [this, index, names] { m_sort = Sort(index); m_sortName = names[index]; m_sortButton->setText(width() < 1560 ? QString() : m_sortName); m_sortButton->setToolTip(QStringLiteral("Trier : ") + m_sortName.toLower()); refresh(); });
        }
        menu->popup(m_sortButton->mapToGlobal(QPoint(0, m_sortButton->height() + 4)));
    });
    connect(m_list->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { updateSelection(); });
    connect(m_list, &ClipListView::openRequested, this, &LibraryPage::openRequested);
    connect(m_list, &ClipListView::renameRequested, this, &LibraryPage::renameRequested);
    connect(m_list, &ClipListView::menuRequested, this, &LibraryPage::showMenu);
    connect(m_list, &ClipListView::actionRequested, this, [this](int hit, const QString& path, const QPoint& position) {
        if (hit==ClipRowDelegate::Favorite){if(const auto* entry=item(path))emit favoriteRequested({path},!entry->favorite);return;}
        if (hit == ClipRowDelegate::Share) { if (m_kind == Screenshots) emit copyRequested({path}); else if (!m_sharing && !m_trashing) emit shareRequested({path}); }
        else if (hit == ClipRowDelegate::Play) view(path);
        else if (hit == ClipRowDelegate::More) { if (!selectedPaths().contains(path)) m_list->selectPaths({path}); showMenu(path, position); }
    });
    connect(clear, &QPushButton::clicked, this, &LibraryPage::clearSelection);
    connect(m_classify, &QPushButton::clicked, this, &LibraryPage::classify);
    connect(m_share, &QPushButton::clicked, this, [this] { emit compressRequested(selectedPaths()); });
    connect(m_trash, &QPushButton::clicked, this, [this] { emit trashRequested(selectedPaths()); });
    connect(m_popup, &ClassifyPopup::chosen, this, [this](const QString& game) { const auto paths = selectedPaths(); if (!paths.isEmpty()) emit classifyRequested(paths, game); m_list->setFocus(); });
    if(cache)connect(cache, &ThumbnailCache::ready, m_list->viewport(), qOverload<>(&QWidget::update));
    const auto shortcut = [this](const QKeySequence& keys, auto&& action) { auto* result = new QShortcut(keys, m_list); result->setContext(Qt::WidgetWithChildrenShortcut); connect(result, &QShortcut::activated, this, action); };
    m_list->installEventFilter(this);
    auto* undoTrash=new QShortcut(QKeySequence::Undo,this);
    undoTrash->setContext(Qt::WidgetWithChildrenShortcut);
    connect(undoTrash,&QShortcut::activated,this,&LibraryPage::undoTrashRequested);
    shortcut(QKeySequence::Delete, [this] { const auto paths = selectedPaths(); if (!paths.isEmpty() && m_trash->isEnabled()) emit trashRequested(paths); });
    shortcut(Qt::Key_F2, [this] { const auto paths = selectedPaths(); if (paths.size() == 1) rename(paths.first()); });
    shortcut(Qt::Key_F, [this] { toggleFavorite(); });
    shortcut(QKeySequence::Copy, [this] { const auto paths = selectedPaths(); if (!paths.isEmpty()) emit copyRequested(paths); });
    shortcut(Qt::Key_Escape, [this] { m_pick->setChecked(false); clearSelection(); });
    shortcut(Qt::Key_Space, [this] { const auto paths = selectedPaths(); if (paths.size() == 1) view(paths.first()); });
    setGridView(true);
}
// What the page has besides the list: the filters, the two ways to show the library, the heads of the columns of the list.
void LibraryPage::buildViews(QVBoxLayout* layout, QHBoxLayout* head) {
    const bool images = m_kind == Screenshots; auto* host = static_cast<QVBoxLayout*>(m_listHost->layout());
    m_viewToggle = new Segmented; m_viewToggle->setObjectName(images ? "screenshots-view" : "library-view"); m_viewToggle->addOption(QString(), QStringLiteral("apps")); m_viewToggle->addOption(QString(), QStringLiteral("list")); m_viewToggle->setFixedWidth(74);
    m_viewToggle->setToolTip(tip(QStringLiteral("Affichage"), {}, {{QStringLiteral("Grandes vignettes"), QStringLiteral("Des cartes, pour reconnaître un clip à son image.")}, {QStringLiteral("Liste"), QStringLiteral("Une ligne par clip, et des colonnes à trier.")}})); m_viewToggle->setAccessibleName(QStringLiteral("Affichage")); head->addWidget(m_viewToggle);
    connect(m_viewToggle, &Segmented::currentChanged, this, [this](int index) { setGridView(index == 0); emit viewChosen(m_gridView); });
    auto* rail=new QVBoxLayout(m_side);rail->setContentsMargins(15,29,15,23);rail->setSpacing(11);
    auto* sectionTitle=caption(QStringLiteral("Bibliothèque"));sectionTitle->setMargin(3);rail->addWidget(sectionTitle);
    auto* strip=new QScrollArea;strip->setWidgetResizable(true);strip->setFrameShape(QFrame::NoFrame);strip->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    strip->viewport()->setAutoFillBackground(false);m_chipStrip=strip;
    strip->setObjectName(images?"screenshots-filters":"library-filters");
    auto* chips=new QWidget;m_chips=new QVBoxLayout(chips);m_chips->setContentsMargins(0,4,0,0);m_chips->setSpacing(4);m_chips->addStretch();
    strip->setWidget(chips);chips->setAutoFillBackground(false);rail->addWidget(strip,1);
    m_fileSelection=new Button("tag",images?"Classer les captures":"Classer les clips",Button::Secondary,Button::Large);
    m_fileSelection->setObjectName(images?"file-selection-shots":"file-selection-clips");
    m_fileSelection->setPadding(6);
    rail->addWidget(m_fileSelection);
    auto* diskHost=new QWidget; auto* diskLayout=new QVBoxLayout(diskHost);
    diskLayout->setContentsMargins(10,0,10,0);diskLayout->setSpacing(7);
    diskLayout->addWidget(separator());diskLayout->addSpacing(9);diskLayout->addWidget(caption("Dossier actif"));
    rail->addWidget(diskHost);
    m_location=new Button("folder",QString(),Button::Ghost);m_location->setSpread(true);m_location->setMinimumWidth(0);m_location->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);m_location->setPadding(1);diskLayout->addWidget(m_location);
    m_diskBar=new Bar(nullptr,6);m_diskBar->setObjectName("storage-usage");diskLayout->addWidget(m_diskBar);
    m_disk=label({},"hint");m_disk->setFont(uiFont(13));diskLayout->addWidget(m_disk);
    connect(m_location,&QPushButton::clicked,this,[this]{if(!m_path.isEmpty())QDesktopServices::openUrl(QUrl::fromLocalFile(m_path));});
    auto* chipRow=new QHBoxLayout;chipRow->setContentsMargins(24,0,24,10);chipRow->addStretch();if(images)layout->addLayout(chipRow);
    m_dates=new ChoiceBox; m_dates->setObjectName(images?"image-date":"clip-date");
    m_dates->setAccessibleName("Période"); m_dates->addItems({"Toutes les dates","Aujourd’hui","Hier","7 derniers jours","30 derniers jours"});
    m_dates->setFixedWidth(152);head->insertWidget(1,m_dates);
    m_pick=new Button("pick","Sélection",Button::Secondary,Button::Large);m_pick->setCheckable(true);
    m_pick->setObjectName(images?"select-shots":"select-clips");head->insertWidget(1,m_pick);
    m_pick->setToolTip("Sélectionner plusieurs fichiers sans maintenir Ctrl. Cliquez à nouveau pour quitter ce mode.");
    connect(m_pick,&QPushButton::toggled,this,[this](bool on){
        m_list->setSelectionMode(on?QAbstractItemView::MultiSelection:QAbstractItemView::ExtendedSelection);
        m_pick->setTextColor(on?tk::accent:tk::text);
        if(!on)m_list->clearSelection();
    });
    connect(m_fileSelection,&QPushButton::clicked,this,[this]{
        if(!selectedPaths().isEmpty()){classify();return;}
        m_pick->setChecked(true);m_list->setFocus();
        emit notice("Classement","Sélectionnez les fichiers puis cliquez sur Classer.");
    });if(!images)delete chipRow;
    connect(m_dates,&QComboBox::currentIndexChanged,this,[this]{refresh();m_list->scrollToTop();});
    if(images){
        auto* shot=new Button("camera",QStringLiteral("Capture plein écran")); shot->setObjectName("take-screenshot");
        auto* area=new Button("crop","Capturer une zone"); area->setObjectName("capture-region");
        chipRow->addWidget(shot); chipRow->addWidget(area);
        connect(shot,&QPushButton::clicked,this,[this]{emit captureRequested(false);});
        connect(area,&QPushButton::clicked,this,[this]{emit captureRequested(true);});
    }
    m_columns = new QWidget; auto* columnsLayout = new QVBoxLayout(m_columns); columnsLayout->setContentsMargins(0, 0, 0, 0); columnsLayout->setSpacing(0);
    auto* heads = new QHBoxLayout; heads->setContentsMargins(102, 0, LibraryRowDelegate::denseEdge, 0); heads->setSpacing(LibraryRowDelegate::denseGap); columnsLayout->addLayout(heads); columnsLayout->addWidget(separator());
    struct Head { const char* text; int width; Sort first, second; };
    const Head columns[]{{"Nom", 0, ByName, ByNameDesc}, {"Durée", LibraryRowDelegate::denseDuration, Longest, Shortest}, {"Taille", LibraryRowDelegate::denseSize, Largest, Smallest}, {"Date", LibraryRowDelegate::denseTime, Recent, Oldest}};
    for (const auto& column : columns) {
        auto* button = new HeadButton(QString::fromUtf8(column.text), column.width > 0); button->setProperty("first", int(column.first)); button->setProperty("second", int(column.second));
        if (column.width) button->setFixedWidth(column.width);
        heads->addWidget(button, column.width ? 0 : 1); m_heads.append(button);
        connect(button, &QPushButton::clicked, this, [this, first = column.first, second = column.second] { m_sort = m_sort == first ? second : first; m_sortName = sortNames().value(m_sort); m_sortButton->setText(width() < 960 ? QString() : m_sortName); refresh(); });
    }
    const auto columnTitle=[heads](QString name,int index,int width){
        auto* title=label(name,"small3");
        title->setFont(uiFont(12,QFont::DemiBold));
        title->setFixedWidth(width);
        heads->insertWidget(index,title);
        return title;
    };
    m_gameColumn=columnTitle("Jeu",1,LibraryRowDelegate::denseGame);
    m_formatColumn=columnTitle("Format",2,LibraryRowDelegate::denseFormat);
    // A picture has no length.
    if (images) m_heads[1]->hide();
    host->addWidget(m_columns); host->addWidget(m_stack, 1);

    m_work=new QHBoxLayout; m_work->setContentsMargins(0,0,14,0); m_work->setSpacing(0);
    layout->addLayout(m_work,1);
    m_split=new QSplitter(Qt::Vertical); m_split->setChildrenCollapsible(false);
    m_split->setObjectName("library-split"); m_split->setHandleWidth(5); m_work->addWidget(m_split);
    m_listHost->setMinimumWidth(372); m_listHost->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
    m_split->addWidget(m_listHost);
    m_review=new ReviewPane(images); m_review->setMinimumHeight(images?168:236); m_split->addWidget(m_review);m_split->setStretchFactor(0,1);m_split->setStretchFactor(1,0); m_review->hide();
    m_showReview=new QTimer(this); m_showReview->setSingleShot(true);
    connect(m_showReview,&QTimer::timeout,this,&LibraryPage::showReview);
    m_toggleReview=new Button("eye",QString()); m_toggleReview->setCheckable(true); m_toggleReview->setChecked(true);
    m_toggleReview->setObjectName(images?"toggle-image-review":"toggle-review"); m_toggleReview->setToolTip("Aperçu de la sélection");
    head->addWidget(m_toggleReview); m_toggleReview->setVariant(Button::Secondary);
    connect(m_toggleReview,&QPushButton::toggled,this,[this](bool on) {
        m_toggleReview->setVariant(on?Button::Secondary:Button::Ghost); showReview(); revealSelection();
    });
    connect(m_review,&ReviewPane::closeRequested,this,[this]{m_toggleReview->setChecked(false);});
    connect(m_review,&ReviewPane::expandRequested,this,[this]{m_expanded=!m_expanded;applySplit();});
    connect(m_review,&ReviewPane::editRequested,this,&LibraryPage::openRequested);
    connect(m_review,&ReviewPane::viewRequested,this,&LibraryPage::view);
    connect(m_review,&ReviewPane::classifyRequested,this,&LibraryPage::classify);
    connect(m_review,&ReviewPane::favoriteRequested,this,&LibraryPage::toggleFavorite);
    connect(m_review,&ReviewPane::protectionRequested,this,[this]{emit protectionRequested(selectedPaths());});
    connect(m_review,&ReviewPane::trashRequested,this,[this]{if(!m_trashing&&!m_sharing)emit trashRequested(selectedPaths());});
    connect(m_review,&ReviewPane::compressRequested,this,[this]{if(!m_sharing&&!m_trashing)emit compressRequested(selectedPaths());});
    connect(m_review,&ReviewPane::menuRequested,this,[this]{if(selectedPaths().size()==1)showMenu(selectedPaths().first(),QCursor::pos());});
    if(images) {
        connect(m_review,&ReviewPane::shareRequested,this,[this](const QString& path){emit copyRequested({path});});
        if(m_cache)connect(m_cache,&ThumbnailCache::ready,this,[this](const QString& key){
            if(!m_review->isVisible()) return;
            if(auto* entry=item(m_review->path()); entry && ThumbnailCache::keyFor(entry->clip.path,entry->clip.size,entry->clip.modified)==key)
                m_showReview->start(0);
        });
    }
}
void LibraryPage::setChips(const QList<Chip>& chips) { m_chipData = chips; updateChips(); }
void LibraryPage::updateChips() {
    if (!m_chips) return;
    while (m_chips->count() > 1) { auto* child = m_chips->takeAt(0); if (child->widget()) { child->widget()->hide(); child->widget()->deleteLater(); } delete child; }
    int at=0,stars=0,yesterday=0,bookmarks=0,drafts=0;
    for(const auto& entry:std::as_const(m_items)){
        if(entry.favorite)++stars;
        if(entry.clip.modified.date()==QDate::currentDate().addDays(-1))++yesterday;
        if(signets&&!signets(entry.clip.path).isEmpty())++bookmarks;
        if(hasDraft&&hasDraft(entry.clip.path))++drafts;
    }
    auto add=[&](QString text,int count,Filter filter,QString glyph,QString game={}){
        auto* button=new ChipButton(text,count,glyph);
        if(filter==Game&&gameIcon)button->game=gameIcon(game);
        button->setChecked(filter==m_filter&&(filter!=Game||game==m_game));m_chips->insertWidget(at++,button);
        connect(button,&QPushButton::clicked,this,[this,filter,game]{
            if(filter==m_filter&&game==m_game){updateChips();return;}
            {QSignalBlocker block(m_dates);m_dates->setCurrentIndex(0);}
            setFilter(filter,game);emit filterChosen(filter,game);
        });
    };
    add(m_kind==Clips?"Tous les clips":"Toutes les captures",m_items.size(),All,m_kind==Clips?"film":"image");
    add("Hier",yesterday,Yesterday,"yesterday");add("Favoris",stars,Favorites,"star");
    if(m_kind==Clips){add("Signets",bookmarks,Bookmarked,"flag");add("Brouillons",drafts,Drafts,"draft");}
    if(!m_chipData.isEmpty()){auto* line=separator();m_chips->insertWidget(at++,line);auto* games=caption("Par jeu");games->setFixedHeight(47);m_chips->insertWidget(at++,games);}
    for(const auto& chip:m_chipData)if(chip.filter==Game)add(chip.text,chip.count,Game,{},chip.game);
    m_fileSelection->setVisible(!m_items.isEmpty());
    const auto path=QDir::toNativeSeparators(m_path);m_location->setText(path);m_location->setToolTip(path);
    QStorageInfo disk(m_path);
    const auto ready=disk.isValid() && disk.isReady() && disk.bytesTotal()>0;
    m_diskBar->setVisible(ready);
    if(ready){m_diskBar->setValue(1.-double(disk.bytesAvailable())/disk.bytesTotal());
        m_diskBar->setToolTip(formatBytes(disk.bytesTotal()-disk.bytesAvailable())+" utilisés sur "+formatBytes(disk.bytesTotal()));}
    m_disk->setText(disk.isValid()&&disk.isReady()?formatBytes(disk.bytesAvailable())+" disponibles":QString());
}
void LibraryPage::setGridView(bool grid) {
    m_gridView = grid; { const QSignalBlocker block(m_viewToggle); m_viewToggle->setCurrentIndex(grid ? 0 : 1); }
    m_popup->hide(); m_list->setRowDelegate(grid ? static_cast<ClipRowDelegate*>(m_cards) : static_cast<ClipRowDelegate*>(m_rows)); m_list->setGrid(grid);
    refresh(); revealSelection();
}
void LibraryPage::applySplit() {
    if(m_split->orientation()==Qt::Horizontal){
        const int room=m_split->width()-m_split->handleWidth();
        const int side=m_expanded ? room/2 : std::clamp(room/3,396,540);
        m_split->setSizes({std::max(372,room-side),side});revealSelection();
        return;
    }
    const int h=m_split->height()-m_split->handleWidth();
    const int bottom=m_expanded?h*55/100:m_kind==Screenshots?205:std::clamp(int(h*.326),252,320);
    m_split->setSizes({std::max(100,h-bottom),bottom}); revealSelection();
}
void LibraryPage::revealSelection(){
    QTimer::singleShot(0,this,[this]{
        const auto paths=selectedPaths();
        if(paths.size()!=1) return;
        const int row=m_list->rowOf(paths.front());
        if(row>=0) m_list->scrollTo(m_list->clips()->index(row,0),QAbstractItemView::EnsureVisible);
    });
}
void LibraryPage::releasePreview(){m_showReview->stop();m_review->suspend();}
void LibraryPage::hideEvent(QHideEvent* e){releasePreview(); QWidget::hideEvent(e);}
void LibraryPage::showEvent(QShowEvent* e){QWidget::showEvent(e);updateSelection();}
void LibraryPage::showReview(){
    const auto paths=selectedPaths();
    const auto* entry = paths.size()==1 && m_toggleReview->isChecked() && isVisible() && !m_trashing ? item(paths.front()) : nullptr;
    if(!entry) {releasePreview();m_review->hide();return;}
    const auto& clip=entry->clip;
    const auto key=ThumbnailCache::keyFor(clip.path,clip.size,clip.modified);
    const bool opening=m_review->isHidden();
    m_review->setEnabled(true); m_review->show();
    if(m_firstSplit){m_firstSplit=false;applySplit();}
    if(opening) revealSelection();
    QImage still;
    if(m_kind==Screenshots && m_cache){
        if(auto* preview=m_cache->preview(key)) still=preview->image;
        else m_cache->request(key,clip.path);
    }
    const auto detail=clip.game+"   ·   "+dateGroupTitle(clip.modified.date(),QDate::currentDate())+"   "+clip.modified.toString("HH:mm")+"   ·   "+formatBytes(clip.size);
    m_review->select(clip.path,key,clip.name,detail,still);
    m_review->setSharing(m_sharing);
}
QRect LibraryPage::barRect() const { int side=m_side->isHidden()?0:m_side->width();return {20+side,height()-72,width()-40-side,56}; }
bool LibraryPage::eventFilter(QObject* watched, QEvent* event) {
    // The list can claim undo before the shortcut is dispatched.
    if(watched==m_list && event->type()==QEvent::KeyPress &&
       static_cast<QKeyEvent*>(event)->matches(QKeySequence::Undo)){
        emit undoTrashRequested();return true;
    }
    if (watched == m_list->viewport() && event->type() == QEvent::Resize) updateColumns();
    // The bar carries what it counts: held anywhere but on its buttons, it starts the drag of the selection.
    if (watched == m_bar && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonRelease)) {
        const auto* mouse = static_cast<QMouseEvent*>(event); const auto at = mouse->position().toPoint();
        if (event->type() == QEvent::MouseButtonPress && mouse->button() == Qt::LeftButton) { m_barPress = at; m_barHeld = true; m_bar->setCursor(Qt::ClosedHandCursor); return true; }
        if (!m_barHeld) return false;
        if (event->type() == QEvent::MouseButtonRelease) { m_barHeld = false; m_bar->setCursor(Qt::OpenHandCursor); return true; }
        if ((mouse->buttons() & Qt::LeftButton) && (at - m_barPress).manhattanLength() >= QApplication::startDragDistance()) { m_barHeld = false; m_bar->setCursor(Qt::OpenHandCursor); m_list->dragSelection(); }
        return true;
    }
    return QWidget::eventFilter(watched, event);
}
// The heads say which column sorts the list, and stop where the rows do: before the bar that scrolls them.
void LibraryPage::updateColumns() {
    if (!m_columns) return;
    const bool table=m_kind==Clips && m_list->viewport()->width()>=LibraryRowDelegate::tableMinimum;
    if(m_gameColumn)m_gameColumn->setVisible(table);
    if(m_formatColumn)m_formatColumn->setVisible(table);
    static_cast<QVBoxLayout*>(m_columns->layout())->itemAt(0)->layout()->setContentsMargins(table?132:102, 0, LibraryRowDelegate::denseEdge + (table?42:0) + std::max(0, m_list->width() - m_list->viewport()->width()), 0);
    if(m_kind==Clips && m_heads.size()==4) m_heads[1]->setVisible(m_list->viewport()->width()>=620);
    for (auto* head : m_heads) {
        const int first = head->property("first").toInt(), second = head->property("second").toInt(); const bool downFirst = first != ByName;
        static_cast<HeadButton*>(head)->setOrder(m_sort == first ? (downFirst ? 1 : 2) : m_sort == second ? (downFirst ? 2 : 1) : 0);
    }
}
void LibraryPage::view(const QString& path) {
    if (m_trashing) return;
    // The clips as they are listed, in their order: Page précédente and Page suivante walk through them.
    QStringList playlist; for (int row = 0; row < m_list->clips()->rowCount(); ++row) { const auto listed = m_list->clips()->index(row, 0).data(ClipRole::Path).toString(); if (!listed.isEmpty()) playlist.append(listed); }
    const int index = int(playlist.indexOf(path)); if (index >= 0) emit viewRequested(playlist, index);
}
const LibraryItem* LibraryPage::item(const QString& path) const { for (const auto& entry : m_items) if (entry.clip.path == path) return &entry; return nullptr; }
void LibraryPage::setItems(QList<LibraryItem> items, qint64 limitBytes) { m_items = std::move(items); m_limit = limitBytes;
    refresh(); }
void LibraryPage::setFilter(Filter filter, const QString& game) { if (filter == m_filter && game == m_game) return; m_filter = filter; m_game = game; m_list->clearSelection(); refresh(); m_list->scrollToTop(); updateChips(); }
void LibraryPage::setBusy(bool trashing, bool sharing) { m_trashing = trashing; m_sharing = sharing; updateSelection(); }
void LibraryPage::setScreenshotHint(const QKeySequence& hotkey) { if (m_kind == Screenshots) m_keys->setSequence(hotkey); }
void LibraryPage::setReplayHint(const QKeySequence& hotkey, int seconds, bool canStart, bool running) {
    if (m_kind == Screenshots) return;
    m_keys->setSequence(hotkey); m_startReplay->setEnabled(canStart && !running); m_startReplay->setText(running ? QStringLiteral("Replay actif") : QStringLiteral("Démarrer le replay"));
    // Without a shortcut, the clip is saved from the bar at the top.
    const auto how = hotkey.isEmpty() ? QStringLiteral("cliquez sur « Sauvegarder le clip », en haut") : QStringLiteral("appuyez sur le raccourci");
    m_emptyText->setText(running ? QStringLiteral("Le replay tourne. Quand il se passe quelque chose, %2 : les %1 dernières secondes arrivent ici.").arg(seconds).arg(how)
                                 : QStringLiteral("Démarrez le replay avant de jouer. Quand il se passe quelque chose, %2 : les %1 dernières secondes arrivent ici.").arg(seconds).arg(how));
}
QStringList LibraryPage::selectedPaths() const { return m_list->selectedPaths(); }
void LibraryPage::select(const QStringList& paths) { m_list->selectPaths(paths); }
bool LibraryPage::revealFile(const QString& path) {
    if (!item(path)) return false;
    if (m_list->rowOf(path)<0) {
        m_dates->setCurrentIndex(0); m_searchField->clear(); setFilter(All); emit filterChosen(All,{});
    }
    m_list->selectPaths({path}); revealSelection();
    return true;
}
void LibraryPage::clearSelection() { m_popup->hide(); m_list->clearSelection(); }
void LibraryPage::shortcut(bool favorites){
    m_searchField->clear();
    m_dates->setCurrentIndex(favorites?0:2);
    setFilter(favorites?Favorites:All); emit filterChosen(m_filter,{});
    m_list->scrollToTop();
}
void LibraryPage::focusSearch() { m_searchField->setFocus(Qt::ShortcutFocusReason); m_searchField->selectAll(); }
void LibraryPage::rename(const QString& path) { m_list->beginRename(path); }
void LibraryPage::toggleFavorite() {
    const auto paths = selectedPaths(); if (paths.isEmpty()) return;
    bool all = true; for (const auto& path : paths) if (const auto* entry = item(path); !entry || !entry->favorite) all = false;
    emit favoriteRequested(paths, !all);
}
void LibraryPage::classify() {
    const auto paths = selectedPaths(); if (paths.isEmpty() || m_trashing) return;
    QHash<QString, int> counts; for (const auto& entry : m_items) if (entry.clip.game != QStringLiteral("Non classé")) ++counts[entry.clip.game];
    QList<QPair<QString, int>> games; for (auto it = counts.cbegin(); it != counts.cend(); ++it) games.append({it.key(), it.value()});
    std::sort(games.begin(), games.end(), [](const auto& left, const auto& right) { return left.second != right.second ? left.second > right.second : left.first.localeAwareCompare(right.first) < 0; });
    QString current; if (paths.size() == 1) if (const auto* entry = item(paths.first()); entry && entry->clip.game != QStringLiteral("Non classé")) current = entry->clip.game;
    m_popup->open(int(paths.size()), games, current, m_bar->isVisible()?m_classify->mapTo(this,QPoint(m_classify->width(),-18)):QPoint(width()-24,height()-70));
}
void LibraryPage::showMenu(const QString& path, const QPoint& globalPosition) {
    const auto paths = selectedPaths(); if (paths.isEmpty()) return;
    const bool single = paths.size() == 1, busy = m_trashing || m_sharing; const auto* entry = item(path);
    bool allFavorite = true; for (const auto& selected : paths) if (const auto* other = item(selected); !other || !other->favorite) allFavorite = false;
    auto* menu = popupMenu(this); menu->setAttribute(Qt::WA_DeleteOnClose); menu->setMinimumWidth(264);
    const auto add = [&](const QString& iconName, const QString& text, const QString& keys, bool enabled, auto&& action) {
        auto* result = menu->addAction(icon(iconName, iconName == QLatin1String("trash") ? tk::danger : tk::text2), keys.isEmpty() ? text : text + '\t' + keys); result->setEnabled(enabled); connect(result, &QAction::triggered, this, action); return result;
    };
    if (m_kind == Screenshots) {
        add(QStringLiteral("expand"), QStringLiteral("Voir en plein écran"), QStringLiteral("Espace"), single && !m_trashing, [this, path] { view(path); });
        add(QStringLiteral("crop"), QStringLiteral("Ouvrir dans l'éditeur"), QStringLiteral("Entrée"), single && !m_trashing, [this, path] { emit openRequested(path); });
        // Pasted in Discord, a single picture arrives as an image; several, as files.
        add(QStringLiteral("copy"), single ? QStringLiteral("Copier l'image") : QStringLiteral("Copier les images"), QStringLiteral("Ctrl C"), true, [this, paths] { emit copyRequested(paths); });
    } else {
        add(QStringLiteral("expand"), QStringLiteral("Lire en plein écran"), QStringLiteral("Espace"), single && !m_trashing, [this, path] { view(path); });
        add(QStringLiteral("cut"), QStringLiteral("Ouvrir dans l'éditeur"), QStringLiteral("Entrée"), single && !m_trashing, [this, path] { emit openRequested(path); });
        add(QStringLiteral("compress"), QStringLiteral("Compresser…"), {}, !busy, [this, paths] { emit compressRequested(paths); });
        add(QStringLiteral("share"), QStringLiteral("Compresser pour Discord"), {}, !busy, [this, paths] { emit shareRequested(paths); });
        add(QStringLiteral("copy"), single ? QStringLiteral("Copier le fichier") : QStringLiteral("Copier les fichiers"), QStringLiteral("Ctrl C"), true, [this, paths] { emit copyRequested(paths); });
    }
    add(QStringLiteral("folder"), QStringLiteral("Afficher dans le dossier"), {}, single, [this, path] { emit revealRequested(path); });
    menu->addSeparator();
    add(QStringLiteral("edit"), QStringLiteral("Renommer"), QStringLiteral("F2"), single && !busy && entry, [this, path] { rename(path); });
    add(QStringLiteral("tag"), QStringLiteral("Classer…"), {}, !m_trashing, [this] { classify(); });
    add(QStringLiteral("star"), allFavorite ? QStringLiteral("Retirer des favoris") : QStringLiteral("Ajouter aux favoris"), QStringLiteral("F"), true, [this] { toggleFavorite(); });
    menu->addSeparator();
    add(QStringLiteral("trash"), QStringLiteral("Mettre à la corbeille"), QStringLiteral("Suppr"), !busy, [this, paths] { emit trashRequested(paths); });
    menu->popup(globalPosition);
}
void LibraryPage::refresh() {
    const bool images = m_kind == Screenshots;
    const auto today=QDate::currentDate();
    const int period=m_dates->currentIndex();
    const auto needle=m_searchField->text().simplified().split(' ',Qt::SkipEmptyParts); QList<const LibraryItem*> shown; qint64 bytes = 0;
    for (const auto& entry : m_items) {
        if (period) {
            const auto age=entry.clip.modified.date().daysTo(today);
            if(age<0 || (period==1 && age!=0) || (period==2 && age!=1) || (period==3 && age>=7) || (period==4 && age>=30)) continue;
        }
        if (m_filter==Yesterday&&entry.clip.modified.date()!=today.addDays(-1)) continue;
        if (m_filter==Bookmarked&&(!signets||signets(entry.clip.path).isEmpty()))continue;
        if (m_filter==Drafts&&(!hasDraft||!hasDraft(entry.clip.path)))continue;
        if (m_filter == Favorites && !entry.favorite) continue;
        if (m_filter == Game && entry.clip.game != m_game) continue;
        if(!needle.isEmpty()){
            const auto date=entry.clip.modified.date();
            const auto haystack=entry.clip.name+" "+entry.clip.game+" "+dateGroupTitle(date,today)+" "+entry.clip.modified.toString("HH:mm")+" "+(signets?signets(entry.clip.path):QString());
            if(!std::all_of(needle.cbegin(),needle.cend(),[&](const QString& word){return haystack.contains(word,Qt::CaseInsensitive);}))continue;
        }
        shown.append(&entry); bytes += entry.clip.size;
    }
    std::stable_sort(shown.begin(), shown.end(), [this](const LibraryItem* left, const LibraryItem* right) {
        switch (m_sort) {
        case Oldest: return left->clip.modified < right->clip.modified;
        case ByName: return left->clip.name.localeAwareCompare(right->clip.name) < 0;
        case ByNameDesc: return left->clip.name.localeAwareCompare(right->clip.name) > 0;
        case Largest: return left->clip.size > right->clip.size;
        case Smallest: return left->clip.size < right->clip.size;
        // The length is known once the clip has been read: until then it counts as none.
        case Longest: case Shortest: {
            const auto length = [this](const LibraryItem* entry) { const auto* meta = m_cache->meta(ThumbnailCache::keyFor(entry->clip.path, entry->clip.size, entry->clip.modified)); return meta ? meta->durationMs : 0; };
            return m_sort == Longest ? length(left) > length(right) : length(left) < length(right);
        }
        default: return left->clip.modified > right->clip.modified;
        }
    });
    const auto selected = selectedPaths(); const int scroll = m_list->verticalScrollBar()->value(); const bool grouped = m_gridView && (m_sort == Recent || m_sort == Oldest);
    auto* model = m_list->clips(); m_rows->setShowGame(m_filter != Game); if (m_cards) m_cards->setShowGame(m_filter != Game);
    m_list->setUpdatesEnabled(false);
    { QSignalBlocker blocker(m_list->selectionModel()); model->clear();
      QString group;QStandardItem* header=nullptr; int inGroup=0;
      if(m_cards)m_cards->setDays(false);
      // Only merge sparse days when more than one recent period is present.
      int recent=0;
      bool todayPresent=false,yesterdayPresent=false,earlier=false;
      if(grouped)for(const auto* entry:shown){
          const auto age=entry->clip.modified.date().daysTo(today);
          if(age<0 || age>=7)continue;
          ++recent;
          if(!age)todayPresent=true;
          else if(age==1)yesterdayPresent=true;
          else earlier=true;
      }
      const bool shortWeek=recent<=4 && int(todayPresent)+int(yesterdayPresent)+int(earlier)>1;
      const auto finishGroup=[&]{
          if(header)header->setData(QString::number(inGroup),ClipRole::Detail);
      };
      for(const auto* entry:shown){
          const auto& clip=entry->clip;
          if(grouped){
              const auto date=clip.modified.date();
              const auto age=date.daysTo(today);
              QString period;
              if(shortWeek && age>=0 && age<7)period="7 derniers jours";
              else if(!age)period="Aujourd’hui";
              else if(age==1)period="Hier";
              else if(age>1 && age<7)period="Il y a 2 à 6 jours";
              else {period=QLocale(QLocale::French).toString(date,"MMMM yyyy");if(!period.isEmpty())period[0]=period[0].toUpper();}
              if(!header||group!=period) {
                  finishGroup();group=period;inGroup=0;
                  header=new QStandardItem;header->setFlags(Qt::NoItemFlags);
                  header->setData(true,ClipRole::Header);header->setData(group,ClipRole::Name);
                  model->appendRow(header);
              }
          }
          ++inGroup;auto* row=new QStandardItem;
          row->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable|Qt::ItemIsDragEnabled);
          row->setData(clip.path, ClipRole::Path); row->setData(clip.path, ClipRole::ThumbPath); row->setData(ThumbnailCache::keyFor(clip.path, clip.size, clip.modified), ClipRole::Key);
          if(!m_gridView && gameIcon)row->setData(gameIcon(clip.game),ClipRole::GameIcon);
          row->setData(clip.name, ClipRole::Name); row->setData(clip.game, ClipRole::Game); row->setData(clip.size, ClipRole::Bytes); row->setData(clip.modified, ClipRole::Modified);
          row->setData(entry->favorite, ClipRole::Favorite); row->setData(entry->fresh, ClipRole::Fresh); row->setData(QFontMetrics(uiFont(13)).elidedText(QDir::toNativeSeparators(clip.path),Qt::ElideMiddle,420), Qt::ToolTipRole);
          const auto age=clip.modified.date().daysTo(today);
          QString when=clip.modified.toString("dd/MM · HH:mm");
          if(grouped && (age==0 || age==1)){
              when=clip.modified.toString("HH:mm");
              if(shortWeek)when=(age==0?QStringLiteral("Aujourd’hui · "):QStringLiteral("Hier · "))+when;
          }
          row->setData(when,ClipRole::Detail);
          const bool fits = images || clip.size <= m_limit; row->setData(fits, ClipRole::FitOk);
          row->setData(images ? QString() : fits ? QStringLiteral("Prêt pour Discord") : QStringLiteral("Plus de %1").arg(formatLimit(m_limit)), ClipRole::FitText);
          model->appendRow(row);
      }
      finishGroup(); }
    m_list->selectPaths(selected); m_list->verticalScrollBar()->setValue(scroll); m_list->setUpdatesEnabled(true);
    QString title=m_filter==Game?m_game:m_filter==Yesterday?"Hier":m_filter==Favorites?"Favoris":m_filter==Bookmarked?"Signets":m_filter==Drafts?"Brouillons":images?"Captures":"Tous les clips";
    m_title->setText(m_title->fontMetrics().elidedText(title,Qt::ElideRight,std::max(200,width()-1090)));m_title->setToolTip(title);
    const bool none = m_items.isEmpty();
    m_subtitle->setText(m_loading && none ? QStringLiteral("Lecture du dossier…") : none ? (images ? QStringLiteral("Aucun screenshot dans %1") : QStringLiteral("Aucun clip dans %1")).arg(QDir::toNativeSeparators(m_path)) : clipCount(int(shown.size()), images) + QStringLiteral(" · ") + formatBytes(bytes));
    m_subtitle->setToolTip(QDir::toNativeSeparators(m_path));
    m_searchField->setEnabled(!none); m_sortButton->setVisible(!none);
    m_stack->setCurrentWidget(none ? (m_loading ? static_cast<QWidget*>(m_list) : m_empty) : shown.isEmpty() ? m_noMatch : static_cast<QWidget*>(m_list));
    // The filters and the choice of the view show once there is something to show; the list has its heads.
    m_pick->setEnabled(!none);m_dates->setVisible(!none); m_toggleReview->setVisible(!none); m_viewToggle->setVisible(!none); m_chipStrip->setVisible(true); m_columns->setVisible(!none && !m_gridView && !shown.isEmpty()); updateColumns(); m_bar->setGeometry(barRect());
    updateSelection();
}
void LibraryPage::updateProtection() {
    const auto paths=selectedPaths();
    const bool locked=isProtected && !paths.isEmpty() && std::all_of(paths.begin(),paths.end(),isProtected);
    for(auto* b:{m_lock,static_cast<Button*>(m_review->findChild<QPushButton*>("review-lock"))}) {
        if(!b)continue;
        b->setTextColor(locked?tk::accent:tk::text2);
        b->setToolTip(locked?QStringLiteral("Retirer la protection"):QStringLiteral("Protéger contre la suppression et le remplacement dans Clipsapp"));
        b->setAccessibleName(b->toolTip());b->setProperty("protected",locked);
        b->setEnabled(!m_trashing&&!m_sharing);
    }
}
void LibraryPage::updateSelection() {
    updateProtection();
    const auto paths = selectedPaths(); qint64 bytes = 0; for (const auto& path : paths) if (const auto* entry = item(path)) bytes += entry->clip.size;
    const bool visible = paths.size()>1 || (paths.size()==1&&!m_toggleReview->isChecked()), changed = visible == m_bar->isHidden();
    if (!isVisible() || paths.size()!=1 || !m_toggleReview->isChecked() || m_trashing) {
        releasePreview(); m_review->hide();
    } else {
        if (m_review->path()!=paths.first()) { releasePreview(); m_review->setEnabled(false); }
        // Wait for the second click before shifting the grid under the pointer.
        m_showReview->start(m_review->isHidden()?45:0);
    }
    const auto kind = m_kind == Screenshots ? QStringLiteral("screenshot") : QStringLiteral("clip");
    m_barTitle->setText(paths.size() > 1 ? QStringLiteral("%1 %2s sélectionnés").arg(paths.size()).arg(kind) : QStringLiteral("1 %1 sélectionné").arg(kind));
    m_barDetail->setText((paths.size() > 1 ? QStringLiteral("Glisser dans Discord · Fichiers entiers · ") : QStringLiteral("Glisser dans Discord · Fichier entier · ")) + formatBytes(bytes));
    m_classify->setEnabled(!m_trashing); m_share->setEnabled(!m_trashing && !m_sharing); m_trash->setEnabled(!m_trashing && !m_sharing);
    m_trash->setText(m_trashing ? QStringLiteral("Suppression…") : QStringLiteral("Corbeille")); m_list->setDragEnabled(!m_trashing && !m_sharing);
    if (paths.isEmpty()) m_popup->hide();
    if (changed) {
        m_bar->setVisible(visible); m_work->setContentsMargins(0,0,14,visible ? 84 : 0);
        if (visible) {
            m_bar->setGeometry(barRect());m_bar->raise();
            if(int ms=motion::duration(240)){
                auto* a=new QPropertyAnimation(m_bar,"pos",m_bar);a->setStartValue(barRect().topLeft()+QPoint(0,48));a->setEndValue(barRect().topLeft());
                a->setDuration(ms);a->setEasingCurve(QEasingCurve::OutCubic);a->start(QAbstractAnimation::DeleteWhenStopped);
            }
        }
        emit selectionBarVisible(visible);
    }
}
void LibraryPage::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event); m_bar->setGeometry(barRect()); m_popup->hide();
    if (!m_review->isHidden()) revealSelection();
    m_side->setFixedWidth(width()>1200?250:210);m_side->setVisible(width()>=940);
    if(m_kind==Screenshots){
        const auto direction=width()>=1250 && height()>=730?Qt::Horizontal:Qt::Vertical;
        if(m_split->orientation()!=direction){
            m_split->setOrientation(direction);
            m_review->setMinimumHeight(direction==Qt::Horizontal?520:195);
            if(m_review->isVisible())applySplit();else m_firstSplit=true;
        }
    }
    auto* box=static_cast<QHBoxLayout*>(m_heading->layout());
    const bool stacked=width()<1390;
    box->setDirection(stacked?QBoxLayout::TopToBottom:QBoxLayout::LeftToRight);
    box->setSpacing(stacked?1:18);
    box->setAlignment(m_subtitle,Qt::AlignLeft);
    m_title->setFont(uiFont(stacked?26:34,QFont::Bold));
    m_pick->setVisible(width()>=1080);
    const bool compact = width() < 1560; m_sortButton->setFixedWidth(compact ? 32 : 156);
    m_sortButton->setText(compact ? QString() : m_sortName); m_sortButton->setTrailingIcon(compact ? QString() : QStringLiteral("down")); m_sortButton->setSpread(!compact);
}
}
