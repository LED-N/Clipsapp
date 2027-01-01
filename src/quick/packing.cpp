#include "work.h"
#include <algorithm>

namespace clipsapp::quick {
PackingList::PackingList(Shelf& clips,QObject* parent) : QAbstractListModel(parent),m_clips(clips) {
    connect(&clips,&Shelf::changed,this,[this]{if (m_active) reload();});
    connect(&clips,&Shelf::durationsChanged,this,[this]{if (m_active && m_sort==1 && m_clips.sortKey()!=3) reload();});
}
QHash<int,QByteArray> PackingList::roleNames() const {
    return {{Qt::UserRole+1,"clip"},{Qt::UserRole+2,"checked"}};
}
QVariant PackingList::data(const QModelIndex& idx,int role) const {
    if (!idx.isValid() || idx.row()<0 || idx.row()>=m_paths.size()) return {};
    const auto& path=m_paths.at(idx.row());
    if (role==Qt::UserRole+1) return QVariant::fromValue(m_clips.item(path));
    if (role==Qt::UserRole+2) return m_selection.contains(path);
    return {};
}
void PackingList::close() {
    if (!m_active) return;
    m_active=false;
    if (m_sort==1) m_clips.requestDurations(false);
    if (!m_paths.isEmpty()) {
        beginRemoveRows({},0,rowCount()-1);
        m_paths.clear();
        endRemoveRows();
    }
    m_largest=0; m_selection.clear(); m_incoming.clear();
    recount(); emit changed();
}
void PackingList::open() {
    if (m_active) return;
    m_active=true;
    if (m_sort==1) m_clips.requestDurations(true);
    m_incoming=m_clips.selection();
    m_selection=QSet<QString>(m_incoming.cbegin(),m_incoming.cend());
    reload();
}
void PackingList::reload() {
    // Group the incoming clips in selection order until the user sorts.
    // Ticking another row must never move it out from under the pointer.
    QList<MediaItem*> entries;
    entries.reserve(m_clips.all().size());
    if (!m_incoming.isEmpty()) {
        for (const auto& path : std::as_const(m_incoming))
            if (auto* item=m_clips.item(path)) entries.append(item);
    }
    const auto offset=entries.size();
    if (offset) {
        const QSet<MediaItem*> first(entries.cbegin(),entries.cend());
        for (auto* item : m_clips.all()) if (!first.contains(item)) entries.append(item);
    } else entries=m_clips.all();
    std::stable_sort(entries.begin()+offset,entries.end(),[this](const MediaItem* a,const MediaItem* b) {
        if (m_desc) std::swap(a,b);
        if (m_sort==0) return QString::localeAwareCompare(a->file.name,b->file.name)<0;
        if (m_sort==1) return a->duration()<b->duration();
        return a->file.size<b->file.size;
    });
    const int before=rowCount(), after=int(entries.size()), common=std::min(before,after);
    if (after<before) {
        beginRemoveRows({},after,before-1);
        m_paths.resize(after);
        endRemoveRows();
    }
    m_largest=0;
    for (int i=0;i<common;++i) {
        auto* clip=entries.at(i);
        m_paths[i]=clip->path();
        m_largest=std::max(m_largest,clip->file.size);
    }
    m_selection.removeIf([this](const QString& name){return !m_clips.item(name);});
    if (common>0) emit dataChanged(index(0),index(common-1));
    if (after>before) {
        beginInsertRows({},before,after-1);
        m_paths.reserve(after);
        for (int i=before;i<after;++i) {
            auto* clip=entries.at(i);
            m_paths.append(clip->path());
            m_largest=std::max(m_largest,clip->file.size);
        }
        endInsertRows();
    }
    recount(); emit changed();
}
void PackingList::recount() {
    m_bytes=0; m_locked=0;
    for (const auto& path:std::as_const(m_selection)) if (const auto* clip=m_clips.item(path)) {
        m_bytes+=clip->file.size;
        if (clip->index.locked.contains(path)) ++m_locked;
    }
    emit selectionChanged();
}
void PackingList::sort(int field) {
    m_incoming.clear();
    m_desc=m_sort==field?!m_desc:field!=0;
    if (m_sort==1 || field==1) m_clips.requestDurations(field==1);
    m_sort=field;
    reload();
}
void PackingList::toggle(int row) {
    if (row<0 || row>=m_paths.size()) return;
    const auto& path=m_paths.at(row);
    const auto* clip=m_clips.item(path);
    if (!clip) return;
    const bool removed=m_selection.remove(path);
    if (!removed) m_selection.insert(path);
    m_bytes+=removed?-clip->file.size:clip->file.size;
    if (clip->index.locked.contains(path)) m_locked+=removed?-1:1;
    emit dataChanged(index(row),index(row),{Qt::UserRole+2});
    emit selectionChanged();
}
void PackingList::all(bool check) { choose(check?m_paths:QStringList()); }
void PackingList::choose(const QStringList& paths) {
    m_selection.clear();
    for (const auto& path:paths) if (m_clips.item(path)) m_selection.insert(path);
    if (!m_paths.isEmpty()) emit dataChanged(index(0),index(rowCount()-1),{Qt::UserRole+2});
    recount();
}
QStringList PackingList::selection() const {
    QStringList result;
    for (const auto& path:std::as_const(m_paths)) if (m_selection.contains(path)) result.append(path);
    return result;
}
}
