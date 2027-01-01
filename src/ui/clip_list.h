#pragma once
#include <QListView>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QUrl>
#include <algorithm>
#include <functional>
class QLineEdit;
namespace clipsapp {
class ThumbnailCache;
namespace ClipRole {
enum { Path = Qt::UserRole + 1, Key, Header, Name, Detail, Game, Bytes, Modified, Favorite, Fresh, FitOk, FitText, Limit, ThumbPath, Failed, Day, DayCount, DayEnd, GameIcon };
}
// Starts a copy-only drag of real files towards another application.
bool startFileDrag(QWidget* source, const QList<QUrl>& urls);
QList<QUrl> existingFileUrls(const QStringList& paths);

// Exports real file URLs to the operating system rather than Qt model cells.
class ClipListModel final : public QStandardItemModel {
public:
    using QStandardItemModel::QStandardItemModel;
    QStringList mimeTypes() const override;
    QMimeData* mimeData(const QModelIndexList& indexes) const override;
    Qt::DropActions supportedDragActions() const override { return Qt::CopyAction; }
    Qt::DropActions supportedDropActions() const override { return Qt::CopyAction; }
};

class ClipListView;
class ClipRowDelegate : public QStyledItemDelegate {
public:
    enum Hit { Nothing, Check, Edit, Share, More, Copy, Play, Favorite };
    ClipRowDelegate(ClipListView* view, ThumbnailCache* cache);
    virtual QRectF scrubBox(const QRect&) const {return {};}
    virtual Hit hitTest(const QRect& row, const QModelIndex& index, const QPoint& position) const = 0;
    virtual QRect nameRect(const QRect& row, const QModelIndex& index) const = 0;
protected:
    void paintBackground(QPainter* painter, const QRectF& row, const QStyleOptionViewItem& option) const;
    // Returns false while the preview is still being read.
    bool paintThumbnail(QPainter* painter, const QRectF& rect, const QModelIndex& index, double radius, bool duration) const;
    ClipListView* m_view; ThumbnailCache* m_cache;
};
class LibraryRowDelegate final : public ClipRowDelegate {
public:
    using ClipRowDelegate::ClipRowDelegate;
    void setShowGame(bool show) { m_showGame = show; }
    // Pictures rather than clips: their size instead of the length and the tracks, and a copy of the image instead of a Discord copy.
    QRectF scrubBox(const QRect& rect) const override { return m_images?QRectF():layout(rect).thumb; }
    void setImages(bool images) { m_images = images; }
    // Closer rows, with the length, the weight and the date in columns that heads above the list name.
    void setDense(bool dense) { m_dense = dense; }
    static constexpr int tableMinimum = 940, denseGame = 175, denseFormat = 132;
    static constexpr int denseTime = 115, denseSize = 88, denseDuration = 52, denseGap = 12, denseEdge = 14;
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    Hit hitTest(const QRect& row, const QModelIndex& index, const QPoint& position) const override;
    QRect nameRect(const QRect& row, const QModelIndex& index) const override;
private:
    struct Layout { QRectF row, check, thumb, play, text, size, time, duration, edit, share, more, game, format, star; bool compact = false, table = false; };
    Layout layout(const QRect& item) const;
    void paintDense(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const;
    bool m_showGame = true, m_images = false, m_dense = false;
};
// The library as large thumbnails, several to a row; the title of a day runs across the whole width.
class LibraryGridDelegate final : public ClipRowDelegate {
public:
    using ClipRowDelegate::ClipRowDelegate;
    void setShowGame(bool show) { m_showGame = show; }
    QRectF scrubBox(const QRect& rect) const override { return m_images?QRectF():layout(rect).thumb; }
    void setImages(bool images) { m_images = images; }
    // The cards run on from day to day: each keeps a line above its picture, where the first of a day writes its name.
    void setDays(bool days) { m_days = days; }
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    Hit hitTest(const QRect& row, const QModelIndex& index, const QPoint& position) const override;
    QRect nameRect(const QRect& row, const QModelIndex& index) const override;
    // As many columns as cards about 250 px wide fit in the width.
    static int columns(int width) { return std::max(1, (width + 24) / 284); }
private:
    struct Layout { QRectF day, thumb, check, play, edit, share, more, name, facts; };
    Layout layout(const QRect& item) const;
    bool m_showGame = true, m_images = false, m_days = false;
    static constexpr int dayLine = 28;
};

class ClipListView final : public QListView {
    Q_OBJECT
public:
    explicit ClipListView(QWidget* parent = nullptr);
    ClipListModel* clips() const { return m_model; }
    void setRowDelegate(ClipRowDelegate* delegate);
    // Rows one under the other, or cards side by side that wrap to the width.
    void setGrid(bool grid);
    QStringList selectedPaths() const;
    void selectPaths(const QStringList& paths);
    int rowOf(const QString& path) const;
    QString pathAt(const QModelIndex& index) const { return index.data(ClipRole::Path).toString(); }
    const QImage* scrubFrame(const QString& key) const;
    QPoint hoverPosition() const { return m_hover; }
    bool keyboardFocus() const { return m_keyboard; }
    void beginRename(const QString& path);
    QMimeData* dragPayload() const;
    // The selection leaves as files, the drag having begun elsewhere than on its rows.
    void dragSelection() { startDrag(Qt::CopyAction); }
    // For the tests: what carries the files, so that nothing is really dropped on what lies under the pointer.
    void setFileDrag(std::function<bool(QWidget*, const QList<QUrl>&)> drag) { m_fileDrag = std::move(drag); }
signals:
    void openRequested(const QString& path);
    void actionRequested(int hit, const QString& path, const QPoint& globalPosition);
    void menuRequested(const QString& path, const QPoint& globalPosition);
    void renameRequested(const QString& path, const QString& name);
    void fileDragStarted(int count, int unavailable);
    void fileDragUnavailable();
protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void startDrag(Qt::DropActions supportedActions) override;
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
private:
    ClipRowDelegate::Hit hitAt(const QPoint& position, QModelIndex* index = nullptr) const;
    void finishRename(bool commit);
    class HoverFrames* m_scrub;
    ClipListModel* m_model; ClipRowDelegate* m_rows = nullptr; QPoint m_hover{-1, -1}; ClipRowDelegate::Hit m_pressed = ClipRowDelegate::Nothing; QPersistentModelIndex m_pressedIndex;
    QLineEdit* m_editor = nullptr; QString m_editing; bool m_keyboard = false; std::function<bool(QWidget*, const QList<QUrl>&)> m_fileDrag = startFileDrag;
};
}
