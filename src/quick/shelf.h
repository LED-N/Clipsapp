#pragma once
#include "core/clip_library.h"
#include "ui/thumbnail_cache.h"
#include <QAbstractListModel>
#include <QJsonObject>
#include <QPointer>
#include <QPointF>
#include <QVariantMap>
#include <functional>

namespace clipsapp::quick {
struct Draft { QString identity; ClipEdit edit; qint64 position = 0; };
class Index {
public:
    explicit Index(const QString& directory);
    QString directory;
    LibraryLabels labels;
    ThumbnailCache cache;
    QHash<QString, QMap<qint64, QString>> marks;
    QHash<QString, Draft> drafts;
    QSet<QString> locked;
    QSet<QString> fresh;
    QHash<QString,quint64> imageRevisions;
    QHash<QString, QString> logos, userLogos;
    QString error;
    bool saveMarks() const;
    bool saveDrafts() const;
    QString logo(const QString& game) const;
    void move(const QString& from, const QString& to);
    QVariantList bookmarks(const QString& path) const;
};

class MediaItem final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString path READ path CONSTANT)
    Q_PROPERTY(QString fileKey MEMBER key CONSTANT)
    Q_PROPERTY(QVariantMap details READ details NOTIFY changed)
    Q_PROPERTY(bool selected READ selected NOTIFY selectedChanged)
public:
    MediaItem(Index& index, ClipEntry file, QObject* parent);
    ~MediaItem() override;
    int observers=0;
    Index& index;
    ClipEntry file;
    // Keep game stable for saved categories, export destinations and per-game mixes.
    QString key, game, displayGame, terms, date, time, cardDate;
    bool marked = false, favorite = false, draft = false;
    QString path() const { return file.path; }
    bool selected() const { return marked; }
    void update();
    QVariantMap details() const;
    Q_INVOKABLE void request(bool invalid = false);
    Q_INVOKABLE void watch(bool visible);
    qint64 duration() const;
signals:
    void changed();
    void selectedChanged();
};

// ListView virtualizes the rows. Stable items keep selection, pending decoding
// and the editor independent of row recycling and the active grid density.
class Shelf final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QVariantMap summary READ summary NOTIFY changed)
    Q_PROPERTY(QVariantList games READ games NOTIFY gamesChanged)
    Q_PROPERTY(QVariantList counts READ counts NOTIFY changed)
    Q_PROPERTY(QStringList selection READ selection NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap selectedInfo READ selectedInfo NOTIFY statisticsChanged)
    Q_PROPERTY(clipsapp::quick::MediaItem* single READ single NOTIFY selectionChanged)
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY changed)
    Q_PROPERTY(int columns READ columns WRITE setColumns NOTIFY changed)
    Q_PROPERTY(bool grid READ grid WRITE setGrid NOTIFY viewChanged)
    Q_PROPERTY(int sortKey READ sortKey NOTIFY changed)
    Q_PROPERTY(bool descending READ descending NOTIFY changed)
    Q_PROPERTY(QString filter READ filter NOTIFY changed)
    Q_PROPERTY(int period MEMBER m_period WRITE setPeriod NOTIFY changed)
    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(bool starsOnly MEMBER m_starsOnly WRITE setStarsOnly NOTIFY changed)
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
public:
    enum Role { Heading = Qt::UserRole + 1, GroupSize, Cells, Folder };
    explicit Shelf(Index& catalog, bool images, QObject* parent);
    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    void refreshLogos(const QSet<QString>& games);
    void retranslate();
    void replace(const QList<ClipEntry>& files, const QStringList& wanted = {});
    void refresh(const QStringList& paths);
    int count() const { return int(m_visible.size()); }
    bool loaded() const { return m_loaded; }
    bool images() const { return m_images; }
    bool grid() const { return m_grid; }
    void setGrid(bool grid);
    void setPeriod(int period);
    void setStarsOnly(bool on) { if (m_starsOnly!=on) { m_starsOnly=on; forgetScroll(); rebuild(); } }
    int columns() const { return m_columns; }
    void setColumns(int columns);
    QString query() const { return m_query; }
    void setQuery(const QString& query);
    int sortKey() const { return m_sort; }
    bool descending() const { return m_desc; }
    QString filter() const { return m_filter; }
    QStringList selection() const { return m_selection; }
    QVariantMap selectedInfo() const;
    MediaItem* single() const { return m_selection.size() == 1 ? item(m_selection.first()) : nullptr; }
    QVariantMap summary() const;
    QVariantList games() const { return m_games; }
    QVariantList counts() const { return m_counts; }
    const QList<MediaItem*>& all() const { return m_files; }
    Q_INVOKABLE MediaItem* item(const QString& path) const { return m_byPath.value(path); }
    Q_INVOKABLE MediaItem* at(int index) const { return m_visible.value(index); }
    Q_INVOKABLE int position(const QString& path) const;
    Q_INVOKABLE int rowOf(const QString& path) const;
    Q_INVOKABLE void sortBy(int key, bool descending);
    void requestDurations(bool forCompression);
    Q_INVOKABLE void show(const QString& filter, const QString& game = {});
    Q_INVOKABLE void select(const QString& path, bool extra = false, bool range = false);
    Q_INVOKABLE void choose(const QStringList& paths);
    // A row number is unstable when another capture arrives. Remember the
    // first visible path and the fraction scrolled within its row instead.
    Q_INVOKABLE void rememberScroll(int row, double offset);
    Q_INVOKABLE QPointF scrollTarget() const;
    Q_INVOKABLE void step(int key, bool extend);
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void clear();
    Q_INVOKABLE void resetFilters();
signals:
    void changed();
    void gamesChanged();
    void viewChanged();
    void scrolled();
    void selectionChanged();
    void statisticsChanged();
    void durationsChanged();
    void arranged();
    void returnToStart();
    void reveal(int row);
private:
    struct Row {
        QString heading;
        int group = 0;
        QList<MediaItem*> cells;
        bool folder = false;
        bool operator==(const Row& other) const {
            return group==other.group && folder==other.folder && heading==other.heading && cells==other.cells;
        }
    };
    Index& m_index;
    int m_period=0;
    bool m_starsOnly=false, m_packingTimes=false;
    bool m_images, m_grid = true, m_desc = true, m_loaded = false;
    int m_columns = 4, m_sort = 0;
    QString m_query, m_filter = "all", m_game, m_anchor, m_focus;
    QVariantList m_games, m_counts;
    QList<MediaItem*> m_files, m_visible;
    QHash<QString, MediaItem*> m_byPath, m_byKey;
    QHash<QString, int> m_order, m_row;
    QStringList m_selection;
    QPointer<MediaItem> m_single;
    QDate m_today;
    QString m_topFile;
    double m_topOffset = 0;
    void forgetScroll();
    QList<Row> m_rows;
    qint64 m_total = 0;
    QTimer m_resort;
    void rebuild();
    void arrange();
};
QString durationText(qint64 milliseconds, bool precision = false);
QString searchable(QString text);
}
