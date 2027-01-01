#include <QTimer>
#include <QFutureWatcher>
#include <QtConcurrent>
#include "media/clip_reader.h"
#include "clip_list.h"
#include "thumbnail_cache.h"
#include "widgets.h"
#include "core/clip_library.h"
#include <QContextMenuEvent>
#include <QFileInfo>
#include <QLineEdit>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QSet>
#include <algorithm>
#include "file_drag.h"
#include <QDir>

namespace clipsapp {
namespace {
QString durationText(qint64 ms) { const auto seconds = (ms + 500) / 1000; return QString("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0')); }
// The look of a small button, for rows drawn by a delegate.
void paintRowButton(QPainter* painter, const QRectF& rect, const QString& iconName, const QString& text, bool hovered, bool ghost = false) {
    painter->save(); painter->setRenderHint(QPainter::Antialiasing);
    if (ghost) { painter->setPen(Qt::NoPen); painter->setBrush(hovered ? tk::raised : QColor(Qt::transparent)); }
    // As the buttons of the pages, a flat surface without an outline.
    else { painter->setPen(Qt::NoPen); painter->setBrush(hovered ? tk::press : tk::hover); }
    painter->drawRoundedRect(rect.adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
    const QColor color = ghost && !hovered ? tk::text2 : tk::text;
    if (text.isEmpty()) paintIcon(*painter, iconName, QRectF(rect.center().x() - 8, rect.center().y() - 8, 16, 16), color);
    else {
        const auto font = uiFont(12, QFont::Medium); const double width = 16 + 6 + QFontMetrics(font).horizontalAdvance(text); double x = rect.x() + (rect.width() - width) / 2;
        paintIcon(*painter, iconName, QRectF(x, rect.center().y() - 8, 16, 16), color); x += 22;
        painter->setFont(font); painter->setPen(color); painter->drawText(QRectF(x, rect.y(), rect.right() - x, rect.height()), Qt::AlignVCenter | Qt::AlignLeft, text);
    }
    painter->restore();
}
int rowButtonWidth(const QString& text) { return 10 + 16 + 6 + QFontMetrics(uiFont(12, QFont::DemiBold)).horizontalAdvance(text) + 10 + 2; }
}
bool startFileDrag(QWidget* source, const QList<QUrl>& urls) {
    return source && startWindowDrag(source->window()->windowHandle(),urls);
}
QStringList ClipListModel::mimeTypes() const { return {QStringLiteral("text/uri-list")}; }
QMimeData* ClipListModel::mimeData(const QModelIndexList& indexes) const {
    QSet<int> rows; for (const auto& index : indexes) rows.insert(index.row());
    auto ordered = rows.values(); std::sort(ordered.begin(), ordered.end());
    QStringList paths; for (const auto row : ordered) paths.append(index(row, 0).data(ClipRole::Path).toString());
    const auto urls = existingFileUrls(paths);
    if (urls.isEmpty()) return nullptr;
    auto* data = new QMimeData; data->setUrls(urls); return data;
}

ClipRowDelegate::ClipRowDelegate(ClipListView* view, ThumbnailCache* cache) : QStyledItemDelegate(view), m_view(view), m_cache(cache) {}
void ClipRowDelegate::paintBackground(QPainter* painter, const QRectF& row, const QStyleOptionViewItem& option) const {
    const bool selected = option.state & QStyle::State_Selected, hovered = option.state & QStyle::State_MouseOver;
    if (selected || hovered) { painter->setPen(Qt::NoPen); painter->setBrush(selected ? (hovered ? tk::mix(tk::surface, tk::accent, 0.12) : tk::mix(tk::surface, tk::accent, 0.08)) : tk::surface); painter->drawRoundedRect(row, 8, 8); }
    if (m_view->keyboardFocus() && m_view->hasFocus() && m_view->currentIndex() == option.index) { painter->setPen(QPen(tk::info, 2)); painter->setBrush(Qt::NoBrush); painter->drawRoundedRect(row.adjusted(1, 1, -1, -1), 7, 7); }
}
bool ClipRowDelegate::paintThumbnail(QPainter* painter, const QRectF& rect, const QModelIndex& index, double radius, bool duration) const {
    const auto key = index.data(ClipRole::Key).toString(), path = index.data(ClipRole::ThumbPath).toString();
    const auto* preview = key.isEmpty() ? nullptr : m_cache->preview(key); const auto* meta = key.isEmpty() ? nullptr : m_cache->meta(key);
    if (!key.isEmpty() && !preview) m_cache->request(key, path);
    painter->save(); QPainterPath rounded; rounded.addRoundedRect(rect, radius, radius); painter->setClipPath(rounded); painter->fillRect(rect, tk::raised);
    const auto* scrub=m_view->scrubFrame(key);
    if (scrub || (preview && !preview->image.isNull())) {
        const auto& picture=scrub?*scrub:preview->image;
        const auto size = QSizeF(picture.size()).scaled(rect.size(), Qt::KeepAspectRatio);
        painter->setRenderHint(QPainter::SmoothPixmapTransform); painter->drawImage(QRectF(rect.center().x() - size.width() / 2, rect.center().y() - size.height() / 2, size.width(), size.height()), picture);
    } else paintIcon(*painter, meta && meta->gaveUp() ? QStringLiteral("warn") : QStringLiteral("film"), QRectF(rect.center().x() - 8, rect.center().y() - 8, 16, 16), tk::text3);
    painter->setClipping(false);
    if (duration && meta && meta->durationMs > 0) {
        const auto text = durationText(meta->durationMs); const auto font = monoFont(11, QFont::DemiBold); const double width = QFontMetrics(font).horizontalAdvance(text) + 10;
        const QRectF badge(rect.right() - 4 - width, rect.bottom() - 4 - 18, width, 18); painter->setPen(Qt::NoPen); painter->setBrush(tk::window); painter->drawRoundedRect(badge, 4, 4);
        painter->setFont(font); painter->setPen(tk::text); painter->drawText(badge, Qt::AlignCenter, text);
    }
    painter->restore(); return key.isEmpty() || meta;
}

LibraryRowDelegate::Layout LibraryRowDelegate::layout(const QRect& item) const {
    if (m_dense) {
        // The box to tick sits on the miniature, and what a row says after its name stands in columns.
        Layout l; l.row = QRectF(item).adjusted(0, 1, 0, -1); l.compact = item.width() < 620; const double middle = l.row.center().y();
        l.thumb = QRectF(l.row.left() + 10, middle - 22.5, 80, 45); l.check = QRectF(l.thumb.left() + 5, l.thumb.top() + 5, 18, 18); l.play = QRectF(l.thumb.center().x() - 14, middle - 14, 28, 28);
        l.table = !m_images && item.width()>=tableMinimum;
        l.time = QRectF(l.row.right() - (l.table?42:0) - denseEdge - denseTime, l.row.top(), denseTime, l.row.height()); l.size = QRectF(l.time.left() - denseGap - denseSize, l.row.top(), denseSize, l.row.height());
        l.duration = QRectF(l.size.left() - denseGap - denseDuration, l.row.top(), denseDuration, l.row.height());
        const double textRight = (l.compact || m_images ? l.size.left() : l.duration.left()) - denseGap;
        l.text = QRectF(l.thumb.right() + 12, l.row.top(), std::max(0.0, textRight - l.thumb.right() - 12), l.row.height());
        if (l.table) {
            l.star=QRectF(l.row.right()-34,middle-10,20,20);
            l.thumb.translate(30,0); l.play.translate(30,0);
            l.check=QRectF(l.row.left()+11,middle-9,18,18);
            l.format=QRectF(l.duration.left()-denseGap-denseFormat,l.row.top(),denseFormat,l.row.height());
            l.game=QRectF(l.format.left()-denseGap-denseGame,l.row.top(),denseGame,l.row.height());
            l.text.setLeft(l.thumb.right()+12);l.text.setRight(l.game.left()-denseGap);
        }
        l.more = QRectF(l.row.right() - denseEdge - 28, middle - 14, 28, 28); l.share = QRectF(l.more.left() - 32, middle - 14, 28, 28);
        const double width = rowButtonWidth(QStringLiteral("Éditer")); l.edit = QRectF(l.share.left() - 4 - width, middle - 14, width, 28);
        return l;
    }
    Layout l; l.row = QRectF(item).adjusted(0, 0, 0, -2); l.compact = item.width() < 760; const double middle = l.row.center().y();
    l.check = QRectF(l.row.left() + 10, middle - 9, 18, 18); l.thumb = QRectF(l.check.right() + 14, middle - 36, 128, 72);
    l.play = QRectF(l.thumb.center().x() - 17, middle - 17, 34, 34);
    const double timeWidth = l.compact ? 96 : 150, sizeWidth = l.compact ? 124 : 150;
    l.time = QRectF(l.row.right() - 14 - timeWidth, l.row.top(), timeWidth, l.row.height()); l.size = QRectF(l.time.left() - 14 - sizeWidth, l.row.top(), sizeWidth, l.row.height());
    l.text = QRectF(l.thumb.right() + 14, l.row.top(), std::max(0.0, l.size.left() - 14 - l.thumb.right() - 14), l.row.height());
    l.more = QRectF(l.time.right() - 28, middle - 14, 28, 28); l.share = QRectF(l.more.left() - 32, middle - 14, 28, 28);
    if (!l.compact) { const double width = rowButtonWidth(QStringLiteral("Éditer")); l.edit = QRectF(l.share.left() - 4 - width, middle - 14, width, 28); }
    return l;
}
QSize LibraryRowDelegate::sizeHint(const QStyleOptionViewItem&, const QModelIndex& index) const {
    if (m_dense) return {200, index.data(ClipRole::Header).toBool() ? 36 : 64};
    return {200, index.data(ClipRole::Header).toBool() ? 40 : m_view->viewport()->width() < 760 ? 82 : 86};
}
QRect LibraryRowDelegate::nameRect(const QRect& row, const QModelIndex&) const { const auto l = layout(row); return QRectF(l.text.left() - 6, l.row.center().y() - 26, std::min(l.text.width(), 420.0), 30).toRect(); }
ClipRowDelegate::Hit LibraryRowDelegate::hitTest(const QRect& row, const QModelIndex& index, const QPoint& position) const {
    if (index.data(ClipRole::Header).toBool()) return Nothing;
    const auto l = layout(row); const QPointF point(position);
    if ((m_dense ? l.check.adjusted(-4, -4, 4, 4) : l.check.adjusted(-8, -14, 8, 14)).contains(point)) return Check;
    if(l.table && l.star.adjusted(-5,-5,5,5).contains(point))return Favorite;
    if(l.table)return l.play.contains(point)?Play:Nothing;
    if (l.play.contains(point)) return Play;
    if (l.more.contains(point)) return More;
    if (l.share.contains(point)) return Share;
    if (!l.compact && l.edit.contains(point)) return Edit;
    return Nothing;
}
void LibraryRowDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    painter->save(); painter->setRenderHint(QPainter::Antialiasing);
    if (index.data(ClipRole::Header).toBool()) {
        const auto font = uiFont(12, QFont::Bold); const auto title = index.data(ClipRole::Name).toString(); const QRectF line(option.rect.left() + 10, option.rect.top() + (m_dense ? 11 : 16), option.rect.width() - 20, 18);
        painter->setFont(font); painter->setPen(tk::text2); painter->drawText(line, Qt::AlignVCenter | Qt::AlignLeft, title);
        painter->setFont(uiFont(12, QFont::DemiBold)); painter->setPen(tk::text3); painter->drawText(line.adjusted(QFontMetrics(font).horizontalAdvance(title) + 8, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, index.data(ClipRole::Detail).toString());
        painter->restore(); return;
    }
    if (m_dense) { paintDense(painter, option, index); painter->restore(); return; }
    const auto l = layout(option.rect); const bool selected = option.state & QStyle::State_Selected, hovered = option.state & QStyle::State_MouseOver;
    paintBackground(painter, l.row, option);
    if (selected || hovered || m_view->selectionModel()->hasSelection()) Toggle::paintBox(*painter, l.check, selected);
    const bool known = paintThumbnail(painter, l.thumb, index, 6, true); const auto key = index.data(ClipRole::Key).toString(); const auto* meta = m_cache->meta(key);
    const double middle = l.row.center().y();
    // On a hovered row the miniature offers to play the clip full screen. Nothing is decoded before the click.
    if (hovered && !(meta && meta->gaveUp())) {
        const bool over = l.play.contains(QPointF(m_view->hoverPosition()));
        painter->setPen(Qt::NoPen); auto disc = tk::window; disc.setAlpha(214); painter->setBrush(over ? accentBrush(l.play) : QBrush(disc)); painter->drawEllipse(l.play);
        // A picture is not played: it is seen larger.
        if (m_images) paintIcon(*painter, QStringLiteral("expand"), QRectF(l.play.center().x() - 8, l.play.center().y() - 8, 16, 16), over ? tk::onAccent : tk::text);
        else paintIcon(*painter, QStringLiteral("play"), QRectF(l.play.center().x() - 7, l.play.center().y() - 8, 16, 16), over ? tk::onAccent : tk::text);
    }
    // Name, favourite star, "Nouveau", then one line of facts.
    const auto nameFont = uiFont(14, QFont::DemiBold); const QFontMetrics nameMetrics(nameFont); const bool favorite = index.data(ClipRole::Favorite).toBool(), fresh = index.data(ClipRole::Fresh).toBool();
    const double extras = (favorite ? 22 : 0) + (fresh ? Tag::measure(QStringLiteral("Nouveau")).width() + 8 : 0);
    const auto name = nameMetrics.elidedText(index.data(ClipRole::Name).toString(), Qt::ElideMiddle, int(std::max(0.0, l.text.width() - extras)));
    painter->setFont(nameFont); painter->setPen(tk::text); painter->drawText(QRectF(l.text.left(), middle - 21, l.text.width(), 20), Qt::AlignVCenter | Qt::AlignLeft, name);
    double x = l.text.left() + nameMetrics.horizontalAdvance(name) + 8;
    if (favorite) { paintIcon(*painter, QStringLiteral("starfill"), QRectF(x, middle - 18, 14, 14), tk::warn); x += 22; }
    if (fresh) { const auto size = Tag::measure(QStringLiteral("Nouveau")); Tag::paint(*painter, QRectF(x, middle - 21, size.width(), 20), QStringLiteral("Nouveau"), Tag::Info); }
    const QRectF metaLine(l.text.left(), middle + 3, l.text.width(), 18); painter->setFont(uiFont(12));
    if (meta && meta->gaveUp()) { painter->setPen(tk::danger); painter->drawText(metaLine, Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("Impossible de lire ce fichier")); }
    else {
        QStringList facts; if (m_showGame) facts.append(index.data(ClipRole::Game).toString());
        if (meta && m_images) facts << QStringLiteral("%1 × %2").arg(meta->size.width()).arg(meta->size.height());
        else if (meta) { facts << QStringLiteral("%1p").arg(meta->size.height()) << QStringLiteral("%1 FPS").arg(qRound(meta->fps)) << (meta->tracks == 0 ? QStringLiteral("sans son") : meta->tracks == 1 ? QStringLiteral("1 piste") : QStringLiteral("%1 pistes").arg(meta->tracks)); }
        painter->setPen(tk::text2); const auto text = facts.join(QStringLiteral(" · ")); painter->drawText(metaLine, Qt::AlignVCenter | Qt::AlignLeft, QFontMetrics(painter->font()).elidedText(text, Qt::ElideRight, int(l.text.width())));
        if (!known) { painter->setPen(Qt::NoPen); painter->setBrush(tk::raised); const double after = l.text.left() + (text.isEmpty() ? 0 : QFontMetrics(painter->font()).horizontalAdvance(text) + 10); painter->drawRoundedRect(QRectF(after, middle + 7, std::min(120.0, std::max(0.0, l.text.right() - after)), 10), 4, 4); }
    }
    painter->setFont(monoFont(12)); painter->setPen(tk::text); painter->drawText(QRectF(l.size.left(), middle - 20, l.size.width(), 16), Qt::AlignVCenter | Qt::AlignLeft, formatBytes(index.data(ClipRole::Bytes).toLongLong()));
    if (const auto fit = index.data(ClipRole::FitText).toString(); !fit.isEmpty()) {
        const auto fitSize = Tag::measure(fit);
        Tag::paint(*painter, QRectF(l.size.left(), middle, std::min<double>(fitSize.width(), l.size.width()), 20), fit, index.data(ClipRole::FitOk).toBool() ? Tag::Ok : Tag::Neutral);
    }
    if (hovered) {
        const QPointF pointer(m_view->hoverPosition());
        if (!l.compact) paintRowButton(painter, l.edit, m_images ? QStringLiteral("crop") : QStringLiteral("cut"), QStringLiteral("Éditer"), l.edit.contains(pointer));
        paintRowButton(painter, l.share, m_images ? QStringLiteral("copy") : QStringLiteral("share"), {}, l.share.contains(pointer)); paintRowButton(painter, l.more, QStringLiteral("more"), {}, l.more.contains(pointer));
    } else {
        painter->setFont(monoFont(12)); painter->setPen(tk::text2);
        painter->drawText(l.time, Qt::AlignVCenter | Qt::AlignRight, index.data(ClipRole::Detail).toString());
    }
    painter->restore();
}
// A row of the list with columns. The same things as the usual row, closer together.
void LibraryRowDelegate::paintDense(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const auto l = layout(option.rect); const bool selected = option.state & QStyle::State_Selected, hovered = option.state & QStyle::State_MouseOver; const double middle = l.row.center().y();
    paintBackground(painter, l.row, option);
    const bool known = paintThumbnail(painter, l.thumb, index, 5, false); const auto* meta = m_cache->meta(index.data(ClipRole::Key).toString()); const QPointF pointer(m_view->hoverPosition());
    if (hovered && !(meta && meta->gaveUp())) {
        const bool over = l.play.contains(pointer); painter->setPen(Qt::NoPen); auto disc = tk::window; disc.setAlpha(214); painter->setBrush(over ? accentBrush(l.play) : QBrush(disc)); painter->drawEllipse(l.play);
        paintIcon(*painter, m_images ? QStringLiteral("expand") : QStringLiteral("play"), QRectF(l.play.center().x() - (m_images ? 7 : 6), l.play.center().y() - 7, 14, 14), over ? tk::onAccent : tk::text);
    }
    if(l.table){
        Toggle::paintBox(*painter,l.check,selected);
        auto draw=[&](QRectF area,QString value,QColor color,bool right=false,bool bold=false) {
            painter->setPen(color); painter->setFont(uiFont(14,bold?QFont::DemiBold:QFont::Normal));
            painter->drawText(area,Qt::AlignVCenter|(right?Qt::AlignRight:Qt::AlignLeft),
                              painter->fontMetrics().elidedText(value,Qt::ElideRight,int(area.width())));
        };
        draw(l.text,index.data(ClipRole::Name).toString(),selected?tk::accent:tk::text,false,true);
        const auto game=index.data(ClipRole::Game).toString();
        auto badge=qvariant_cast<QIcon>(index.data(ClipRole::GameIcon));
        if(!badge.isNull())badge.paint(painter,QRect(qRound(l.game.left()),qRound(middle)-11,22,22));
        draw(l.game.adjusted(badge.isNull()?0:30,0,0,0),game,tk::text2);
        if(meta && meta->gaveUp())draw(l.format,"Lecture impossible",tk::danger);
        else if(meta){
            draw(l.format,QStringLiteral("%1p  %2 ips").arg(meta->size.height()).arg(qRound(meta->fps)),tk::text2);
            draw(l.duration,durationText(meta->durationMs),tk::text,true);
        }
        draw(l.size,formatBytes(index.data(ClipRole::Bytes).toLongLong()),tk::text,true);
        draw(l.time,index.data(ClipRole::Detail).toString(),tk::text2,true);
        const bool starred=index.data(ClipRole::Favorite).toBool();
        paintIcon(*painter,starred?"starfill":"star",l.star,starred?tk::warn:l.star.contains(pointer)?tk::text:tk::text3);
        return;
    }
    if (selected || m_view->selectionModel()->selectedRows().size() > 1 || (hovered && l.check.adjusted(-4, -4, 4, 4).contains(pointer))) Toggle::paintBox(*painter, l.check, selected);
    const auto nameFont = uiFont(13, QFont::DemiBold); const QFontMetrics nameMetrics(nameFont); const bool favorite = index.data(ClipRole::Favorite).toBool(), fresh = index.data(ClipRole::Fresh).toBool();
    const double extras = (favorite ? 20 : 0) + (fresh ? Tag::measure(QStringLiteral("Nouveau")).width() + 8 : 0);
    const auto name = nameMetrics.elidedText(index.data(ClipRole::Name).toString(), Qt::ElideMiddle, int(std::max(0.0, l.text.width() - extras)));
    painter->setFont(nameFont); painter->setPen(tk::text); painter->drawText(QRectF(l.text.left(), middle - 19, l.text.width(), 18), Qt::AlignVCenter | Qt::AlignLeft, name);
    double x = l.text.left() + nameMetrics.horizontalAdvance(name) + 7;
    if (favorite) { paintIcon(*painter, QStringLiteral("starfill"), QRectF(x, middle - 16, 13, 13), tk::warn); x += 20; }
    if (fresh) { const auto size = Tag::measure(QStringLiteral("Nouveau")); Tag::paint(*painter, QRectF(x, middle - 20, size.width(), 20), QStringLiteral("Nouveau"), Tag::Info); }
    const QRectF metaLine(l.text.left(), middle + 1, l.text.width(), 17); painter->setFont(uiFont(12));
    if (meta && meta->gaveUp()) { painter->setPen(tk::danger); painter->drawText(metaLine, Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("Impossible de lire ce fichier")); }
    else {
        QStringList facts; if (m_showGame) facts.append(index.data(ClipRole::Game).toString());
        if (meta && m_images) facts << QStringLiteral("%1 × %2").arg(meta->size.width()).arg(meta->size.height());
        else if (meta) { facts << QStringLiteral("%1p").arg(meta->size.height()) << QStringLiteral("%1 FPS").arg(qRound(meta->fps)) << (meta->tracks == 0 ? QStringLiteral("sans son") : meta->tracks == 1 ? QStringLiteral("1 piste") : QStringLiteral("%1 pistes").arg(meta->tracks)); }
        painter->setPen(tk::text2); const auto text = facts.join(QStringLiteral(" · ")); painter->drawText(metaLine, Qt::AlignVCenter | Qt::AlignLeft, QFontMetrics(painter->font()).elidedText(text, Qt::ElideRight, int(l.text.width())));
        if (!known) { painter->setPen(Qt::NoPen); painter->setBrush(tk::raised); const double after = l.text.left() + (text.isEmpty() ? 0 : QFontMetrics(painter->font()).horizontalAdvance(text) + 10); painter->drawRoundedRect(QRectF(after, middle + 5, std::min(120.0, std::max(0.0, l.text.right() - after)), 10), 4, 4); }
    }
    if (hovered) {
        if (!l.compact) paintRowButton(painter, l.edit, m_images ? QStringLiteral("crop") : QStringLiteral("cut"), QStringLiteral("Éditer"), l.edit.contains(pointer));
        paintRowButton(painter, l.share, m_images ? QStringLiteral("copy") : QStringLiteral("share"), {}, l.share.contains(pointer)); paintRowButton(painter, l.more, QStringLiteral("more"), {}, l.more.contains(pointer));
        return;
    }
    const auto font = uiFont(12); const QFontMetrics metrics(font); painter->setFont(font);
    if (!l.compact && !m_images && meta && meta->durationMs > 0) { painter->setPen(tk::text2); painter->drawText(l.duration, Qt::AlignVCenter | Qt::AlignRight, durationText(meta->durationMs)); }
    // The weight, with a tick before it when the clip passes in Discord as it is.
    const auto bytes = formatBytes(index.data(ClipRole::Bytes).toLongLong()); painter->setPen(tk::text); painter->drawText(l.size, Qt::AlignVCenter | Qt::AlignRight, bytes);
    if (!m_images && index.data(ClipRole::FitOk).toBool()) paintIcon(*painter, QStringLiteral("check"), QRectF(l.size.right() - metrics.horizontalAdvance(bytes) - 6 - 13, middle - 6.5, 13, 13), tk::accent);
    painter->setPen(tk::text3); painter->drawText(l.time, Qt::AlignVCenter | Qt::AlignRight, index.data(ClipRole::Detail).toString());
}

LibraryGridDelegate::Layout LibraryGridDelegate::layout(const QRect& item) const {
    Layout l; const int top = item.top() + 8;
    l.thumb = QRectF(item.left() + 8, top, item.width() - 16, std::round((item.width() - 16) * 9 / 16.0));
    l.check = QRectF(l.thumb.left() + 8, l.thumb.top() + 8, 18, 18); l.play = QRectF(l.thumb.center().x() - 22, l.thumb.center().y() - 22, 44, 44);
    l.more = QRectF(l.thumb.right() - 8 - 28, l.thumb.top() + 8, 28, 28); l.share = QRectF(l.more.left() - 4 - 28, l.more.top(), 28, 28);
    const double width = rowButtonWidth(QStringLiteral("Éditer")); l.edit = QRectF(l.share.left() - 4 - width, l.more.top(), width, 28);
    l.name = QRectF(l.thumb.left(),l.thumb.bottom()+9,l.thumb.width(),23);l.facts = QRectF(l.name.left(),l.name.bottom()+1,l.name.width(),20);
    return l;
}
QSize LibraryGridDelegate::sizeHint(const QStyleOptionViewItem&, const QModelIndex& index) const {
    // A row holds what ends before its edge, and the view keeps the room of a scroll bar of the style, wider than the one drawn:
    // the cards, and the title of a day, stop short of both.
    const int width = std::min(m_view->viewport()->width(), m_view->contentsRect().width() - m_view->style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, m_view->verticalScrollBar())) - 2;
    if (index.data(ClipRole::Header).toBool()) return {width, 40};
    const int cell = width / columns(width); return {cell, int(std::round((cell - 16) * 9 / 16.0)) + 8 + 9 + 23 + 1 + 20 + 10};
}
QRect LibraryGridDelegate::nameRect(const QRect& row, const QModelIndex&) const { const auto l = layout(row); return QRectF(l.name.left() - 6, l.name.top() - 6, l.name.width() + 8, 30).toRect(); }
ClipRowDelegate::Hit LibraryGridDelegate::hitTest(const QRect& row, const QModelIndex& index, const QPoint& position) const {
    if (index.data(ClipRole::Header).toBool()) return Nothing;
    const auto l = layout(row); const QPointF point(position);
    if(l.name.contains(point) && point.x()>l.name.right()-28)return Favorite;
    if (l.check.adjusted(-6, -6, 6, 6).contains(point)) return Check;
    if (l.more.contains(point)) return More;
    if (l.share.contains(point)) return Share;
    if (l.edit.contains(point)) return Edit;
    if (l.play.contains(point)) return Play;
    return Nothing;
}
void LibraryGridDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    painter->save(); painter->setRenderHint(QPainter::Antialiasing);
    if (index.data(ClipRole::Header).toBool()) {
        const auto title = index.data(ClipRole::Name).toString();
        const auto count = index.data(ClipRole::Detail).toString();
        const QRectF line(option.rect.left()+8,option.rect.top()+4,option.rect.width()-16,32);
        painter->setFont(uiFont(18,QFont::DemiBold)); painter->setPen(tk::text);
        painter->drawText(line,Qt::AlignVCenter|Qt::AlignLeft,title);
        const int offset=painter->fontMetrics().horizontalAdvance(title)+14;
        painter->setFont(uiFont(14));painter->setPen(tk::text2);
        painter->drawText(line.adjusted(offset,0,0,0),Qt::AlignVCenter|Qt::AlignLeft,count);
        const int edge=offset+painter->fontMetrics().horizontalAdvance(count)+14;
        painter->fillRect(QRectF(line.left()+edge,line.center().y(),std::max(0.,line.width()-edge),1),tk::line);
        painter->restore(); return;
    }
    const auto l = layout(option.rect); const bool selected = option.state & QStyle::State_Selected, hovered = option.state & QStyle::State_MouseOver;
    const auto* meta = m_cache->meta(index.data(ClipRole::Key).toString()); const QPointF pointer(m_view->hoverPosition());
    paintThumbnail(painter,l.thumb,index,12,!hovered);
    if (hovered) {
        // Hovered, the picture steps back and offers what can be done with the clip. Nothing is decoded before a click.
        QPainterPath rounded; rounded.addRoundedRect(l.thumb, 12, 12); auto veil = tk::window; veil.setAlpha(65); painter->fillPath(rounded, veil);
        if (!(meta && meta->gaveUp())) {
            const bool over = l.play.contains(pointer); painter->setPen(Qt::NoPen); painter->setBrush(over ? accentBrush(l.play) : QBrush(tk::text)); painter->drawEllipse(l.play);
            paintIcon(*painter, m_images ? QStringLiteral("expand") : QStringLiteral("play"), QRectF(l.play.center().x() - (m_images ? 8 : 7), l.play.center().y() - 8, 16, 16), over ? tk::onAccent : tk::window);
        }
        paintRowButton(painter, l.edit, m_images ? QStringLiteral("crop") : QStringLiteral("cut"), QStringLiteral("Éditer"), l.edit.contains(pointer));
        paintRowButton(painter, l.share, m_images ? QStringLiteral("copy") : QStringLiteral("share"), {}, l.share.contains(pointer)); paintRowButton(painter, l.more, QStringLiteral("more"), {}, l.more.contains(pointer));
    }
    if(selected)Toggle::paintBox(*painter,l.check,true);
    else {painter->setBrush(QColor(13,17,21,155));painter->setPen(QColor(255,255,255,150));painter->drawRoundedRect(l.check,6,6);}
    if (selected) { painter->setPen(QPen(tk::accent, 2)); painter->setBrush(Qt::NoBrush); painter->drawRoundedRect(l.thumb.adjusted(-2,-2,2,2), 14, 14); }
    if (m_view->keyboardFocus() && m_view->hasFocus() && m_view->currentIndex() == option.index) { painter->setPen(QPen(tk::info, 2)); painter->setBrush(Qt::NoBrush); painter->drawRoundedRect(l.thumb.adjusted(-3, -3, 3, 3), 10, 10); }
    const bool favorite=index.data(ClipRole::Favorite).toBool();
    painter->setFont(uiFont(16,QFont::DemiBold));painter->setPen(selected?tk::accent:tk::text);
    painter->drawText(l.name.adjusted(0,0,-28,0),Qt::AlignVCenter|Qt::AlignLeft,
        painter->fontMetrics().elidedText(index.data(ClipRole::Name).toString(),Qt::ElideRight,int(l.name.width())-30));
    paintIcon(*painter,favorite?"starfill":"star",QRectF(l.name.right()-21,l.name.center().y()-9,18,18),favorite?tk::warn:tk::text3);
    const auto detail=index.data(ClipRole::Detail).toString();
    const auto game=index.data(ClipRole::Game).toString();
    const bool failed=meta && meta->gaveUp();
    painter->setFont(uiFont(14));painter->setPen(failed?tk::danger:tk::text2);
    const auto info=failed?QStringLiteral("Impossible de lire ce fichier"):m_showGame&&!game.isEmpty()?game+"  ·  "+detail:detail;
    painter->drawText(l.facts,Qt::AlignVCenter|Qt::AlignLeft,painter->fontMetrics().elidedText(info,Qt::ElideMiddle,int(l.facts.width())));
    painter->restore();
}


// A stationary pointer never schedules a second read. Only one short-lived decoder per list.
class HoverFrames final:public QObject {
public:
    QTimer settle;
    QFutureWatcher<QImage> pending;
    std::shared_ptr<std::atomic_bool> stop;
    ClipListView* list;
    QString key,path,shown,job;int slot=-1,busy=-1;
    QImage frame;
    explicit HoverFrames(ClipListView* owner):QObject(owner),list(owner) {
        settle.setSingleShot(true);
        connect(&settle,&QTimer::timeout,this,[this]{
            if(key.isEmpty()||!list->isVisible()||pending.isRunning()||busy!=-1)return;
            job=key;busy=slot;
            auto cancel=stop=std::make_shared<std::atomic_bool>(false);
            pending.setFuture(QtConcurrent::run([file=path,n=slot,cancel]{
                try{
                    if(cancel->load())return QImage();
                    ClipReader reader(file,false);reader.setFrameOutput({{352,198},{},true});
                    const auto t=reader.info().durationMs*(n*2+1)/48;
                    reader.seek(t);reader.readUntil(t+1,*cancel,true,-1,t);
                    if(!cancel->load())return reader.frameAt(t);
                }catch(...){}
                return QImage();
            }));
        });
        connect(&pending,&QFutureWatcher<QImage>::finished,this,[this]{
            const int last=busy;busy=-1;
            if(key.isEmpty()||!list->isVisible())return;
            if(job==key&&!stop->load()){
                shown=key;frame=pending.result();list->viewport()->update();
                if(last==slot)return;
            }
            if(!settle.isActive())settle.start(60);
        });
    }
    void reset() {
        if(stop)*stop=true;
        settle.stop();slot=-1;key.clear();shown.clear();frame={};
    }
    ~HoverFrames() override{reset();}
    void point(QModelIndex index,QRectF box,QPoint pos){
        if(!index.isValid()||box.isEmpty()||!box.contains(pos)||index.data(ClipRole::Header).toBool()){reset();return;}
        auto next=index.data(ClipRole::Key).toString();bool first=next!=key;
        if(first){reset();key=next;path=index.data(ClipRole::ThumbPath).toString();}
        int n=std::clamp(int(24*(pos.x()-box.x())/box.width()),0,23);
        if(n==slot)return;
        slot=n;if(!settle.isActive())settle.start(first?230:85);
    }
};
const QImage* ClipListView::scrubFrame(const QString& key) const {
    return m_scrub->shown==key&&!m_scrub->frame.isNull()?&m_scrub->frame:nullptr;
}
ClipListView::ClipListView(QWidget* parent) : QListView(parent), m_model(new ClipListModel(this)) {
    m_scrub=new HoverFrames(this);
    connect(m_model,&QAbstractItemModel::modelAboutToBeReset,this,[this]{m_scrub->reset();});
    connect(verticalScrollBar(),&QScrollBar::valueChanged,this,[this]{m_scrub->reset();});
    setModel(m_model); setFrameShape(QFrame::NoFrame); setSelectionMode(QAbstractItemView::ExtendedSelection); setEditTriggers(QAbstractItemView::NoEditTriggers);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel); setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff); verticalScrollBar()->setSingleStep(28);
    setMouseTracking(true); viewport()->setAttribute(Qt::WA_Hover); setUniformItemSizes(false); setResizeMode(QListView::Adjust);
    setDragEnabled(true); setDragDropMode(QAbstractItemView::DragOnly); setDefaultDropAction(Qt::CopyAction); setAcceptDrops(false); setDropIndicatorShown(false);
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { finishRename(true); });
    connect(selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { viewport()->update(); });
}
void ClipListView::setRowDelegate(ClipRowDelegate* delegate) { m_rows = delegate; setItemDelegate(delegate); }
void ClipListView::setGrid(bool grid) { finishRename(false); setFlow(grid ? QListView::LeftToRight : QListView::TopToBottom); setWrapping(grid); setResizeMode(QListView::Adjust); scheduleDelayedItemsLayout(); }
// The cards are as wide as the width allows: when it changes, the bar that scrolls them appearing included, they are laid out again.
void ClipListView::resizeEvent(QResizeEvent* event) { QListView::resizeEvent(event); if (isWrapping()) scheduleDelayedItemsLayout(); }
int ClipListView::rowOf(const QString& path) const { for (int row = 0; row < m_model->rowCount(); ++row) if (m_model->index(row, 0).data(ClipRole::Path).toString() == path) return row; return -1; }
QStringList ClipListView::selectedPaths() const {
    auto rows = selectionModel()->selectedRows(); std::sort(rows.begin(), rows.end(), [](const auto& left, const auto& right) { return left.row() < right.row(); });
    QStringList paths; for (const auto& index : rows) if (!isRowHidden(index.row()) && !index.data(ClipRole::Header).toBool()) paths.append(pathAt(index));
    return paths;
}
void ClipListView::selectPaths(const QStringList& paths) {
    const QSet<QString> wanted(paths.begin(), paths.end()); QItemSelection selection;
    for (int row = 0; row < m_model->rowCount(); ++row) { const auto index = m_model->index(row, 0); if (wanted.contains(pathAt(index))) selection.select(index, index); }
    selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
}
QMimeData* ClipListView::dragPayload() const {
    const auto urls = existingFileUrls(selectedPaths()); if (urls.isEmpty()) return nullptr;
    auto* data = new QMimeData; data->setUrls(urls); return data;
}
ClipRowDelegate::Hit ClipListView::hitAt(const QPoint& position, QModelIndex* found) const {
    const auto index = indexAt(position); if (found) *found = index;
    return index.isValid() && m_rows ? m_rows->hitTest(visualRect(index), index, position) : ClipRowDelegate::Nothing;
}
void ClipListView::mousePressEvent(QMouseEvent* event) {
    m_scrub->reset();m_keyboard = false; finishRename(true);
    QModelIndex index; const auto hit = event->button() == Qt::LeftButton ? hitAt(event->position().toPoint(), &index) : ClipRowDelegate::Nothing;
    if (hit == ClipRowDelegate::Nothing) { m_pressed = hit; QListView::mousePressEvent(event); return; }
    m_pressed = hit; m_pressedIndex = index; setFocus(Qt::MouseFocusReason);
    // The play mark sits on the miniature, where a drag towards Discord often starts:
    // the press selects and may drag as anywhere else on the row; only a plain click plays.
    if (hit == ClipRowDelegate::Play) { QListView::mousePressEvent(event); return; }
    if (hit == ClipRowDelegate::Check) { selectionModel()->select(index, QItemSelectionModel::Toggle | QItemSelectionModel::Rows); selectionModel()->setCurrentIndex(index, QItemSelectionModel::NoUpdate); }
    event->accept();
}
void ClipListView::mouseReleaseEvent(QMouseEvent* event) {
    if (m_pressed == ClipRowDelegate::Nothing) { QListView::mouseReleaseEvent(event); return; }
    QModelIndex index; const auto hit = hitAt(event->position().toPoint(), &index); const auto pressed = m_pressed; m_pressed = ClipRowDelegate::Nothing;
    if (pressed == ClipRowDelegate::Play) { QListView::mouseReleaseEvent(event);return; }
    if (hit != pressed || index != m_pressedIndex || pressed == ClipRowDelegate::Check) return;
    const auto path = pathAt(index);
    if (pressed == ClipRowDelegate::Edit) emit openRequested(path); else emit actionRequested(pressed, path, event->globalPosition().toPoint());
}
void ClipListView::mouseMoveEvent(QMouseEvent* event) {
    const auto before = indexAt(m_hover); m_hover = event->position().toPoint(); const auto after = indexAt(m_hover);
    if(m_rows&&event->buttons()==Qt::NoButton)m_scrub->point(after,m_rows->scrubBox(visualRect(after)),m_hover);
    else m_scrub->reset();
    if (before.isValid()) update(before);
    if (after.isValid()) update(after);
    if (m_pressed == ClipRowDelegate::Nothing || m_pressed == ClipRowDelegate::Play) QListView::mouseMoveEvent(event);
}
void ClipListView::leaveEvent(QEvent* event) { m_scrub->reset(); const auto before = indexAt(m_hover); m_hover = {-1, -1}; if (before.isValid()) update(before); QListView::leaveEvent(event); }
void ClipListView::mouseDoubleClickEvent(QMouseEvent* event) {
    QModelIndex index; const auto hit = hitAt(event->position().toPoint(), &index);
    if (event->button() == Qt::LeftButton && index.isValid() && (hit == ClipRowDelegate::Nothing||hit==ClipRowDelegate::Play) && !index.data(ClipRole::Header).toBool()) emit openRequested(pathAt(index));
}
void ClipListView::keyPressEvent(QKeyEvent* event) {
    m_keyboard = true;
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && currentIndex().isValid() && selectionModel()->isSelected(currentIndex())) { emit openRequested(pathAt(currentIndex())); return; }
    QListView::keyPressEvent(event); viewport()->update();
}
void ClipListView::contextMenuEvent(QContextMenuEvent* event) {
    const auto index = indexAt(event->pos()); if (!index.isValid() || index.data(ClipRole::Header).toBool()) return;
    if (!selectionModel()->isSelected(index)) { selectionModel()->select(index, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows); selectionModel()->setCurrentIndex(index, QItemSelectionModel::NoUpdate); }
    emit menuRequested(pathAt(index), event->globalPos());
}
void ClipListView::startDrag(Qt::DropActions supportedActions) {
    if (!dragEnabled() || !(supportedActions & Qt::CopyAction)) return;
    const auto requested = selectedPaths(); const auto urls = existingFileUrls(requested);
    if (urls.isEmpty()) { emit fileDragUnavailable(); return; }
    emit fileDragStarted(int(urls.size()), std::max(0, int(requested.size() - urls.size())));
    m_fileDrag(this, urls);
}
void ClipListView::beginRename(const QString& path) {
    finishRename(false); const int row = rowOf(path); if (row < 0 || !m_rows) return;
    const auto index = m_model->index(row, 0); scrollTo(index); m_editing = path;
    m_editor = new QLineEdit(index.data(ClipRole::Name).toString(), viewport()); m_editor->setObjectName("clip-rename"); m_editor->setMaxLength(120); m_editor->setFont(uiFont(14, QFont::DemiBold));
    m_editor->setGeometry(m_rows->nameRect(visualRect(index), index)); m_editor->installEventFilter(this); m_editor->show(); m_editor->selectAll(); m_editor->setFocus(Qt::OtherFocusReason);
    connect(m_editor, &QLineEdit::returnPressed, this, [this] { finishRename(true); });
}
void ClipListView::finishRename(bool commit) {
    if (!m_editor) return;
    auto* editor = m_editor; m_editor = nullptr; const auto path = m_editing, name = editor->text().trimmed(); m_editing.clear();
    editor->removeEventFilter(this); editor->hide(); editor->deleteLater(); setFocus(Qt::OtherFocusReason);
    if (commit && !name.isEmpty() && name != QFileInfo(path).completeBaseName()) emit renameRequested(path, name);
}
bool ClipListView::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_editor) {
        if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) { finishRename(false); return true; }
        if (event->type() == QEvent::FocusOut) { finishRename(true); return false; }
    }
    return QListView::eventFilter(watched, event);
}
}
