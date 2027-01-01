#pragma once
#include "core/clip_library.h"
#include <QFrame>
#include <QKeySequence>
#include <QWidget>
#include <functional>
class QHBoxLayout;
class QComboBox;
class QSplitter;
class QTimer;
class QLabel;
class QLineEdit;
class QListWidget;
class QStackedWidget;
class QVBoxLayout;
namespace clipsapp {
class Button;
class ReviewPane;
class ClipListView;
class Keycaps;
class LibraryRowDelegate;
class ThumbnailCache;
struct LibraryItem { ClipEntry clip; bool favorite = false, fresh = false; };

// Type a game, pick a suggestion, press Enter. The files go into the folder of the game.
class ClassifyPopup final : public QFrame {
    Q_OBJECT
public:
    explicit ClassifyPopup(QWidget* parent);
    // The popup grows upwards from its anchor, the top right corner of what opened it.
    void open(int clipCount, const QList<QPair<QString, int>>& games, const QString& current, const QPoint& anchor);
signals:
    void chosen(const QString& game);
protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void hideEvent(QHideEvent* event) override;
private:
    void refill();
    void accept();
    QLabel* m_title; QLabel* m_note; QLineEdit* m_field; QListWidget* m_list; QList<QPair<QString, int>> m_games; QPoint m_anchor; bool m_images = false;
};

class LibraryPage final : public QWidget {
    Q_OBJECT
public:
    enum Filter { All, Favorites, Game, Bookmarked, Drafts, Yesterday };
    std::function<bool(const QString&)> hasDraft, isProtected;
    void updateProtection();
    std::function<QString(const QString&)> signets;
    std::function<QIcon(const QString&)> gameIcon;
    QWidget* searchBox() const { return m_search; }
    void updateFilters() {refresh();updateChips();}
    // The last four are those the heads of the columns add.
    enum Sort { Recent, Oldest, ByName, Largest, ByNameDesc, Smallest, Longest, Shortest };
    // One filter offered above the list.
    struct Chip { QString text; int count = 0; int filter = All; QString game; };
    void setChips(const QList<Chip>& chips);
    // Large thumbnails, or the list with its columns.
    void setGridView(bool grid);
    bool gridView() const { return m_gridView; }
    // The same page lists the clips, or the screenshots.
    enum Kind { Clips, Screenshots };
    explicit LibraryPage(ThumbnailCache* cache, Kind kind = Clips, QWidget* parent = nullptr);
    Kind kind() const { return m_kind; }
    // What the empty list of screenshots shows: the shortcut that takes one.
    void setScreenshotHint(const QKeySequence& hotkey);
    void setItems(QList<LibraryItem> items, qint64 limitBytes);
    void setFilter(Filter filter, const QString& game = {});
    void setLibraryPath(const QString& path) { if (path == m_path) return; m_path = path; refresh(); }
    void setLoading(bool loading) { if (loading == m_loading) return; m_loading = loading; refresh(); }
    void setBusy(bool trashing, bool sharing);
    void setReplayHint(const QKeySequence& hotkey, int seconds, bool canStart, bool running);
    QStringList selectedPaths() const;
    void select(const QStringList& paths);
    void clearSelection();
    void focusSearch();
    void shortcut(bool favorites);
    ReviewPane* review() const { return m_review; }
    bool revealFile(const QString& path);
    void releasePreview();
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;
    void rename(const QString& path);
    void classify();
    ClipListView* list() const { return m_list; }
signals:
    void openRequested(const QString& path);
    // Full-screen viewing of one clip, with the listed clips as the playlist to walk through.
    void viewRequested(const QStringList& playlist, int index);
    // A copy for Discord, straight away; or the compressor, which asks what for.
    void shareRequested(const QStringList& paths);
    void compressRequested(const QStringList& paths);
    void notice(const QString& title,const QString& detail);
    void protectionRequested(const QStringList& paths);
    void undoTrashRequested();
    void trashRequested(const QStringList& paths);
    void classifyRequested(const QStringList& paths, const QString& game);
    void favoriteRequested(const QStringList& paths, bool favorite);
    void renameRequested(const QString& path, const QString& name);
    void copyRequested(const QStringList& paths);
    void revealRequested(const QString& path);
    void startReplayRequested();
    void captureRequested(bool region);
    void chooseFolderRequested();
    void selectionBarVisible(bool visible);
    // A filter picked above the list, and the way the list is shown, for the window to keep.
    void filterChosen(int filter, const QString& game);
    void viewChosen(bool grid);
protected:
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
private:
    void buildViews(QVBoxLayout* layout, QHBoxLayout* head);
    void updateChips();
    void showReview();
    void revealSelection();
    void applySplit();
    QComboBox* m_dates;
    QSplitter* m_split;
    QHBoxLayout* m_work;
    ReviewPane* m_review;
    QTimer* m_showReview;
    Button* m_toggleReview;
    bool m_expanded=false, m_firstSplit=true;
    void updateColumns();
    QRect barRect() const;
    void refresh();
    void updateSelection();
    void showMenu(const QString& path, const QPoint& globalPosition);
    void view(const QString& path);
    void toggleFavorite();
    const LibraryItem* item(const QString& path) const;
    Kind m_kind; ThumbnailCache* m_cache; QList<LibraryItem> m_items; qint64 m_limit = 20000000; Filter m_filter = All; QString m_game, m_path; Sort m_sort = Recent;
    bool m_loading = false, m_trashing = false, m_sharing = false; QString m_sortName = QStringLiteral("Plus récents");
    QLabel* m_title; QLabel* m_subtitle; QWidget* m_search; QLineEdit* m_searchField; Button* m_sortButton;
    QStackedWidget* m_stack; ClipListView* m_list; LibraryRowDelegate* m_rows; QWidget* m_empty; QWidget* m_noMatch; Keycaps* m_keys; QLabel* m_emptyText; Button* m_startReplay;
    QFrame* m_bar; QLabel* m_barTitle; QLabel* m_barDetail; Button* m_classify; Button* m_share; Button* m_trash; Button* m_lock; ClassifyPopup* m_popup; QWidget* m_listHost;
    // The filters above the list, the two ways to show it, and the heads of the columns.
    bool m_gridView = false; QList<Chip> m_chipData; QWidget* m_chipStrip = nullptr; QVBoxLayout* m_chips = nullptr;
    QWidget* m_side = nullptr;
    QLabel* m_disk = nullptr;
    class Bar* m_diskBar = nullptr;
    Button* m_pick = nullptr;
    Button* m_fileSelection = nullptr;
    QWidget* m_heading = nullptr;
    Button* m_location = nullptr; class Segmented* m_viewToggle = nullptr;
    class LibraryGridDelegate* m_cards = nullptr; QWidget* m_columns = nullptr; QList<QWidget*> m_heads;
    QLabel* m_gameColumn=nullptr; QLabel* m_formatColumn=nullptr;
    // The selection is also dragged by its bar, from where the button went down.
    QPoint m_barPress; bool m_barHeld = false;
};
}
