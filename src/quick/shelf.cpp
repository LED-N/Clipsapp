#include "shelf.h"
#include "core/i18n.h"
#include "core/game_identity.h"
#include <QCollator>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUrl>

namespace clipsapp::quick {
namespace {
QString fileAt(const QString& folder, const QString& file) { return QDir(folder).filePath(file); }
QJsonObject readJson(const QString& directory, const QString& name, int maximum, QString& error) {
    QFile file(fileAt(directory, name));
    if (!file.exists()) return {};
    if (file.open(QIODevice::ReadOnly) && file.size() <= maximum) {
        const auto doc = QJsonDocument::fromJson(file.readAll());
        if (doc.isObject()) return doc.object();
    }
    error = trText("Impossible de lire ") + name;
    return {};
}
bool saveJson(const QString& directory, const QString& name, const QJsonObject& json, int maximum) {
    QSaveFile file(fileAt(directory, name));
    const auto bytes = QJsonDocument(json).toJson(QJsonDocument::Compact);
    return bytes.size() <= maximum && QDir().mkpath(directory) && file.open(QIODevice::WriteOnly)
        && file.write(bytes) == bytes.size() && file.commit();
}
// The recent headings are the ones on Panorama. A quiet month shouldn't
// require one almost-empty row for every day on which a game was played.
const QLocale& calendar() {
    static const QLocale french(QLocale::French,QLocale::France);
    static const QLocale english(QLocale::English,QLocale::UnitedStates);
    return englishUi()?english:french;
}
QDate sectionFor(QDate day,QDate yesterday) {
    return day<yesterday ? QDate(day.year(),day.month(),1) : day;
}
QString monthTitle(QDate day) {
    auto title=calendar().toString(day,"MMMM yyyy");
    if (!title.isEmpty()) title[0]=title[0].toUpper();
    return title;
}
constexpr int marksLimit = 8 * 1024 * 1024;
constexpr int draftsLimit = 4 * 1024 * 1024;
}
QString durationText(qint64 ms, bool precision) {
    ms = std::max<qint64>(0, ms);
    const auto two = [](qint64 v) { return QString::number(v).rightJustified(2, '0'); };
    return (ms >= 3600000 ? two(ms / 3600000) + ":" : "") + two(ms / 60000 % 60) + ":" + two(ms / 1000 % 60)
        + (precision ? "." + two(ms / 10 % 100) : "");
}
QString searchable(QString text) {
    static const QRegularExpression accents(QStringLiteral("[\\p{Mn}’']"));
    return text.toCaseFolded().normalized(QString::NormalizationForm_D).remove(accents).simplified();
}
Index::Index(const QString& folder) : directory(folder), labels(fileAt(folder,"library-tags.json")) {
    labels.load(error);
    // Keep user choices independent of the thumbnail cache. Defer opening
    // an image until its game actually becomes visible.
    const QDir icons(fileAt(folder,"game-icons"));
    for (const auto& file:icons.entryInfoList({"user-*.png"},QDir::Files|QDir::NoSymLinks)) {
        const auto key=file.completeBaseName().mid(5);
        if (!key.isEmpty() && key==gameKey(key) && file.size()>0 && file.size()<=65536)
            userLogos.insert(key,QUrl::fromLocalFile(file.filePath()).toString());
    }
    const auto doc = readJson(directory, "clip-marks.json", marksLimit, error);
    for (const auto& value : doc["protected"].toArray()) if (!value.toString().isEmpty()) locked.insert(value.toString());
    const auto times = doc["clips"].toObject(), texts = doc["labels"].toObject();
    for (auto it = times.begin(); it != times.end(); ++it) {
        const auto names = texts[it.key()].toObject();
        auto& list = marks[it.key()];
        for (const auto& t : it.value().toArray()) {
            if (list.size() >= 200) break;
            const auto time = t.toInteger();
            list.insert(time, names[QString::number(time)].toString().left(100));
        }
    }
    const auto kept = readJson(directory, "editor-drafts.json", draftsLimit, error)["drafts"].toArray();
    for (const auto& value : kept) {
        const auto obj = value.toObject();
        const auto path = obj["path"].toString();
        ClipEdit edit;
        if (!path.isEmpty() && drafts.size() < 1024 && editFromJson(obj["edit"].toObject(),edit))
            drafts.insert(path,{obj["identity"].toString(),edit,obj["position"].toInteger()});
    }
    cache.setPreviewSize({320,180}, 8192);
    cache.setStorage(fileAt(directory,"cache/previews"));
}
bool Index::saveMarks() const {
    QJsonObject times, names;
    for (auto it = marks.cbegin(); it != marks.cend(); ++it) {
        QJsonArray at; QJsonObject text;
        for (auto m = it->cbegin(); m != it->cend(); ++m) {
            at.append(double(m.key()));
            if (!m.value().isEmpty()) text[QString::number(m.key())] = m.value();
        }
        if (!at.isEmpty()) times[it.key()] = at;
        if (!text.isEmpty()) names[it.key()] = text;
    }
    return saveJson(directory, "clip-marks.json", {{"version",3},{"clips",times},{"labels",names},
                    {"protected",QJsonArray::fromStringList(locked.values())}},marksLimit);
}
bool Index::saveDrafts() const {
    QJsonArray entries;
    for (auto it = drafts.cbegin(); it != drafts.cend(); ++it)
        entries.append(QJsonObject{{"path",it.key()},{"identity",it->identity},{"position",it->position},{"edit",editToJson(it->edit)}});
    return entries.size() <= 1024 && saveJson(directory, "editor-drafts.json",{{"version",2},{"drafts",entries}}, draftsLimit);
}
QString Index::logo(const QString& game) const {
    static const QHash<QString, QString> built{{"arcraiders","arc.png"},{"fortnite","fortnite.png"},
        {"deadbydaylight","dbd.png"},{"easportsfc27","fc27.png"},{"arksurvivalascended","ark.jpg"}};
    const auto key = gameKey(game);
    if (const auto custom=userLogos.value(key); !custom.isEmpty()) return custom;
    if (built.contains(key)) return "qrc:/games/" + built.value(key);
    if (const auto found=logos.value(key); !found.isEmpty()) return found;
    if (key=="novastrike" || key=="turboball" || key=="skylinerally")
        return "image://art/insignia/"+key;
    return {};
}
void Index::move(const QString& from, const QString& to) {
    if (from == to) return;
    imageRevisions.remove(from);
    if (to.isEmpty()) { marks.remove(from); drafts.remove(from); locked.remove(from); fresh.remove(from); return; }
    if (marks.contains(from)) marks[to] = marks.take(from);
    if (drafts.contains(from)) drafts[to] = drafts.take(from);
    if (locked.remove(from)) locked.insert(to);
    if (fresh.remove(from)) fresh.insert(to);
}
QVariantList Index::bookmarks(const QString& path) const {
    QVariantList list;
    const auto times = marks.value(path);
    for (auto it = times.cbegin(); it != times.cend(); ++it)
        list.append(QVariantMap{{"time",it.key()},{"label",it.value()},{"clock",durationText(it.key(),true)}});
    return list;
}
MediaItem::MediaItem(Index& catalog, ClipEntry entry, QObject* parent)
    : QObject(parent), index(catalog), file(std::move(entry)), key(ThumbnailCache::keyFor(file.path,file.size,file.modified)) { update(); }
MediaItem::~MediaItem() {
    if (observers) index.cache.watch(key,file.path,false);
}
void MediaItem::watch(bool visible) {
    if (visible) {
        if (++observers==1) index.cache.watch(key,file.path,true);
    } else if (observers && --observers==0) index.cache.watch(key,file.path,false);
}
void MediaItem::update() {
    favorite = index.labels.isFavorite(file.path);
    game = index.labels.gameFor(file.path, file.game);
    displayGame = game.isEmpty() || game=="Non classé" ? trText("Non classé") : game;
    const auto day = file.modified.date();
    const auto today=QDate::currentDate();
    date = day == today.addDays(-1) ? trText("Hier") : dateGroupTitle(day,today);
    cardDate = day<today.addDays(-1) ? calendar().toString(day,trText("d MMM")) : QString();
    time = file.modified.time().toString("HH:mm");
    const auto saved = index.drafts.constFind(file.path);
    draft = saved != index.drafts.cend() && (saved->identity.isEmpty() ||
        saved->identity == QString("%1/%2").arg(file.size).arg(file.modified.toMSecsSinceEpoch()));
    const auto labels = index.marks.value(file.path);
    terms = searchable(file.name + ' ' + displayGame + ' ' + date + ' ' + time + ' ' + day.toString(englishUi()?"MM/dd/yyyy":"dd/MM/yyyy") + ' ' +
        (labels.isEmpty() ? QString() : trText("signet ") + labels.values().join(' ')) + (draft ? trText(" brouillon") : "") + (favorite ? trText(" favori") : ""));
    emit changed();
}
qint64 MediaItem::duration() const { const auto* meta = index.cache.meta(key); return meta ? meta->durationMs : 0; }
QVariantMap MediaItem::details() const {
    const auto* meta = index.cache.meta(key);
    const auto ms = meta ? meta->durationMs : 0;
    const auto size = meta ? meta->size : QSize();
    const auto thumb = index.cache.storedPath(key);
    QString url;
    const auto revision=index.imageRevisions.value(file.path);
    const auto suffix=revision ? QString("?v=%1").arg(revision) : QString();
    if (!thumb.isEmpty()) url = QUrl::fromLocalFile(thumb).toString()+suffix;
    else if (const auto* resident = index.cache.resident(key); resident && !resident->image.isNull())
        url = "image://art/preview/" + QString::fromLatin1(key.toUtf8().toBase64(QByteArray::Base64UrlEncoding));
    return {{"path",file.path},{"name",file.name},{"game",displayGame},
        {"imageUrl",isImageFile(file.path)?QUrl::fromLocalFile(file.path).toString()+suffix:QString()},
        {"logo",index.logo(game)},{"format",file.format},{"date",date},{"time",time},
        {"cardDate",cardDate},
        {"bytes",file.size},{"size",formatBytes(file.size)},{"favorite",favorite},{"draft",draft},
        {"marks",index.bookmarks(file.path)},{"locked",index.locked.contains(file.path)},{"fresh",index.fresh.contains(file.path)},
        {"compressed",index.cache.compressed(key).value_or(false)},{"duration",ms},{"clock",ms ? durationText(ms) : QString()},
        {"width",size.width()},{"height",size.height()},{"fps",meta ? qRound(meta->fps) : 0},
        {"tracks",meta ? meta->tracks : 0},{"thumbnail",url},{"failed",meta && meta->gaveUp()}};
}
void MediaItem::request(bool invalid) {
    if (invalid) index.cache.lostPreview(key);
    index.cache.request(key,file.path);
}
Shelf::Shelf(Index& catalog, bool images, QObject* parent) : QAbstractListModel(parent), m_index(catalog), m_images(images) {
    if (images) m_columns = 3;
    m_resort.setInterval(260); m_resort.setSingleShot(true);
    connect(&m_resort,&QTimer::timeout,this,[this]{
        if (m_sort==3) rebuild();
        if (m_packingTimes) emit durationsChanged();
    });
    connect(&m_index.cache, &ThumbnailCache::ready,this,[this](const QString& key) {
        if (auto* entry = m_byKey.value(key)) {
            emit entry->changed();
            if (entry->marked) emit statisticsChanged();
            if (m_sort==3 || m_packingTimes) m_resort.start();
        }
    });
}
QHash<int, QByteArray> Shelf::roleNames() const { return {{Heading,"heading"},{GroupSize,"groupSize"},{Cells,"cells"},{Folder,"folder"}}; }
QVariant Shelf::data(const QModelIndex& idx, int role) const {
    if (!idx.isValid() || idx.row() < 0 || idx.row() >= m_rows.size()) return {};
    const auto& row = m_rows[idx.row()];
    switch (role) {
        case Heading: return row.heading;
        case GroupSize: return row.group;
        case Folder: return row.folder;
        case Cells: {
            QVariantList cells;
            for (auto* item : row.cells) cells.push_back(QVariant::fromValue(item));
            return cells;
        }
    }
    return {};
}
void Shelf::replace(const QList<ClipEntry>& files, const QStringList& wanted) {
    const auto today=QDate::currentDate();
    const bool dateChanged=m_today!=today;
    m_today=today;
    // Do not rebuild or resort a library of thousands of videos when only a
    // screenshot changed, or on the watcher's second event for the same file.
    if (m_loaded && !dateChanged && wanted.isEmpty() && files.size()==m_files.size() &&
        std::equal(files.cbegin(),files.cend(),m_files.cbegin(),[](const ClipEntry& a,const MediaItem* current) {
            const auto& b=current->file;
            return a.path==b.path && a.size==b.size && a.modified==b.modified && a.game==b.game && a.name==b.name && a.format==b.format;
        })) return;
    auto old = std::move(m_byPath);
    m_byPath.clear(); m_byKey.clear(); m_files.clear();
    for (const auto& file : files) {
        if (m_byPath.contains(file.path)) continue;
        auto* entry = old.take(file.path);
        if (entry && entry->file.modified == file.modified && entry->file.size == file.size) {
            if (dateChanged || file.name!=entry->file.name || file.game!=entry->file.game || file.format!=entry->file.format ||
                wanted.contains(file.path)) {
                entry->file = file; entry->update();
            }
        } else {
            if (entry) entry->deleteLater();
            entry = new MediaItem(m_index,file,this);
        }
        m_files.append(entry);
        m_byPath.insert(file.path,entry); m_byKey.insert(entry->key,entry);
    }
    m_loaded = true;
    rebuild();
    if (!wanted.isEmpty()) {
        for (const auto& path : wanted) if (!m_order.contains(path) && m_byPath.contains(path)) { resetFilters(); break; }
        choose(wanted);
        if (!m_selection.isEmpty()) emit reveal(rowOf(m_selection.first()));
    }
    for (auto* entry : std::as_const(old)) entry->deleteLater();
}
void Shelf::refreshLogos(const QSet<QString>& keys) {
    if (keys.isEmpty() || m_files.isEmpty()) return;
    bool changed=false;
    for (auto& value : m_games) {
        auto group=value.toMap();
        const auto game=group["name"].toString();
        if (!keys.contains(gameKey(game))) continue;
        group["logo"]=m_index.logo(game);
        value=group;
        changed=true;
    }
    if (!changed) return;
    emit gamesChanged();
    for (auto* entry : std::as_const(m_files))
        if (entry->observers && keys.contains(gameKey(entry->game))) emit entry->changed();
    if (m_single && !m_single->observers && keys.contains(gameKey(m_single->game))) emit m_single->changed();
}
void Shelf::refresh(const QStringList& paths) {
    for (const auto& path : paths) if (auto* entry = item(path)) entry->update();
    rebuild();
}
void Shelf::rememberScroll(int row, double offset) {
    if (row<0 || row>=m_rows.size() || m_rows.at(row).cells.isEmpty()) return;
    const auto& file=m_rows.at(row).cells.first()->file.path;
    const bool changed=file!=m_topFile && (row>0 || !m_topFile.isEmpty());
    m_topFile=file;
    m_topOffset=std::clamp(offset,0.,1.);
    if (changed) emit scrolled();
}
QPointF Shelf::scrollTarget() const {
    return {double(rowOf(m_topFile)),m_topOffset};
}
void Shelf::forgetScroll() {
    m_topFile.clear(); m_topOffset=0;
    emit returnToStart();
}
void Shelf::setGrid(bool grid) {
    if (m_grid == grid) return;
    m_grid = grid;
    arrange(); emit viewChanged();
    if (!m_selection.isEmpty()) emit reveal(rowOf(m_selection.last()));
}
void Shelf::setColumns(int columns) {
    columns = std::clamp(columns,1,16);
    if (m_columns == columns) return;
    m_columns = columns;
    if (m_grid) arrange();
    emit changed();
}
void Shelf::setQuery(const QString& query) { if (m_query != query) { m_query = query; forgetScroll(); rebuild(); } }
void Shelf::sortBy(int key, bool desc) {
    m_sort=key; m_desc=desc;
    if (!m_images && m_sort!=3 && !m_packingTimes) m_index.cache.cancelHeaders();
    forgetScroll(); rebuild();
}
void Shelf::requestDurations(bool forCompression) {
    if (m_images) return;
    m_packingTimes=forCompression;
    if (m_sort!=3 && !forCompression) { m_index.cache.cancelHeaders(); return; }
    QList<QPair<QString,QString>> query;
    const auto& entries=forCompression?m_files:m_visible;
    for (const auto* media:entries) if (!m_index.cache.meta(media->key)) query.append({media->key,media->path()});
    m_index.cache.requestMarks(query,true);
}
void Shelf::setPeriod(int period) {
    if (period<0 || period>4 || m_images) return;
    if (m_filter=="yesterday") m_filter="all";
    else if (m_period==period) return;
    m_period=period;
    forgetScroll();
    rebuild();
}
void Shelf::show(const QString& filter, const QString& game) {
    const bool reset=!m_images && m_period && (filter=="all" || filter=="yesterday");
    if (m_filter == filter && m_game == game && !reset) return;
    if (reset) m_period=0;
    m_filter = filter; m_game = game; forgetScroll(); rebuild();
}
void Shelf::retranslate() {
    if (m_game=="Non classé" || m_game=="Uncategorized") m_game=trText("Non classé");
    for (auto* entry:std::as_const(m_files)) entry->update();
    rebuild();
    emit statisticsChanged();
}
void Shelf::resetFilters() {
    m_period=0; m_starsOnly=false; m_filter="all"; m_game.clear(); m_query.clear();
    m_sort=0; m_desc=true; m_resort.stop();
    if (!m_images && !m_packingTimes) m_index.cache.cancelHeaders();
    forgetScroll(); rebuild();
}
void Shelf::rebuild() {
    m_visible.clear(); m_order.clear(); m_total = 0;
    const auto words = searchable(m_query).split(' ',Qt::SkipEmptyParts);
    QHash<QString,int> categories; QStringList names;
    int yesterday = 0, stars = 0, pins = 0, drafts = 0;
    const auto today = QDate::currentDate();
    // Never leave an invisible shortcut selected when its last clip disappears.
    if (!m_images && ((m_filter=="drafts" && std::none_of(m_files.cbegin(),m_files.cend(),[](const auto* e){return e->draft;})) ||
        (m_filter=="yesterday" && std::none_of(m_files.cbegin(),m_files.cend(),[today](const auto* e){return e->file.modified.date()==today.addDays(-1);}))))
        m_filter="all";
    for (auto* entry : std::as_const(m_files)) {
        const auto& file = entry->file;
        const auto& game = entry->displayGame;
        if (!categories.contains(game)) names.append(game);
        ++categories[game];
        const bool prev = file.modified.date() == today.addDays(-1);
        const bool bookmarked = !m_index.marks.value(file.path).isEmpty();
        yesterday += prev; stars += entry->favorite; pins += bookmarked; drafts += entry->draft;
        const qint64 age=file.modified.date().daysTo(today);
        if ((m_period && age<0) || (m_period==1 && age!=0) || (m_period==2 && age!=1) ||
            (m_period==3 && age>=7) || (m_period==4 && age>=30) ||
            (m_starsOnly && !entry->favorite) || (m_filter=="yesterday" && !prev) || (m_filter=="today" && age!=0) ||
            (m_filter=="week" && (age<0 || age>=7)) || (m_filter=="month" && (age<0 || age>=30)) ||
            (m_filter=="favorites" && !entry->favorite) ||
            (m_filter=="marks" && !bookmarked) || (m_filter=="drafts" && !entry->draft) ||
            (!m_game.isEmpty() && game!=m_game) ||
            !std::all_of(words.begin(),words.end(),[&](const QString& word) { return entry->terms.contains(word); })) continue;
        m_total += file.size;
        m_visible.append(entry);
    }
    if (!m_images && (m_sort==3 || m_packingTimes)) requestDurations(m_packingTimes);
    m_counts = {m_files.size(),yesterday,stars,pins,drafts};
    QVariantList games;
    games.reserve(names.size());
    for (const auto& name : std::as_const(names))
        games.append(QVariantMap{{"name",name},{"count",categories.value(name)},{"logo",m_index.logo(name)}});
    if (m_games!=games) {
        m_games.swap(games);
        emit gamesChanged();
    }
    QCollator collator; collator.setCaseSensitivity(Qt::CaseInsensitive); collator.setNumericMode(true);
    std::stable_sort(m_visible.begin(),m_visible.end(),[&](const MediaItem* a, const MediaItem* b) {
        if (m_desc) std::swap(a,b);
        switch (m_sort) {
            case 1: return collator.compare(a->file.name,b->file.name) < 0;
            case 2: return a->file.size < b->file.size;
            case 3: return a->duration() < b->duration();
            case 4: return collator.compare(a->displayGame,b->displayGame) < 0;
            default: return a->file.modified < b->file.modified;
        }
    });
    for (int i = 0; i < count(); ++i) m_order[m_visible.at(i)->file.path] = i;
    arrange();
    choose(m_selection);
    emit changed();
}
void Shelf::arrange() {
    QList<Row> rows;
    QHash<QString,int> positions; positions.reserve(count());
    int start = 0;
    const bool groups = !m_images && m_grid && m_sort == 0;
    const int columns = m_grid ? m_columns : 1;
    const auto yesterday=m_today.addDays(-1);
    while (start < count()) {
        int end = start+1;
        const auto& first = m_visible[start];
        const auto day=first->file.modified.date();
        const auto section=sectionFor(day,yesterday);
        if (!groups) end = count();
        else while (end < count() && section==sectionFor(m_visible[end]->file.modified.date(),yesterday)) ++end;
        for (int pos = start; pos < end; pos += columns) {
            Row row;
            if (pos == start && groups) { row.heading = day<yesterday ? monthTitle(day) : first->date; row.group = end-start; }
            row.cells = m_visible.mid(pos, std::min(columns,end-pos));
            row.folder = groups && end==count() && row.cells.size() < columns && m_period==0 && m_filter=="all" && m_query.isEmpty() && m_game.isEmpty();
            for (const auto* file : std::as_const(row.cells)) positions[file->file.path] = int(rows.size());
            rows.append(std::move(row));
        }
        start = end;
    }
    if (rows==m_rows) return;
    // Give ListView exact removals before rebinding the common rows. A reset
    // to fewer results leaves asynchronous delegates for now invalid indexes.
    // Keeping the existing rows also preserves the thumbnail items on screen
    // when a change only affects a later date group.
    const int before=rowCount(), after=int(rows.size()), common=std::min(before,after);
    int first=0, last=common-1;
    while (first<common && m_rows.at(first)==rows.at(first)) ++first;
    while (last>first && m_rows.at(last)==rows.at(last)) --last;
    if (after<before) {
        beginRemoveRows({},after,before-1);
        m_rows.resize(after);
        endRemoveRows();
    }
    for (int i=first;i<=last;++i) m_rows[i]=std::move(rows[i]);
    if (first<=last) emit dataChanged(index(first),index(last));
    if (after>before) {
        beginInsertRows({},before,after-1);
        m_rows.reserve(after);
        for (int i=before;i<after;++i) m_rows.append(std::move(rows[i]));
        endInsertRows();
    }
    m_row.swap(positions);
    emit arranged();
}
int Shelf::position(const QString& path) const { return m_order.value(path,-1); }
int Shelf::rowOf(const QString& path) const { return m_row.value(path,-1); }
QVariantMap Shelf::summary() const {
    static const QHash<QString,QString> names{{"all","Tous les clips"},{"yesterday","Hier"},{"favorites","Favoris"},{"marks","Signets"},{"drafts","Brouillons"}};
    return {{"total",m_files.size()},{"bytes",m_total},{"size",formatBytes(m_total)},{"game",m_game},{"heading",m_game.isEmpty()?trText(names.value(m_filter)):m_game}};
}
QVariantMap Shelf::selectedInfo() const {
    int locked = 0, stars = 0; qint64 bytes = 0, ms = 0;
    for (const auto& path : m_selection) if (auto* entry = item(path)) {
        locked += m_index.locked.contains(path); stars += entry->favorite; ms += entry->duration(); bytes += entry->file.size;
    }
    return {{"bytes",bytes},{"size",formatBytes(bytes)},{"time",durationText(ms)},{"locked",locked},{"stars",stars}};
}
void Shelf::choose(const QStringList& paths) {
    QSet<QString> seen;
    QStringList kept;
    for (const auto& path : paths) if (m_order.contains(path) && !seen.contains(path)) {
        seen.insert(path); kept.append(path);
    }
    auto old = m_selection;
    m_selection = kept;
    if (kept.isEmpty()) { m_anchor.clear(); m_focus.clear(); }
    else if (!seen.contains(m_focus)) m_focus=kept.constLast();
    for (const auto& path : std::as_const(old)) if (!seen.contains(path)) if (auto* file = item(path)) {
        file->marked = false; emit file->selectedChanged();
    }
    for (const auto& path : std::as_const(kept)) if (auto* file = item(path); file && !file->marked) {
        file->marked = true; emit file->selectedChanged();
    }
    if (old!=m_selection || m_single!=single()) {
        m_single=single();
        emit selectionChanged();
    }
    emit statisticsChanged();
}
void Shelf::select(const QString& path, bool extra, bool range) {
    const int to = position(path), from = position(m_anchor);
    if (to < 0) return;
    m_focus=path;
    auto paths = extra ? m_selection : QStringList();
    if (range && from >= 0) {
        for (int i = std::min(from,to); i <= std::max(from,to); ++i) paths.append(m_visible.at(i)->file.path);
    } else {
        m_anchor = path;
        if (!paths.removeAll(path)) paths.append(path);
    }
    choose(paths);
}
void Shelf::step(int key,bool extend) {
    if (m_visible.isEmpty()) return;
    const auto index=position(m_focus);
    int target=std::max(0,index);
    if (key==Qt::Key_Home) target=0;
    else if (key==Qt::Key_End) target=count()-1;
    else if (index>=0) {
        if (key==Qt::Key_Left || key==Qt::Key_Right) target=std::clamp(index+(key==Qt::Key_Left?-1:1),0,count()-1);
        else if (key==Qt::Key_Down || key==Qt::Key_Up) {
            // A date can end with an incomplete row. Use actual row positions
            // rather than adding the nominal number of columns to the index.
            const auto row=rowOf(m_focus), destination=row+(key==Qt::Key_Up?-1:1);
            if (row<0 || destination<0 || destination>=m_rows.size()) return;
            const auto& cells=m_rows.at(destination).cells;
            const auto column=m_rows.at(row).cells.indexOf(m_visible.at(index));
            target=position(cells.at(std::clamp<qsizetype>(column,0,cells.size()-1))->file.path);
        } else return;
    }
    const auto path=m_visible.at(target)->file.path;
    if (extend && index>=0 && position(m_anchor)<0) m_anchor=m_focus;
    select(path,false,extend && index>=0);
    emit reveal(rowOf(path));
}
void Shelf::selectAll() { QStringList paths; for (const auto* file : std::as_const(m_visible)) paths.append(file->file.path); choose(paths); }
void Shelf::clear() { m_anchor.clear(); choose({}); }
}
