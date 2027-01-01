#include "panorama.h"
#include <QPointer>
#include <QApplication>
#include <QDateTime>
#include "clip_editor.h"
#include "video_canvas.h"
#include "video_surface.h"
#include "clip_timeline.h"
#include "layout_keys.h"
#include "widgets.h"
#include "core/clip_library.h"
#include "core/variant.h"
#include <QDir>
#include <QGuiApplication>
#include <QInputMethod>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMenu>
#include <QPainter>
#include <QSaveFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QKeyEvent>
#include <QMouseEvent>
#include <functional>
#include <QLineEdit>
#include <QLocale>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <cmath>
#include <limits>
namespace clipsapp {
namespace {
const double ratios[]{0, 16.0 / 9, 9.0 / 16, 1, 0};
const char* const ratioNames[]{"Entier", "16:9", "9:16", "1:1", "Libre"};
// The height of the side from which what exports the clip stands at its foot, with its pages above it.
constexpr int exportRoom = 500;
// The line between the preview and the timeline. Dragged, it gives height to one and takes it from the other.
class SplitGrip final : public QWidget {
public:
    std::function<void(int)> moved; std::function<void()> reset;
    SplitGrip() {
        setFixedHeight(10); setCursor(Qt::SizeVerCursor); setAttribute(Qt::WA_Hover); setObjectName("editor-grip");
        setToolTip(tip(QStringLiteral("Partage entre l'aperçu et la timeline"), {}, {{QStringLiteral("Glisser"), QStringLiteral("Vers le bas, l'aperçu grandit ; vers le haut, la timeline prend de la hauteur.")}, {QStringLiteral("Double-clic"), QStringLiteral("Revenir au partage qui montre toutes les pistes.")}}));
    }
protected:
    void paintEvent(QPaintEvent*) override { QPainter painter(this); painter.setRenderHint(QPainter::Antialiasing); painter.setPen(Qt::NoPen); painter.setBrush(m_held || underMouse() ? tk::control : tk::lineStrong); painter.drawRoundedRect(QRectF(width() / 2.0 - 22, height() / 2.0 - 1.5, 44, 3), 1.5, 1.5); }
    void mousePressEvent(QMouseEvent* event) override { if (event->button() != Qt::LeftButton) return; m_held = true; m_last = event->globalPosition().y(); update(); }
    void mouseMoveEvent(QMouseEvent* event) override { if (!m_held) return; const int delta = qRound(event->globalPosition().y() - m_last); if (delta && moved) { moved(delta); m_last += delta; } }
    void mouseReleaseEvent(QMouseEvent*) override { m_held = false; update(); }
    void mouseDoubleClickEvent(QMouseEvent*) override { if (reset) reset(); }
private:
    bool m_held = false; double m_last = 0;
};
QVBoxLayout* section(QVBoxLayout* parent, const QString& title, const QString& iconName, QList<QWidget*>* pages = nullptr) {
    // A section is a page of the side, shown when its tab is chosen; the first one is shown to begin with.
    if (pages) {
        auto* page = new QWidget; page->setObjectName(QStringLiteral("editor-page-%1").arg(pages->size())); auto* content = new QVBoxLayout(page); content->setContentsMargins(0, 0, 0, 0); content->setSpacing(10);
        if (!pages->isEmpty()) page->hide();
        parent->addWidget(page); pages->append(page); return content;
    }
    auto* layout = new QVBoxLayout; layout->setSpacing(10); auto* head = new QHBoxLayout; head->addWidget(caption(title)); head->addStretch();
    if (!iconName.isEmpty()) head->addWidget(new IconLabel(iconName, tk::text3));
    layout->addLayout(head); parent->addLayout(layout); return layout;
}
QString joined(const QStringList& names) { return names.size() > 1 ? names.mid(0, names.size() - 1).join(QStringLiteral(", ")) + QStringLiteral(" et ") + names.last() : names.join(QString()); }
QString remainingText(qint64 seconds) { seconds = std::max<qint64>(1, seconds); return seconds >= 60 ? QStringLiteral("%1 min %2 s").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0')) : QStringLiteral("%1 s").arg(seconds); }
// Échap does not close it while the export runs: only « Annuler l'export » stops it.
class ExportDialog final : public ModalDialog {
public:
    explicit ExportDialog(QWidget* parent) : ModalDialog(parent, 500) {}
    void unlock() { m_locked = false; }
    void reject() override { if (!m_locked) ModalDialog::reject(); }
private:
    bool m_locked = true;
};
}
ClipEditor::ClipEditor(QWidget* parent) : QWidget(parent), m_player(this), m_exporter(this) {
    m_analysisPool.setMaxThreadCount(1);
    m_detailPool.setMaxThreadCount(1);m_detailPool.setThreadPriority(QThread::LowPriority);
    m_analysisPool.setThreadPriority(QThread::LowPriority);
    m_zoomSettle.setSingleShot(true);m_zoomSettle.setInterval(260);
    setObjectName("clipEditor");
    setThemedStyleSheet(this, QStringLiteral(R"(
        QFrame#timelineFrame { background: {field}; border: 1px solid {line}; border-radius: 8px; }
        QFrame#zoomBar { background: {header}; border: none; border-top: 1px solid {line}; border-bottom-left-radius: 7px; border-bottom-right-radius: 7px; }
        QFrame#timelineBar { background: {header}; border: none; border-bottom: 1px solid {line}; border-top-left-radius: 7px; border-top-right-radius: 7px; }
        QFrame#overviewBar { background: {header}; border: none; border-bottom: 1px solid {line}; }
        QFrame#editorSide { background: {surface}; border: 1px solid {line}; border-radius: 12px; }
        QFrame#inspectorFooter { background: transparent; border: none; border-top: 1px solid {line}; }
        QWidget#inspector { background: {surface}; }
    )"));
    auto* root = new QVBoxLayout(this); root->setContentsMargins(0, 0, 0, 0); root->setSpacing(0);
    root->addWidget(buildHeader()); root->addWidget(separator());
    auto* workspace = new QHBoxLayout; workspace->setSpacing(0);
    auto* center = new QVBoxLayout; m_center = center; center->setContentsMargins(16, 16, 16, 16); center->setSpacing(12);
    m_problem = new Banner(Banner::Warn, QStringLiteral("warn")); m_problem->setObjectName("editor-problem"); m_problem->hide(); center->addWidget(m_problem);
    // A reading that failed is tried again where it stopped, without leaving the editor.
    m_reload = new Button(QStringLiteral("refresh"), QStringLiteral("Recharger le clip"), Button::Secondary, Button::Small); m_reload->setObjectName("editor-reload"); m_reload->hide(); m_problem->actions()->addWidget(m_reload);
    connect(m_reload, &QPushButton::clicked, this, [this] {
        if (m_path.isEmpty() || m_exporter.running()) return;
        const auto position = m_player.snapshot().positionMs; const auto path = m_path; m_reloadAt = position; openClip(path);
    });
    m_banner = new Banner(Banner::Ok, QStringLiteral("ok")); m_banner->setObjectName("export-banner"); m_banner->hide(); center->addWidget(m_banner);
    auto* openExported = new Button(QStringLiteral("Ouvrir le nouveau clip"), Button::Secondary, Button::Small); openExported->setObjectName("open-exported");
    auto* trashOriginal = new Button(QStringLiteral("Mettre l'original à la corbeille…"), Button::Ghost, Button::Small); trashOriginal->setObjectName("trash-original");
    auto* closeBanner = new Button(QStringLiteral("x"), QString(), Button::Ghost, Button::Small); closeBanner->setAccessibleName(QStringLiteral("Fermer"));
    for (auto* button : {openExported, trashOriginal, closeBanner}) m_banner->actions()->addWidget(button);
    m_canvas = new VideoCanvas;
    // The picture and the side stand next to each other, above a timeline as wide as the window.
    m_stage = new QHBoxLayout; m_stage->setSpacing(14); m_stage->addWidget(m_canvas, 1); center->addLayout(m_stage, 1);
    m_mode = new Segmented; m_mode->setObjectName("crop-mode"); m_mode->setDark(true); m_mode->addOption(QStringLiteral("Cadrer"), QStringLiteral("crop")); m_mode->addOption(QStringLiteral("Résultat"), QStringLiteral("eye"));
    auto* overlay = new QWidget; auto* overlayLayout = new QHBoxLayout(overlay); overlayLayout->setContentsMargins(0, 0, 0, 0); overlayLayout->setSpacing(6); overlayLayout->addWidget(m_mode);
    // The image on screen, taken at the size of the clip, with its framing if one is set.
    m_screenshot = new Button(QStringLiteral("camera"), QString(), Button::Secondary); m_screenshot->setObjectName("editor-screenshot"); m_screenshot->setFixedSize(34, 34);
    m_screenshot->setToolTip(tip(QStringLiteral("Screenshot de l'image affichée"), QStringLiteral("À la taille du clip, en qualité d'origine, avec le cadrage choisi. Il rejoint vos screenshots."))); m_screenshot->setAccessibleName(QStringLiteral("Screenshot de l'image affichée")); overlayLayout->addWidget(m_screenshot);
    connect(m_screenshot, &QPushButton::clicked, this, [this] { if (m_initialized) emit screenshotRequested(m_path, m_player.snapshot().positionMs, m_edit.crop); });
    m_fullScreen = new Button(QStringLiteral("expand"), QString(), Button::Secondary); m_fullScreen->setObjectName("editor-full-screen"); m_fullScreen->setFixedSize(34, 34);
    m_fullScreen->setToolTip(QStringLiteral("Voir le résultat en plein écran (F)")); m_fullScreen->setAccessibleName(QStringLiteral("Voir le résultat en plein écran")); overlayLayout->addWidget(m_fullScreen);
    m_canvas->setOverlay(overlay);
    m_canvas->setCropTool(true); m_canvas->setResultPreview(true);
    // The preview is made at the size it is drawn at: showing an image is then copying it, at the
    // pace of the clip. A view that is being resized asks many times; its last word is waited for.
    m_previewSize.setSingleShot(true); m_previewSize.setInterval(60);
    connect(m_canvas, &VideoCanvas::sizeWanted, this, [this] { m_previewSize.start(); });
    connect(&m_previewSize, &QTimer::timeout, this, [this] { m_player.setPresentation(previewBox(), true); });

    // The row of tools is the bar that heads the timeline.
    m_transport = new QFrame; m_transport->setObjectName("timelineBar");
    m_transport->setFixedHeight(46); auto* transport = new QHBoxLayout(m_transport); transport->setContentsMargins(8, 0, 8, 0); transport->setSpacing(4);
    auto* toStart = new Button(QStringLiteral("start"), QString(), Button::Ghost); toStart->setToolTip(QStringLiteral("Aller au début de la sélection (Origine)")); toStart->setAccessibleName(toStart->toolTip());
    auto* previous = new Button(QStringLiteral("prev"), QString(), Button::Ghost); previous->setObjectName("frame-previous"); previous->setAccessibleName(QStringLiteral("Image précédente"));
    // Play is a disc without a word, as in a player; its icon changes, its place and its width never do.
    m_play = new Button(QStringLiteral("play"), QString(), Button::Round); m_play->setObjectName("play-pause"); m_play->setEnabled(false);
    m_play->setToolTip(QStringLiteral("Lire (Espace)")); m_play->setAccessibleName(QStringLiteral("Lire"));
    auto* next = new Button(QStringLiteral("next"), QString(), Button::Ghost); next->setObjectName("frame-next"); next->setAccessibleName(QStringLiteral("Image suivante"));
    m_time = monoLabel(QStringLiteral("00:00.000"), 14, tk::text, QFont::DemiBold); m_time->setObjectName("editor-time"); m_time->setContentsMargins(8, 0, 0, 0); m_total = monoLabel(QStringLiteral("/ 00:00.000"), 13, tk::text2);
    // The tools that cut are icons alone, side by side; each says its name and its key when pointed at.
    const auto tool = [](const char* iconName, const QString& name, const QString& key, const QString& more = {}) {
        auto* button = new Button(QString::fromLatin1(iconName), QString(), Button::Ghost); button->setAccessibleName(name);
        button->setToolTip(tip(name, more, {}, key)); return button;
    };
    m_startHere = tool("trim-start", QStringLiteral("Début ici"), QStringLiteral("I"), QStringLiteral("Le clip commence sur l'image affichée.")); m_endHere = tool("trim-end", QStringLiteral("Fin ici"), QStringLiteral("O"), QStringLiteral("Le clip finit sur l'image affichée."));
    m_startHere->setObjectName("trim-start-here"); m_endHere->setObjectName("trim-end-here");
    m_selection = monoLabel(QStringLiteral("00:00.000"), 13, tk::accent, QFont::DemiBold); auto* divider = separator(true); divider->setFixedHeight(24);
    m_transportLead = new QWidget; auto* lead = new QHBoxLayout(m_transportLead); lead->setContentsMargins(0, 0, 0, 0); lead->setSpacing(4); transport->addWidget(m_transportLead);
    for (auto* widget : std::initializer_list<QWidget*>{toStart, previous, m_play, next, m_time, m_total}) lead->addWidget(widget);
    // A passage taken out of the middle of the clip, from the image shown.
    m_cutHere = tool("cut", QStringLiteral("Retirer un passage"), QStringLiteral("X"));
    m_cutHere->setToolTip(tip(QStringLiteral("Retirer un passage"), QStringLiteral("Un passage est retiré à partir de l'image affichée. Le reste du clip est lu et exporté bout à bout."),
        {{QStringLiteral("Ses deux bords"), QStringLiteral("Glissez-les dans la timeline, où le passage est hachuré, pour le régler.")}, {QStringLiteral("Sa flèche"), QStringLiteral("Un clic rétablit le passage.")}}, QStringLiteral("X")));
    m_markHere = tool("flag", QStringLiteral("Signet"), QStringLiteral("M"));
    m_markHere->setToolTip(tip(QStringLiteral("Signet"), QStringLiteral("Marque l'image affichée, pour la retrouver. Sur un signet, la touche le retire."),
        {{QStringLiteral("Dans la règle"), QStringLiteral("Un clic sur un signet y ramène la lecture.")}, {QStringLiteral("En jeu"), QStringLiteral("Le raccourci des signets les pose pour vous.")}}, QStringLiteral("M")));
    m_cutHere->setObjectName("cut-here");
    m_selectionCaption = label(QStringLiteral("Sélection"), "small");
    // One group, close together, a thin line between what sets the ends and what works inside the clip.
    m_toolsHost = new QWidget; auto* tools = new QHBoxLayout(m_toolsHost); tools->setContentsMargins(0, 0, 0, 0); tools->setSpacing(2); auto* between = separator(true); between->setFixedHeight(16);
    tools->addWidget(m_startHere); tools->addWidget(m_endHere); tools->addSpacing(5); tools->addWidget(between); tools->addSpacing(5); tools->addWidget(m_cutHere); tools->addWidget(m_markHere);
    // The tools stand in the middle of the bar; what undoes and redoes a change, then the zoom, end it.
    m_toolsGap = new QWidget; m_toolsGap->setFixedWidth(8); m_stepsHost = new QWidget; auto* steps = new QHBoxLayout(m_stepsHost); steps->setContentsMargins(0, 0, 0, 0); steps->setSpacing(2);
    for (auto* step : {m_undo, m_redo, m_reset}) steps->addWidget(step);
    transport->addWidget(m_toolsGap); transport->addWidget(m_toolsHost); transport->addStretch(); transport->addWidget(m_stepsHost); m_transport->installEventFilter(this);
    // What is kept of the clip is said after its length, in the color of the theme.
    divider->setParent(m_transport); divider->hide(); m_selectionCaption->setText(QStringLiteral("gardé")); m_selection->setContentsMargins(10, 0, 0, 0);
    lead->addWidget(m_selection); lead->addWidget(m_selectionCaption);
    auto* grip = new SplitGrip; center->setSpacing(8); center->addWidget(grip);
    grip->moved = [this](int delta) { m_timelineWanted = m_timeline->height() - delta; fitTimeline(); };
    grip->reset = [this] { m_timelineWanted = 0; fitTimeline(); };

    auto* frame = new QFrame; frame->setObjectName("timelineFrame"); auto* frameLayout = new QVBoxLayout(frame); frameLayout->setContentsMargins(1, 1, 1, 1); frameLayout->setSpacing(0);
    frameLayout->addWidget(m_transport);
    m_timeline = new ClipTimeline; m_timeline->setEnabled(false); fitTimeline(); frameLayout->addWidget(m_timeline);
    auto* zoomBar = new QFrame; zoomBar->setObjectName("zoomBar"); zoomBar->setFixedHeight(40); m_zoomControls = zoomBar; auto* zoomRow = new QHBoxLayout(zoomBar); zoomRow->setContentsMargins(10, 0, 10, 0); zoomRow->setSpacing(6);
    auto* less = new Button(QStringLiteral("minus"), QString(), Button::Ghost, Button::Small); less->setAccessibleName(QStringLiteral("Dézoomer")); auto* more = new Button(QStringLiteral("plus"), QString(), Button::Ghost, Button::Small); more->setAccessibleName(QStringLiteral("Zoomer"));
    m_zoom = new QSlider(Qt::Horizontal); m_zoom->setObjectName("timeline-zoom"); m_zoom->setRange(0, 7); m_zoom->setFixedWidth(96);
    m_zoomLabel = monoLabel(QStringLiteral("1×"), 12, tk::text2); m_zoomLabel->setFixedWidth(34);
    auto* fit = new Button(QStringLiteral("Tout le clip"), Button::Secondary, Button::Small); fit->setObjectName("timeline-fit");
    m_markHere->setObjectName("mark-here");
    m_pan = new QScrollBar(Qt::Horizontal); m_pan->setObjectName("timeline-pan");
    m_zoomHint = label(QStringLiteral("Ctrl + molette : zoom · Maj + molette : défiler"), "small3"); m_zoomHint->setFont(uiFont(11));
    zoomRow->addWidget(less); zoomRow->addWidget(m_zoom); zoomRow->addWidget(more); zoomRow->addWidget(m_zoomLabel); zoomRow->addWidget(fit); zoomRow->addSpacing(8); zoomRow->addWidget(m_pan, 1); zoomRow->addSpacing(8); zoomRow->addWidget(m_zoomHint);
    frameLayout->addWidget(zoomBar); center->addWidget(frame);
    workspace->addLayout(center, 1);
    m_stage->addWidget(buildInspector());
    root->addLayout(workspace, 1);
    // The zoom ends the bar of tools, in place of the bar under the tracks.
    auto* stepLine = separator(true); stepLine->setFixedHeight(16); m_zoomLabel->setAlignment(Qt::AlignCenter);
    steps->addSpacing(5); steps->addWidget(stepLine); steps->addSpacing(5); steps->addWidget(less); steps->addWidget(m_zoomLabel); steps->addWidget(more);
    // While the timeline shows a part of the clip only, the whole clip is drawn on a line under the bar, in line with
    // the pictures: its frame is dragged to move along the clip.
    auto* overviewBar = new QFrame; m_overviewBar = overviewBar; overviewBar->setObjectName("overviewBar"); overviewBar->setFixedHeight(32); auto* row = new QHBoxLayout(overviewBar); row->setContentsMargins(12, 0, 13, 0); row->setSpacing(8);
    m_overviewLabel = label(QStringLiteral("Tout le clip"), "small3"); m_overview = new TimelineOverview;
    row->addWidget(m_overviewLabel); row->addWidget(m_overview, 1);
    frameLayout->insertWidget(1, overviewBar); overviewBar->hide(); zoomBar->hide();
    connect(m_overview, &TimelineOverview::viewStartRequested, m_timeline, &ClipTimeline::setViewStart);
    connect(m_overview, &TimelineOverview::seekRequested, this, [this](qint64 time) { if (m_initialized) m_player.seek(std::clamp(time, m_edit.startMs, std::max(m_edit.startMs, m_edit.endMs - 1))); });
    connect(m_timeline,&ClipTimeline::viewChanged,this,[this]{
        if(m_detailStop)*m_detailStop=true;
        m_zoomSettle.stop();
        if(m_initialized&&m_timeline->zoomFactor()>1)m_zoomSettle.start();
    });
    connect(&m_zoomSettle,&QTimer::timeout,this,[this]{
        if(!isVisible()||!m_initialized||m_player.snapshot().playing)return;
        auto cancel=m_detailStop=std::make_shared<std::atomic_bool>(false);
        auto path=m_path; auto start=m_timeline->viewStart(),span=m_timeline->visibleDuration();
        auto* watcher=new QFutureWatcher<ClipAnalysis>(this);
        connect(watcher,&QFutureWatcher<ClipAnalysis>::finished,this,[this,watcher,cancel,start,span]{
            if(!cancel->load())m_timeline->setDetail(start,span,watcher->result().thumbnails);
            watcher->deleteLater();
        });
        // A detail read holds the file open just like the initial analysis.
        m_analysisTasks.erase(std::remove_if(m_analysisTasks.begin(), m_analysisTasks.end(),
            [](const auto& task){ return task.isFinished(); }),m_analysisTasks.end());
        auto task=QtConcurrent::run(&m_detailPool,[cancel,start,span,path]{
            ClipAnalysis detail;
            try { if(!*cancel)detail.thumbnails=timelineImages(path,*cancel,start,span,16); }
            catch(...) { /* keep the overview if the source disappears */ }
            return detail;
        });
        m_analysisTasks.append(task);
        watcher->setFuture(task);
    });
    connect(m_overview, &TimelineOverview::fitRequested, this, [this] { m_timeline->setZoom(1); });
    // Each track is one line of the timeline, its volume with its name.
    m_timeline->setWide(true); m_overviewLabel->setFixedWidth(m_timeline->headerWidth() - 8); fitTimeline();
    connect(m_tabs, &Segmented::currentChanged, this, &ClipEditor::showPage);

    connect(less, &QPushButton::clicked, this, [this] { m_zoom->setValue(m_zoom->value() - 1); }); connect(more, &QPushButton::clicked, this, [this] { m_zoom->setValue(m_zoom->value() + 1); });
    connect(fit, &QPushButton::clicked, this, [this] { m_timeline->setZoom(1); });
    connect(m_zoom, &QSlider::valueChanged, this, [this](int value) { m_timeline->setZoom(std::pow(2.0, value)); });
    connect(m_pan, &QScrollBar::valueChanged, m_timeline, &ClipTimeline::setViewStart);
    connect(m_timeline, &ClipTimeline::viewChanged, this, [this] {
        QSignalBlocker zoomBlock(m_zoom), panBlock(m_pan);
        m_zoom->setValue(qRound(std::log2(m_timeline->zoomFactor()))); m_zoomLabel->setText(QString("%1×").arg(m_timeline->zoomFactor(), 0, 'f', 0));
        m_pan->setRange(0, int(std::min<qint64>(std::numeric_limits<int>::max(), std::max<qint64>(0, m_info.durationMs - m_timeline->visibleDuration()))));
        m_pan->setPageStep(int(m_timeline->visibleDuration())); m_pan->setSingleStep(std::max(1, int(m_timeline->visibleDuration() / 8))); m_pan->setValue(int(m_timeline->viewStart()));
        if (m_overview) {
            m_overview->setView(m_timeline->viewStart(), m_timeline->visibleDuration());
            if (const bool zoomed = m_timeline->zoomFactor() > 1; zoomed == m_overviewBar->isHidden()) { m_overviewBar->setVisible(zoomed); fitTimeline(); }
        }
    });
    connect(m_mode, &Segmented::currentChanged, this, [this](int index) { m_canvas->setCropTool(index == 0); m_canvas->setResultPreview(index == 1); });
    connect(m_back, &QPushButton::clicked, this, [this] { stopReading(); emit backRequested(); });
    m_surfaceRelease.setInterval(20); connect(&m_surfaceRelease, &QTimer::timeout, this, [this] { if (m_player.idle()) release(); });
    connect(&m_player, &ClipPlayer::changed, this, &ClipEditor::updatePlayer);
    connect(m_play, &QPushButton::clicked, this, [this] { m_player.setPlaying(!m_player.snapshot().playing); });
    connect(toStart, &QPushButton::clicked, this, [this] { m_player.seek(m_edit.startMs); });
    connect(previous, &QPushButton::clicked, this, [this] { stepFrames(-1); }); connect(next, &QPushButton::clicked, this, [this] { stepFrames(1); });
    // The keys of the editor work wherever the focus is in its window while it is shown: a button clicked
    // never takes them away, and a field being typed in keeps the keys it writes.
    const auto shortcut = [this](const QKeySequence& keys, auto&& action) { auto* result = new QShortcut(keys, this); result->setContext(Qt::WindowShortcut); connect(result, &QShortcut::activated, this, action); };
    shortcut(Qt::Key_Space, [this] { if (m_play->isEnabled() && m_transport->isEnabled()) m_play->click(); });
    shortcut(Qt::Key_I, [this] { if (m_transport->isEnabled()) m_startHere->click(); }); shortcut(Qt::Key_O, [this] { if (m_transport->isEnabled()) m_endHere->click(); });
    // The two step keys are the ones around the left hand's forward key: A and E in AZERTY, Q and E in QWERTY.
    auto* stepBack = new QShortcut(this); auto* stepForward = new QShortcut(this);
    for (auto* step : {stepBack, stepForward}) { step->setContext(Qt::WindowShortcut); connect(step, &QShortcut::activated, this, [this, step, stepBack] { stepFrames(step == stepBack ? -1 : 1); }); }
    const auto nameStepKeys = [stepBack, stepForward, previous, next] {
        const auto keys = stepKeys(); stepBack->setKey(keys.back); stepForward->setKey(keys.forward);
        previous->setToolTip(QStringLiteral("Image précédente (%1)").arg(keys.backLabel)); next->setToolTip(QStringLiteral("Image suivante (%1)").arg(keys.forwardLabel));
    };
    nameStepKeys(); connect(QGuiApplication::inputMethod(), &QInputMethod::localeChanged, this, nameStepKeys);
    shortcut(Qt::Key_Home, [this] { if (m_transport->isEnabled()) m_player.seek(m_edit.startMs); });
    shortcut(Qt::Key_F2, [this] { if (m_rename->isEnabled() && m_rename->isVisible()) m_rename->click(); });
    shortcut(Qt::Key_F, [this] { if (m_fullScreen->isEnabled()) m_fullScreen->click(); });
    connect(m_fullScreen, &QPushButton::clicked, this, [this] { if (m_initialized && !m_exporter.running()) emit fullScreenRequested(); });
    // Cut a passage, set a bookmark, undo and redo.
    shortcut(Qt::Key_X, [this] { if (m_transport->isEnabled()) m_cutHere->click(); });
    shortcut(Qt::Key_B,[this]{if(m_transport->isEnabled()){pausePlayback();m_tabs->setCurrentIndex(4);m_labelInput->setFocus();m_labelInput->selectAll();}});
    shortcut(Qt::Key_Left,[this]{if(m_transport->isEnabled())stepFrames(-1);});
    shortcut(Qt::Key_Right,[this]{if(m_transport->isEnabled())stepFrames(1);});
    shortcut(Qt::Key_Plus,[this]{m_timeline->setZoom(m_timeline->zoomFactor()*2);});
    shortcut(Qt::Key_Minus,[this]{m_timeline->setZoom(m_timeline->zoomFactor()/2);});
    shortcut(Qt::Key_0,[this]{m_timeline->setZoom(1);});
    shortcut(Qt::Key_M, [this] { if (m_transport->isEnabled()) m_markHere->click(); });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_Z), [this] { undo(); });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_Y), [this] { redo(); }); shortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z), [this] { redo(); });
    connect(m_cutHere, &QPushButton::clicked, this, &ClipEditor::removePassage);
    connect(m_markHere, &QPushButton::clicked, this, &ClipEditor::toggleMark);
    connect(m_timeline, &ClipTimeline::cutsChanged, this, [this](const QList<ClipCut>& cuts) { if (!m_initialized) return; m_edit.cuts = cuts; applyEdits(); });
    connect(m_restoreCuts, &QPushButton::clicked, this, [this] { if (!m_initialized || m_exporter.running()) return; m_edit.cuts.clear(); applyEdits(); });
    connect(m_undo, &QPushButton::clicked, this, &ClipEditor::undo); connect(m_redo, &QPushButton::clicked, this, &ClipEditor::redo);
    connect(m_reset, &QPushButton::clicked, this, [this] { if (m_initialized && !m_exporter.running()) showEdit(m_usualEdit); });
    m_settle.setSingleShot(true); m_settle.setInterval(600); connect(&m_settle, &QTimer::timeout, this, &ClipEditor::settleChange);
    m_draftsSave.setSingleShot(true); m_draftsSave.setInterval(650); connect(&m_draftsSave, &QTimer::timeout, this, &ClipEditor::saveDrafts);
    connect(m_timeline, &ClipTimeline::seekRequested, &m_player, &ClipPlayer::seek);
    connect(m_timeline, &ClipTimeline::audioChanged, this, &ClipEditor::applyEdits);
    connect(m_timeline, &ClipTimeline::removeTrackRequested, this, &ClipEditor::removeTrack);
    connect(m_restoreTracks, &QPushButton::clicked, this, &ClipEditor::restoreTracks);
    connect(m_delete, &QPushButton::clicked, this, [this] { if (!m_exporter.running()) emit deleteRequested(m_path, false); });
    connect(m_discord, &QPushButton::clicked, this, [this] { if (m_initialized && !m_sharingBusy && !m_exporter.running()) emit discordRequested(m_info, m_edit); });
    connect(m_timeline, &ClipTimeline::trimChanged, this, [this](qint64 start, qint64 end) {
        m_updating = true; m_start->setRange(0, (end - 50) / 1000.0); m_end->setRange((start + 50) / 1000.0, m_info.durationMs / 1000.0);
        m_start->setValue(start / 1000.0); m_end->setValue(end / 1000.0); m_updating = false; applyEdits();
    });
    for (auto* field : {m_x, m_y, m_width, m_height}) connect(field, &QSpinBox::valueChanged, this, [this] { if (!m_updating) updateCrop({m_x->value(), m_y->value(), m_width->value(), m_height->value()}); });
    connect(m_canvas, &VideoCanvas::cropSelected, this, &ClipEditor::updateCrop);
    for (auto* field : {m_start, m_end}) connect(field, &QDoubleSpinBox::valueChanged, this, &ClipEditor::applyEdits);
    connect(m_startHere, &QPushButton::clicked, this, [this] { m_start->setValue(m_player.snapshot().positionMs / 1000.0); }); connect(m_endHere, &QPushButton::clicked, this, [this] { m_end->setValue(m_player.snapshot().positionMs / 1000.0); });
    connect(m_audioMode, &Segmented::currentChanged, this, [this] { applyEdits(); });
    connect(m_export, &QPushButton::clicked, this, &ClipEditor::exportClip);
    // The same edit exported the other way is another file: what was exported before no longer holds the button.
    connect(m_weightMode, &Segmented::currentChanged, this, [this](int index) {
        // Compressing is chosen for this export alone: the weight kept from one clip to the next stays what it was.
        if (index == 2) { updateActions(); return; }
        m_lighten = index == 1; if (m_initialized) { m_exports.remove(m_path); m_baseline = m_originalEdit; }
        updateActions(); emit lightenChosen(m_lighten);
    });
    connect(&m_exporter, &ClipExporter::progress, this, [this](int value) {
        if (!m_exportDialog) return;
        m_exportBar->setValue(value / 100.0); m_exportPercent->setText(QStringLiteral("%1 %").arg(value));
        m_exportEta->setText(value >= 5 && value < 100 ? QStringLiteral("encore ≈ %1").arg(remainingText(m_exportClock.elapsed() * (100 - value) / value / 1000)) : QString());
    });
    connect(&m_exporter, &ClipExporter::completed, this, [this](const QString& path) {
        // A GIF or a sound is no clip: nothing of the edit was exported as one, and the library has nothing new.
        if (m_exportKind != ClipExportOptions::Kind::Video) { m_exportedPath = path; updateActions(); showOtherResult(path); return; }
        m_baseline = m_exportEdit;
        if (m_exports.size() >= 128 && !m_exports.contains(m_exportSource)) m_exports.erase(m_exports.begin());
        m_exports.insert(m_exportSource, m_baseline); m_exportedPath = path;
        // Nothing is removed here: the banner only offers to open the copy or to send the original to the trash.
        const QFileInfo file(path); const bool beside = file.absolutePath() == QFileInfo(m_exportSource).absolutePath();
        m_banner->setTexts(QStringLiteral("Exporté : %1 · %2").arg(file.fileName(), formatBytes(file.size())),
            !beside ? QDir::toNativeSeparators(file.absolutePath()) : m_game.isEmpty() ? QStringLiteral("Rangé à côté de l'original.") : QStringLiteral("Rangé dans %1, à côté de l'original.").arg(m_game));
        m_banner->show(); updateActions(); showExportResult(path);
        const auto original = m_exportSource; emit exported(path, original);
    });
    connect(&m_exporter, &ClipExporter::failed, this, [this](const QString& error) { closeExportDialog(); updateActions(); emit failed(QStringLiteral("L'export a échoué"), error); });
    connect(&m_exporter, &ClipExporter::cancelled, this, [this] { closeExportDialog(); updateActions(); });
    // A track is heard cleaned as soon as its sound is ready; one that could not be cleaned goes back to what it was.
    connect(&m_denoiser, &TrackDenoiser::finished, this, [this](const QString& clip, int stream, TrackDenoise mode) {
        if (clip != m_path || !m_initialized) return;
        for (auto& track : m_edit.tracks) if (track.stream == stream) track.denoise = mode;
        applyEdits();
    });
    connect(&m_denoiser, &TrackDenoiser::failed, this, [this](const QString& clip, int stream, TrackDenoise mode, const QString& error) {
        if (clip != m_path || !m_initialized) return;
        m_denoiseErrors.insert(stream, error); bool applied = false;
        for (auto& track : m_edit.tracks) if (track.stream == stream && track.denoise == mode) { track.denoise = TrackDenoise::None; applied = true; }
        if (applied) applyEdits(); else updateActions();
    });
    connect(openExported, &QPushButton::clicked, this, [this] { if (!m_exportedPath.isEmpty()) emit openRequested(m_exportedPath); });
    connect(trashOriginal, &QPushButton::clicked, this, [this] { if (!m_exporter.running() && !m_exportSource.isEmpty()) emit deleteRequested(m_exportSource, false); });
    connect(closeBanner, &QPushButton::clicked, m_banner, &QWidget::hide);
    updateActions();
}
ClipEditor::~ClipEditor() { if (m_draftsSave.isActive()) saveDrafts(); disconnect(&m_player, nullptr, this, nullptr); disconnect(&m_exporter, nullptr, this, nullptr); stopAnalysis(); m_player.close(); }
QWidget* ClipEditor::buildHeader() {
    m_header = new QWidget; m_header->setFixedHeight(52); auto* layout = new QHBoxLayout(m_header); layout->setContentsMargins(16, 0, 16, 0); layout->setSpacing(10);
    m_back = new Button(QStringLiteral("back"), QStringLiteral("Clips"), Button::Ghost); m_back->setObjectName("editor-back"); m_back->setPadding(10); layout->addWidget(m_back);
    auto* divider = separator(true); divider->setFixedHeight(24); layout->addWidget(divider);
    m_title = new ElideLabel(QStringLiteral("Éditeur"), "clip", Qt::ElideMiddle); m_title->setObjectName("editor-title"); m_title->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed); m_title->setMaximumWidth(360); layout->addWidget(m_title);
    m_titleEdit = new QLineEdit; m_titleEdit->setObjectName("editor-rename"); m_titleEdit->setMaxLength(120); m_titleEdit->setFixedWidth(300); m_titleEdit->hide(); m_titleEdit->installEventFilter(this); layout->addWidget(m_titleEdit);
    m_rename = new Button(QStringLiteral("edit"), QString(), Button::Ghost, Button::Small); m_rename->setObjectName("editor-rename-button"); m_rename->setToolTip(QStringLiteral("Renommer le clip (F2)")); m_rename->setAccessibleName(QStringLiteral("Renommer le clip")); layout->addWidget(m_rename);
    m_gameTag = new Tag; m_gameTag->setIconName(QStringLiteral("tag")); m_gameTag->hide(); layout->addWidget(m_gameTag);
    m_stateTag = new Tag(QStringLiteral("Modifié"), Tag::Warn); m_stateTag->setObjectName("editor-state"); m_stateTag->hide(); layout->addWidget(m_stateTag);
    // A step back, a step forward, and the clip as it opened: they end the bar of tools, above the timeline.
    m_undo = new Button(QStringLiteral("undo"), QString(), Button::Ghost, Button::Medium); m_undo->setObjectName("editor-undo"); m_undo->setToolTip(QStringLiteral("Annuler la dernière modification (Ctrl + Z)")); m_undo->setAccessibleName(QStringLiteral("Annuler"));
    m_redo = new Button(QStringLiteral("redo"), QString(), Button::Ghost, Button::Medium); m_redo->setObjectName("editor-redo"); m_redo->setToolTip(QStringLiteral("Rétablir ce qui vient d'être annulé (Ctrl + Y)")); m_redo->setAccessibleName(QStringLiteral("Rétablir"));
    m_reset = new Button(QStringLiteral("refresh"), QString(), Button::Ghost, Button::Medium); m_reset->setObjectName("editor-reset"); m_reset->setToolTip(tip(QStringLiteral("Tout remettre à zéro"), QStringLiteral("Le clip revient tel qu'il s'ouvre, sans aucune modification. Cela s'annule aussi."))); m_reset->setAccessibleName(QStringLiteral("Tout remettre à zéro"));
    for (auto* step : {m_undo, m_redo, m_reset}) step->setEnabled(false);
    layout->addStretch(1);
    m_discord = new Button(QStringLiteral("compress"), QStringLiteral("Compresser")); m_discord->setObjectName("compress-editor"); m_discord->setToolTip(tip(QStringLiteral("Compresser ce clip"), {}, {{QStringLiteral("Gagner de la place"), QStringLiteral("Le clip est réencodé sans perte visible, et pèse moins.")}, {QStringLiteral("Pour Discord"), QStringLiteral("Une copie à la taille de votre limite d'envoi.")}})); m_discord->setEnabled(false);
    m_export = new Button(QStringLiteral("save"), QStringLiteral("Exporter le clip"), Button::Primary); m_export->setObjectName("export-clip"); m_export->setEnabled(false);
    // What the exported file weighs is chosen where it is exported.
    m_weightMode = new Segmented; m_weightMode->setObjectName("export-weight"); m_weightMode->addOption(QStringLiteral("Poids d'origine")); m_weightMode->addOption(QStringLiteral("Allégé")); m_weightMode->setCurrentIndex(0);
    QList<TipLine> weights{{QStringLiteral("Poids d'origine"), QStringLiteral("La vidéo est exportée telle qu'elle a été enregistrée.")},
        {QStringLiteral("Allégé"), QStringLiteral("Elle est réencodée à une qualité où rien ne se voit : le fichier pèse nettement moins quand le clip a été enregistré au-dessus du nécessaire.")}};
    // Three names side by side in the width of the side.
    { m_weightMode->addOption(QStringLiteral("Compressé")); m_weightMode->setOptionPadding(6); weights.append({QStringLiteral("Compressé"), QStringLiteral("L'export ouvre la compression : gagner de la place, ou une copie à la taille de votre limite Discord.")}); }
    m_weightMode->setToolTip(tip(QStringLiteral("Poids du clip exporté"), {}, weights, {}, QStringLiteral("Si alléger gagnerait trop peu, le clip est exporté sans perte.")));
    // What exports the clip ends the bar of the title, in view whatever the side shows: what the export makes,
    // chosen in words, what the file weighs, then the button, which says what it makes. Nothing opens before it is pressed.
    m_formatMode = new Segmented; m_formatMode->setObjectName("export-format"); for (const auto& name : {QStringLiteral("Clip"), QStringLiteral("GIF"), QStringLiteral("Son")}) m_formatMode->addOption(name);
    m_formatMode->setCurrentIndex(0);
    m_formatMode->setToolTip(tip(QStringLiteral("Ce que l'export fabrique"), {}, {{QStringLiteral("Clip"), QStringLiteral("Un nouveau clip, rangé dans la bibliothèque à côté de l'original.")},
        {QStringLiteral("GIF"), QStringLiteral("Une image animée sans son : 480 px de large, 15 images par seconde, une minute au plus. Elle se glisse dans Discord ou dans un message.")},
        {QStringLiteral("Son"), QStringLiteral("Le son du montage seul, en M4A, mixé en une piste.")}}, {}, QStringLiteral("Un GIF ou un son ne sont pas des clips : la bibliothèque ne change pas.")));
    connect(m_formatMode, &Segmented::currentChanged, this, [this] { updateActions(); });
    m_titleTools = layout; for (QWidget* part : std::initializer_list<QWidget*>{m_formatMode, m_weightMode, m_export}) layout->addWidget(part);
    connect(m_rename, &QPushButton::clicked, this, [this] {
        if (!m_initialized || m_exporter.running() || m_sharingBusy) return;
        m_titleEdit->setText(QFileInfo(m_path).completeBaseName()); m_title->hide(); m_rename->hide(); m_titleEdit->show(); m_titleEdit->selectAll(); m_titleEdit->setFocus();
    });
    connect(m_titleEdit, &QLineEdit::returnPressed, this, [this] { finishRename(true); });
    return m_header;
}
QWidget* ClipEditor::buildInspector() {
    auto* scroll = new QScrollArea; scroll->setWidgetResizable(true); scroll->setFrameShape(QFrame::NoFrame); scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff); setThemedStyleSheet(scroll, QStringLiteral("QScrollArea { background: {surface}; }")); m_inspector = scroll;
    m_controls = new QWidget; m_controls->setObjectName("inspector"); m_controls->setEnabled(false); auto* layout = new QVBoxLayout(m_controls); layout->setContentsMargins(14, 12, 14, 12);
    layout->setSpacing(18);

    // Each section is a page of the side, one shown at a time.
    auto* const pages = &m_pages;
    auto* trim = section(layout, QStringLiteral("Durée exportée"), QStringLiteral("cut"), pages); m_sections.append(trim);
    m_keptTime=label({},"strong");m_keptTime->setObjectName("duration-kept");m_keptTime->setFont(monoFont(22,QFont::DemiBold));trim->addWidget(m_keptTime);
    m_draftStatus=label({},"hint");m_draftStatus->setObjectName("draft-status");trim->addWidget(m_draftStatus);
    auto* listen=new Button("play",QStringLiteral("Lire le résultat"));listen->setObjectName("play-result");trim->addWidget(listen);
    connect(listen,&QPushButton::clicked,this,[this]{
        if(!m_initialized)return;
        m_player.seek(m_edit.startMs);m_player.setPlaying(true);
    });
    m_start = new TimeField; m_end = new TimeField; m_start->setObjectName("trim-start"); m_end->setObjectName("trim-end");
    auto* trimGrid = new QHBoxLayout; trimGrid->setSpacing(10);
    for (auto* field : {m_start, m_end}) { auto* group = new QVBoxLayout; group->setSpacing(5); group->addWidget(label(field == m_start ? QStringLiteral("Début") : QStringLiteral("Fin"), "lbl")); group->addWidget(field); trimGrid->addLayout(group, 1); }
    trim->addLayout(trimGrid); m_kept = label({}, "hint"); m_kept->setTextFormat(Qt::RichText); trim->addWidget(m_kept); m_kept->hide();
    auto* endpoints=new QHBoxLayout;
    for(int i=0;i<2;++i){
        auto* b=new Button(i?"trim-end":"trim-start",i?"Fin ici  O":QStringLiteral("Début ici  I"),Button::Secondary,Button::Small);
        connect(b,&QPushButton::clicked,this,[this,i]{(i?m_endHere:m_startHere)->click();});
        endpoints->addWidget(b);
    }
    trim->addLayout(endpoints);
    m_invert=new Button("cut",QStringLiteral("Retirer la sélection"));m_invert->setObjectName("invert-trim");trim->addWidget(m_invert);
    m_invert->setToolTip(QStringLiteral("Retire l’extrait délimité et réunit les deux côtés. Ctrl + Z pour revenir."));
    connect(m_invert,&QPushButton::clicked,this,[this]{
        if(!m_initialized||!m_edit.cuts.isEmpty())return;
        auto next=m_edit;auto from=next.startMs,to=next.endMs;
        if(from<50)next.startMs=to;
        else if(to>m_info.durationMs-50)next.endMs=from;
        else next.cuts.append({from,to});
        if(from>=50)next.startMs=0;
        if(to<=m_info.durationMs-50)next.endMs=m_info.durationMs;
        if(!validateEdit(m_info,next).isEmpty())return;
        settleChange();showEdit(next);settleChange();m_player.seek(next.startMs);
    });
    m_cutSummary = label({}, "hint", true); m_cutSummary->setObjectName("export-cut-summary"); trim->addWidget(m_cutSummary);
    auto* cutsRow = new QHBoxLayout; m_cutsSummary = label({}, "hint"); m_cutsSummary->setObjectName("cuts-summary"); m_cutsSummary->hide(); cutsRow->addWidget(m_cutsSummary, 1);
    m_restoreCuts = new Button(QStringLiteral("undo"), QStringLiteral("Tout rétablir"), Button::Ghost, Button::Small); m_restoreCuts->setObjectName("restore-cuts"); m_restoreCuts->setPadding(6); m_restoreCuts->hide(); cutsRow->addWidget(m_restoreCuts); trim->addLayout(cutsRow); trim->addStretch();

    auto* crop = section(layout, QStringLiteral("Cadrage"), QStringLiteral("crop"), pages); m_sections.append(crop);
    auto* ratioRow = new QHBoxLayout; m_ratioRow = ratioRow; ratioRow->setSpacing(6);
    const QSizeF shapes[]{{26, 15}, {24, 14}, {11, 19}, {16, 16}, {22, 15}}; const Tile::Shape kinds[]{Tile::Filled, Tile::Outline, Tile::Outline, Tile::Outline, Tile::Dashed};
    for (int index = 0; index < 5; ++index) {
        auto* tile = new Tile(QString::fromLatin1(ratioNames[index])); tile->setObjectName(QStringLiteral("crop-ratio-%1").arg(index)); tile->setCentered(true); tile->setRaised(true); tile->setShape(shapes[index], kinds[index]); tile->setFixedTileHeight(58);
        tile->setChecked(index == 0); ratioRow->addWidget(tile); m_ratios.append(tile); connect(tile, &QPushButton::clicked, this, [this, index] { chooseRatio(index); });
    }
    crop->addLayout(ratioRow);
    // One line of help in the side, the rest when it is pointed at.
    auto* cropHint = label(QStringLiteral("Glissez le cadre dans l'aperçu pour le placer."), "hint", true);
    cropHint->setToolTip(QStringLiteral("Recadrée, la vidéo est réencodée en qualité maximale."));
    crop->addWidget(cropHint);
    auto* cropActions = new QHBoxLayout; m_preciseToggle = new Button(QStringLiteral("next"), QStringLiteral("Valeurs précises"), Button::Ghost, Button::Small); m_preciseToggle->setObjectName("crop-precise"); m_preciseToggle->setPadding(6);
    auto* resetCrop = new Button(QStringLiteral("undo"), QStringLiteral("Image entière"), Button::Ghost, Button::Small); resetCrop->setObjectName("crop-reset"); resetCrop->setPadding(6); cropActions->addWidget(m_preciseToggle); cropActions->addStretch(); cropActions->addWidget(resetCrop); crop->addLayout(cropActions);
    m_precise = new QWidget; auto* cropGrid = new QGridLayout(m_precise); cropGrid->setContentsMargins(0, 0, 0, 0); cropGrid->setHorizontalSpacing(10); cropGrid->setVerticalSpacing(5);
    m_x = new QSpinBox; m_y = new QSpinBox; m_width = new QSpinBox; m_height = new QSpinBox;
    m_x->setObjectName("crop-x"); m_y->setObjectName("crop-y"); m_width->setObjectName("crop-width"); m_height->setObjectName("crop-height");
    const QList<QSpinBox*> fields{m_x, m_y, m_width, m_height}; const QStringList labels{"X", "Y", QStringLiteral("Largeur"), QStringLiteral("Hauteur")};
    for (int index = 0; index < 4; ++index) { fields[index]->setSingleStep(2); fields[index]->setButtonSymbols(QAbstractSpinBox::NoButtons); fields[index]->setFont(monoFont(13)); cropGrid->addWidget(label(labels[index], "lbl"), index / 2 * 2, index % 2); cropGrid->addWidget(fields[index], index / 2 * 2 + 1, index % 2); }
    m_precise->hide(); crop->addWidget(m_precise); crop->addStretch();
    connect(m_preciseToggle, &QPushButton::clicked, this, [this] { m_precise->setVisible(!m_precise->isVisible()); m_preciseToggle->setIconName(m_precise->isVisible() ? QStringLiteral("down") : QStringLiteral("next")); });
    connect(resetCrop, &QPushButton::clicked, this, [this] { chooseRatio(0); });

    auto* sound = section(layout, QStringLiteral("Son"), QStringLiteral("speaker"), pages); m_sections.append(sound);
    m_audioMode = new Segmented; m_audioMode->setObjectName("export-audio-mode"); m_audioMode->addOption(QStringLiteral("Une piste mixée")); m_audioMode->addOption(QStringLiteral("Pistes séparées")); sound->addWidget(m_audioMode);
    m_audioSummary = label({}, "hint", true); m_audioSummary->setObjectName("export-audio-summary"); sound->addWidget(m_audioSummary);
    m_restoreTracks = new Button(QStringLiteral("undo"), QStringLiteral("Rétablir les pistes retirées"), Button::Ghost, Button::Small); m_restoreTracks->setObjectName("restore-audio-tracks"); m_restoreTracks->setPadding(6); m_restoreTracks->hide(); sound->addWidget(m_restoreTracks, 0, Qt::AlignLeft);
    m_keepMix = new Button(QStringLiteral("check"), QStringLiteral("Garder ces volumes par défaut"), Button::Ghost, Button::Small); m_keepMix->setObjectName("keep-mix"); m_keepMix->setPadding(6); m_keepMix->hide(); sound->addWidget(m_keepMix, 0, Qt::AlignLeft);
    connect(m_keepMix, &QPushButton::clicked, this, [this] { if (m_initialized) emit mixChosen(chosenMix()); });
    // The noise of each track, on the page of the sound.
    m_denoise = new QWidget; m_denoise->setObjectName("track-noise"); auto* noise = new QVBoxLayout(m_denoise); noise->setContentsMargins(0, 6, 0, 0); noise->setSpacing(10);
    noise->addWidget(separator()); noise->addWidget(caption(QStringLiteral("Réduction du bruit")));
    noise->addWidget(label(QStringLiteral("Choisissez un niveau pour une piste, écoutez le résultat, puis exportez. Le clip d'origine ne change pas."), "hint", true));
    m_denoiseRows = new QVBoxLayout; m_denoiseRows->setSpacing(14); noise->addLayout(m_denoiseRows); m_denoise->hide(); sound->addWidget(m_denoise);
    sound->addStretch();

    // The facts are a page like the others.
    auto* origin = section(layout, QStringLiteral("Infos"), {}, pages);
    m_facts = new QWidget; auto* facts = new QGridLayout(m_facts); facts->setContentsMargins(0, 0, 0, 0); facts->setHorizontalSpacing(10); facts->setVerticalSpacing(6); facts->setColumnMinimumWidth(0, 86); facts->setColumnStretch(1, 1);
    const QStringList names{QStringLiteral("Image"), QStringLiteral("Durée"), QStringLiteral("Pistes"), QStringLiteral("Taille"), QStringLiteral("Fichier")};
    for (int index = 0; index < names.size(); ++index) {
        auto* name = label(names[index], "small"); facts->addWidget(name, index, 0);
        QLabel* value; if (index == 4) { m_fileName = new ElideLabel({}, nullptr, Qt::ElideMiddle); value = m_fileName; } else value = label({});
        value->setFont(index == 1 ? monoFont(12) : uiFont(12)); facts->addWidget(value, index, 1); m_details.append(value);
    }
    origin->addWidget(m_facts); origin->addStretch();
    m_delete = new Button(QStringLiteral("trash"), QString(), Button::Danger); m_delete->setObjectName("delete-editor-clip"); m_delete->setEnabled(false);
    m_delete->setToolTip(QStringLiteral("Mettre ce clip à la corbeille")); m_delete->setAccessibleName(QStringLiteral("Mettre à la corbeille"));
    m_weightSummary = label({}, "hint", true); m_weightSummary->setObjectName("export-weight-summary"); m_weightSummary->hide();
    // The side: its tabs, the page they show, and at its foot what is said of the export, then what compresses the clip or removes it.
    auto* bookmarks=section(layout,QStringLiteral("Signets"),"flag",pages);
    m_labelInput=new QLineEdit;m_labelInput->setObjectName("bookmark-label");m_labelInput->setMaxLength(100);
    m_labelInput->setPlaceholderText(QStringLiteral("Nom du signet (facultatif)"));bookmarks->addWidget(m_labelInput);
    auto* addMark=new Button("plus","Ajouter ici",Button::Primary);addMark->setObjectName("bookmark-add");
    bookmarks->addWidget(addMark);m_signets=new QVBoxLayout;bookmarks->addLayout(m_signets);bookmarks->addStretch();
    connect(addMark,&QPushButton::clicked,this,&ClipEditor::addNamedMark);
    connect(m_labelInput,&QLineEdit::returnPressed,this,&ClipEditor::addNamedMark);
    m_tabs = new Segmented; m_tabs->setObjectName("editor-tabs"); for (const auto& name : {QStringLiteral("Extrait"), QStringLiteral("Cadrage"), QStringLiteral("Son"), QStringLiteral("Infos"),QStringLiteral("Signets")}) m_tabs->addOption(name);
    m_tabs->setOptionPadding(3);m_tabs->setCurrentIndex(0);
    m_formatSummary = label({}, "hint", true); m_formatSummary->setObjectName("export-format-summary"); m_formatSummary->hide();
    m_exportNote = label({}, "hint", true); m_exportNote->setObjectName("export-note"); m_exportNote->hide();
    // Compressing is one of the weights of the export: it has no button of its own here.
    m_discord->setParent(m_controls); m_discord->hide();
    auto* others = new QHBoxLayout; m_footRow = others; others->setSpacing(6);
    auto* share=m_share=new Button("share","Discord",Button::Secondary); share->setObjectName("editor-discord");
    share->setToolTip("Exporter le montage pour Discord"); share->setAccessibleName(share->toolTip());
    connect(share,&QPushButton::clicked,this,&ClipEditor::directDiscord);
    others->addStretch(); others->addWidget(share); others->addWidget(m_delete); m_delete->setFixedSize(32, 32);
    auto* side = new QFrame; side->setObjectName("editorSide"); side->setFixedWidth(398); auto* column = new QVBoxLayout(side); column->setContentsMargins(1, 1, 1, 1); column->setSpacing(0);
    auto* tabsHost = new QHBoxLayout; tabsHost->setContentsMargins(12, 12, 12, 2); tabsHost->addWidget(m_tabs);
    auto* footer = new QFrame; m_footer = footer; footer->setObjectName("inspectorFooter"); auto* foot = new QVBoxLayout(footer); foot->setContentsMargins(14, 10, 14, 12); foot->setSpacing(8);
    for (QWidget* said : std::initializer_list<QWidget*>{m_formatSummary, m_weightSummary, m_exportNote}) foot->addWidget(said);
    m_footTools = new QVBoxLayout; m_footTools->setSpacing(8); foot->addLayout(m_footTools); foot->addLayout(others);
    scroll->setWidget(m_controls); column->addLayout(tabsHost); column->addWidget(scroll, 1); column->addWidget(footer); m_inspector = side; side->installEventFilter(this); return side;
}
void ClipEditor::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    fitTimeline(); placeTools(); placeExportTools();
    // The row under the video gives way to a narrower layout below this width.
    const bool compact = width() < 1200;
    m_inspector->setFixedWidth(compact?310:std::clamp(width()/3,368,490));if (compact == m_compact) return;
    m_compact = compact;  m_header->setFixedHeight(compact ? 48 : 52); m_zoomHint->setVisible(!compact); m_transport->setFixedHeight(compact ? 40 : 46);
    m_zoomControls->setFixedHeight(compact ? 34 : 40); if (!m_formatMode || m_formatMode->currentIndex() == 0) m_export->setText(compact ? QStringLiteral("Exporter") : QStringLiteral("Exporter le clip")); m_weightMode->setOptionText(0, compact ? QStringLiteral("D'origine") : QStringLiteral("Poids d'origine")); m_audioMode->setOptionText(0, compact ? QStringLiteral("Mixé") : QStringLiteral("Une piste mixée")); m_audioMode->setOptionText(1, compact ? QStringLiteral("Séparé") : QStringLiteral("Pistes séparées"));
    m_restoreCuts->setText(compact ? QStringLiteral("Rétablir") : QStringLiteral("Tout rétablir"));
    // The narrower side has the room of shorter names for its tabs.
    if (m_tabs) { m_tabs->setOptionText(0, compact ? QStringLiteral("Coupe") : QStringLiteral("Extrait")); m_tabs->setOptionText(1, compact ? QStringLiteral("Cadre") : QStringLiteral("Cadrage")); }
    // At the minimum window width every pixel of the transport row counts.
    m_selectionCaption->setVisible(!compact); m_time->setFont(monoFont(compact ? 13 : 14, QFont::DemiBold)); m_total->setFont(monoFont(compact ? 12 : 13));
    m_controls->layout()->setSpacing(compact ? 14 : 18);
    for (auto* part : m_sections) part->setSpacing(compact ? 8 : 10);
    placeTools();
    m_ratioRow->setSpacing(compact ? 2 : 6); for (auto* tile : m_ratios) tile->setFixedTileHeight(compact ? 50 : 58); m_preciseToggle->setText(compact ? QStringLiteral("Valeurs") : QStringLiteral("Valeurs précises"));
    m_center->setContentsMargins(compact ? 12 : 16, compact ? 12 : 16, compact ? 12 : 16, compact ? 12 : 16); m_center->setSpacing(compact ? 6 : 8);
    m_timeline->setCompact(compact); m_volumes = m_timeline->volumes(); m_mutes = m_timeline->mutes();
    // The line of the whole clip stays in line with the pictures, whatever the width the names of the tracks take.
    if (m_overviewLabel) m_overviewLabel->setFixedWidth(m_timeline->headerWidth() - 8);
    fitTimeline();
}
bool ClipEditor::eventFilter(QObject* watched, QEvent* event) {
    // The bar of tools changed width: its tools are brought back to its middle.
    if (watched == m_transport && event->type() == QEvent::Resize) QMetaObject::invokeMethod(this, [this] { placeTools(); }, Qt::QueuedConnection);
    if (watched == m_inspector && event->type() == QEvent::Resize) QMetaObject::invokeMethod(this, [this] { placeExportTools(); }, Qt::QueuedConnection);
    if (watched == m_titleEdit && m_titleEdit->isVisible()) {
        if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) { finishRename(false); return true; }
        if (event->type() == QEvent::FocusOut) finishRename(true);
    }
    return QWidget::eventFilter(watched, event);
}
// Keep both exports in the title bar on wide screens. On tall, narrow
// windows the inspector has room to take them instead.
void ClipEditor::placeExportTools() {
    if (!m_footTools || !m_share) return;
    const bool wide = width() >= 1260;
    const bool below = !wide && m_inspector->height() >= (m_toolsBelow ? exportRoom - 40 : exportRoom);
    if (below == m_toolsBelow && wide == (m_share->parentWidget() == m_header)) return;
    m_toolsBelow = below;
    if (below) {
        m_footTools->addWidget(m_formatMode);
        m_footTools->addWidget(m_weightMode);
        m_footRow->insertWidget(0, m_export, 1);
    } else {
        for (QWidget* part : std::initializer_list<QWidget*>{m_formatMode, m_weightMode, m_export}) m_titleTools->addWidget(part);
    }
    if(wide) m_titleTools->insertWidget(m_titleTools->indexOf(m_export),m_share);
    else m_footRow->insertWidget(m_footRow->indexOf(m_delete),m_share);
    m_share->show();
    // Reparenting hides the controls until Qt processes a queued show event.
    // Restore visibility immediately, including while a clip finishes loading.
    m_formatMode->show(); m_export->show();
    m_export->setSizePolicy(below ? QSizePolicy::Expanding : QSizePolicy::Preferred, QSizePolicy::Fixed); updateActions();
}
// The height of the page that shows what exports the clip at the foot of the side, four tracks in the timeline.
int ClipEditor::roomyHeight() const {
    const auto margins = m_center->contentsMargins();
    return m_header->height() + 1 + margins.top() + margins.bottom() + exportRoom + m_center->spacing() * 2 + 10 + 2 + m_transport->height() + m_timeline->heightForTracks(4);
}
// Compressing is the third weight a clip can be exported at; a GIF or a sound has none.
bool ClipEditor::compressChosen() const { return m_formatMode && m_formatMode->currentIndex() == 0 && m_weightMode->currentIndex() == 2; }
void ClipEditor::finishRename(bool commit) {
    if (!m_titleEdit->isVisible()) return;
    const auto name = m_titleEdit->text().trimmed(); m_titleEdit->hide(); m_title->show(); m_rename->show();
    if (commit && !name.isEmpty() && name != QFileInfo(m_path).completeBaseName()) emit renameRequested(m_path, name);
}
void ClipEditor::setGame(const QString& game) {
    m_game = game; m_gameTag->setText(game); m_gameTag->setVisible(!game.isEmpty());
    // The usual volumes of a clip are those of its game: kept for it, they leave the other games as they are.
    m_keepMix->setText(game.isEmpty() ? QStringLiteral("Garder ces volumes par défaut") : QStringLiteral("Garder ces volumes pour %1").arg(game));
    m_keepMix->setToolTip(tip(m_keepMix->text(), game.isEmpty() ? QStringLiteral("Les prochains clips s'ouvriront avec ces volumes.") : QStringLiteral("Les clips %1 s'ouvriront avec ces volumes ; ceux des autres jeux ne changent pas.").arg(game),
        {{QStringLiteral("Où"), QStringLiteral("Dans l'éditeur, en plein écran et dans les copies de partage.")}, {QStringLiteral("Vos fichiers"), QStringLiteral("Les clips enregistrés ne sont pas modifiés.")}}));
}
void ClipEditor::setLighten(bool on) { m_lighten = on; const QSignalBlocker block(m_weightMode); m_weightMode->setCurrentIndex(on ? 1 : 0); updateActions(); }
void ClipEditor::stopAnalysis() { m_zoomSettle.stop(); if(m_detailStop)*m_detailStop=true; if (m_analysisStop) *m_analysisStop = true; if (m_analysis) { delete m_analysis; m_analysis = nullptr; } }
void ClipEditor::beginAnalysis() {
    m_analysisTasks.erase(std::remove_if(m_analysisTasks.begin(), m_analysisTasks.end(), [](const auto& task) { return task.isFinished(); }), m_analysisTasks.end());
    const QFileInfo file(m_path); m_analysisKey = m_path + QString("|%1|%2").arg(file.size()).arg(file.lastModified().toMSecsSinceEpoch());
    QList<int> streams; for (const auto& track : m_edit.tracks) { streams.append(track.stream); m_analysisKey += QString("|a%1").arg(track.stream); }
    if (m_analysisCache.contains(m_analysisKey)) { m_timeline->setAnalysis(m_analysisCache.value(m_analysisKey)); return; }
    m_analysisStop = std::make_shared<std::atomic_bool>(false); const auto stop = m_analysisStop; const auto path = m_path;
    m_analysis = new QFutureWatcher<ClipAnalysis>(this); auto* worker = m_analysis;
    connect(worker, &QFutureWatcher<ClipAnalysis>::finished, this, [this, worker, stop] {
        if (!stop->load() && m_initialized && m_analysis == worker) {
            const auto analysis = worker->result(); m_timeline->setAnalysis(analysis);
            if (analysis.error.isEmpty()) { if (m_analysisCache.size() >= 4) m_analysisCache.erase(m_analysisCache.begin()); m_analysisCache.insert(m_analysisKey, analysis); }
            else { m_problem->setTexts(QStringLiteral("Aperçu de timeline incomplet"), analysis.error); m_reload->hide(); m_problem->show(); }
        }
        if (m_analysis == worker) m_analysis = nullptr;
        worker->deleteLater();
    });
    const auto progress=[guard=QPointer<ClipEditor>(this),stop](const ClipAnalysis& portion){
        QMetaObject::invokeMethod(qApp,[guard,stop,portion]{
            if(guard&&!stop->load()&&guard->m_initialized&&guard->m_analysisStop==stop&&guard->m_analysis)
                guard->m_timeline->setAnalysis(portion);
        },Qt::QueuedConnection);
    };
    const auto task = QtConcurrent::run(&m_analysisPool, [path, stop, streams,progress] { if (*stop) return ClipAnalysis{}; return analyzeClip(path, *stop, streams,progress); });
    m_analysisTasks.append(task); worker->setFuture(task);
}
void ClipEditor::startFromLibrary(qint64 position, qint64 from, qint64 to) {
    m_reloadAt = position;
    m_quickRange = {from, to};
}
void ClipEditor::openClip(const QString& path) {
    m_quickRange = {};
    if (m_exporter.running()) return;
    m_denoiser.cancelAll(); m_denoiseErrors.clear(); m_surfaceRelease.stop();
    if (m_weightMode->currentIndex() == 2) { const QSignalBlocker block(m_weightMode); m_weightMode->setCurrentIndex(m_lighten ? 1 : 0); }
    if(m_draftsSave.isActive())saveDrafts();
    m_tabs->setCurrentIndex(0);m_draftStatus->clear();
    stopAnalysis(); m_initialized = false; m_path = QFileInfo(path).absoluteFilePath(); m_controls->setEnabled(false); m_title->setFullText(QFileInfo(path).completeBaseName());
    m_banner->hide(); m_problem->hide(); m_exportedPath.clear(); finishRename(false); updateActions(); m_player.setPresentation(previewBox(), true);
    // Where the card can show the clip itself, the images go straight to their place in the view.
    auto* surface = m_canvas->prepareSurface();
    m_player.setFrameSink(surface ? [surface](const GpuFrame& frame) { surface->present(frame); } : std::function<void(const GpuFrame&)>());
    m_player.load(m_path);
}
// Until the view knows the clip, a size that suits most of them.
QSize ClipEditor::previewBox() const { const auto wanted = m_canvas->wantedSize(); return wanted.isEmpty() ? QSize(1280, 720) : wanted; }
// The reading stops at once; what it held is given back behind the interface, which never waits for it.
void ClipEditor::stopReading() { if (m_initialized&&m_keptDrafts.contains(m_path)&&m_player.snapshot().loaded){
        m_resume.insert(m_path,m_player.snapshot().positionMs);m_draftsSave.start();
    }
    if (m_draftsSave.isActive()) saveDrafts();
    m_denoiser.cancelAll(); stopAnalysis(); m_player.stop();
}
void ClipEditor::suspend() { stopReading(); m_player.close(); }
// Left for another page: what shows the clip goes as well, once the reading that draws on it has ended, and is made again with the next one.
void ClipEditor::release() {
    stopReading(); if (!m_player.idle()) { m_surfaceRelease.start(); return; }
    m_surfaceRelease.stop(); m_player.setFrameSink({}); m_canvas->releaseSurface();
}
QList<QFuture<ClipAnalysis>> ClipEditor::pendingAnalyses() const {
    QList<QFuture<ClipAnalysis>> pending;
    for (const auto& task : m_analysisTasks) if (!task.isFinished()) pending.append(task);
    return pending;
}
void ClipEditor::forgetClip(const QString& path) {
    m_identity.remove(path);m_resume.remove(path);
    m_drafts.remove(path); m_exports.remove(path); if (m_keptDrafts.remove(path)) m_draftsSave.start();
    const auto prefix = path + '|'; for (auto it = m_analysisCache.begin(); it != m_analysisCache.end();) if (it.key().startsWith(prefix)) it = m_analysisCache.erase(it); else ++it;
    if (path == m_exportSource) { m_exportSource.clear(); m_banner->hide(); }
    if (path == m_path) { suspend(); m_path.clear(); m_initialized = false; }
}
void ClipEditor::moveClip(const QString& from, const QString& to) {
    if(m_identity.contains(from))m_identity.insert(to,m_identity.take(from));
    if(m_resume.contains(from))m_resume.insert(to,m_resume.take(from));
    if (m_drafts.contains(from)) m_drafts.insert(to, m_drafts.take(from));
    if (m_keptDrafts.remove(from)) { m_keptDrafts.insert(to); m_draftsSave.start(); }
    if (m_exports.contains(from)) m_exports.insert(to, m_exports.take(from));
    if (m_exportSource == from) m_exportSource = to;
    if (m_path == from) { m_path = to; m_title->setFullText(QFileInfo(to).completeBaseName()); }
}
void ClipEditor::stepFrames(int frames) {
    const auto state = m_player.snapshot(); if (!state.loaded || !m_initialized || !m_transport->isEnabled()) return;
    if (state.playing) m_player.setPlaying(false);
    m_player.step(frames);
}
void ClipEditor::updatePlayer() {
    const auto state = m_player.snapshot();
    if (state.loaded && !m_initialized) {
        const QFileInfo original(m_path);
        const auto id=QString("%1/%2").arg(original.size()).arg(original.lastModified().toMSecsSinceEpoch());
        if(!m_identity.value(m_path).isEmpty()&&m_identity.value(m_path)!=id){m_drafts.remove(m_path);m_keptDrafts.remove(m_path);m_resume.remove(m_path);m_exports.remove(m_path);}
        const bool restored=hasDraft(m_path);
        m_identity[m_path]=id;
        m_updating = true; m_info = state.info; m_usualEdit = defaultEdit(m_info, m_mix); m_edit = m_drafts.value(m_path, m_usualEdit); if (!validateEdit(m_info, m_edit).isEmpty()) m_edit = m_usualEdit;
        m_originalEdit = defaultEdit(m_info); m_baseline = m_exports.value(m_path, m_originalEdit);
        m_start->setRange(0, m_info.durationMs / 1000.0 - 0.05); m_end->setRange(0.05, m_info.durationMs / 1000.0);
        m_start->setValue(m_edit.startMs / 1000.0); m_end->setValue(m_edit.endMs / 1000.0); m_audioMode->setCurrentIndex(m_edit.separateTracks ? 1 : 0);
        for (auto* field : {m_x, m_width}) field->setMaximum(m_info.size.width());
        for (auto* field : {m_y, m_height}) field->setMaximum(m_info.size.height());
        m_width->setMinimum(2); m_height->setMinimum(2);
        m_timeline->setClip(m_info, m_edit); m_volumes = m_timeline->volumes(); m_mutes = m_timeline->mutes();
        fitTimeline();
        const QFileInfo file(m_path);
        m_details[0]->setText(QStringLiteral("%1 × %2 · %3 FPS").arg(m_info.size.width()).arg(m_info.size.height()).arg(m_info.fps, 0, 'f', 0)); m_details[1]->setText(timeText(m_info.durationMs));
        m_details[3]->setText(formatBytes(file.size())); m_fileName->setFullText(file.fileName()); m_fileName->setToolTip(QDir::toNativeSeparators(m_path));
        m_ratio = m_edit.crop == QRect(QPoint(), m_info.size) ? 0 : 4; m_canvas->setAspect(0);
        // An edit found again keeps the shape it was given, rather than a free one.
        if (m_ratio == 4) for (int shape = 1; shape < 4; ++shape) if (std::abs(m_edit.crop.width() / double(std::max(1, m_edit.crop.height())) - ratios[shape]) <= 0.02) m_ratio = shape;
        m_timeline->setMarks(m_marks);
        m_updating = false; m_initialized = true; updateCrop(m_edit.crop); applyEdits(); beginAnalysis();
        // The steps that can be undone start from the clip as it opens.
        m_settle.stop(); m_undone.clear(); m_redone.clear(); m_settled = m_edit; updateHistory();
        // Import a quick trim as one undoable step, never silently replace a saved draft.
        if (m_quickRange.toMs>0) {
            auto next=m_edit;
            next.startMs=m_quickRange.fromMs; next.endMs=m_quickRange.toMs;
            m_quickRange={};
            if (validateEdit(m_info,next).isEmpty()) { showEdit(next); settleChange(); }
        }
        if(restored){
            m_draftStatus->setText(QStringLiteral("Brouillon restauré · Original intact"));
            if(!m_reloadAt)m_reloadAt=m_resume.value(m_path);
        }
        if (m_reloadAt > 0) m_player.seek(std::exchange(m_reloadAt, 0));
    }
    // The card stopped showing the clip: it is opened again, drawn from memory this time.
    if (state.direct && m_canvas->surface() && m_canvas->surface()->lost()) { VideoSurface::giveUp(); m_canvas->setDirect(false); m_initialized = false; const auto path = m_path; QMetaObject::invokeMethod(this, [this, path] { if (path == m_path) openClip(path); }, Qt::QueuedConnection); return; }
    m_canvas->setFrame(state.image, state.info.size); m_canvas->setDirect(state.direct);
    // While the clip plays the picture follows every image, and the rest of the page the pace of a
    // screen: the buttons, the time and the timeline have nothing to say two hundred times a second.
    const bool settled = state.playing && m_seenPlaying && state.loaded == m_seenLoaded && state.error.isEmpty() && state.warning.isEmpty();
    if (settled && m_refresh.isValid() && m_refresh.elapsed() < 15) return;
    m_refresh.start(); m_seenPlaying = state.playing; m_seenLoaded = state.loaded;
    if(!settled){m_play->setEnabled(state.loaded);updateActions();}
    const auto playName = state.playing ? QStringLiteral("Pause") : QStringLiteral("Lire"); m_play->setIconName(state.playing ? QStringLiteral("pause") : QStringLiteral("play"));
    if (m_play->accessibleName() != playName) { m_play->setAccessibleName(playName); m_play->setToolTip(playName + QStringLiteral(" (Espace)")); }
    m_timeline->setPosition(state.positionMs); if (m_overview) m_overview->setPosition(state.positionMs);
    const auto tc=[&](qint64 ms){
        auto fps=std::max(1.,state.info.fps);
        return QStringLiteral("%1:%2:%3").arg(ms/60000,2,10,QChar('0')).arg(ms/1000%60,2,10,QChar('0')).arg(std::min(qRound(fps)-1,qRound(ms%1000*fps/1000)),2,10,QChar('0'));
    };
    m_time->setText(tc(state.positionMs));m_total->setText("/ "+tc(state.info.durationMs));
    if (state.playing && (state.positionMs < m_timeline->viewStart() || state.positionMs > m_timeline->viewStart() + m_timeline->visibleDuration())) m_timeline->setViewStart(state.positionMs - m_timeline->visibleDuration() / 8);
    if (!state.error.isEmpty()) { m_problem->setTexts(QStringLiteral("Lecture impossible"), state.error); m_reload->show(); m_problem->show(); }
    else if (!state.warning.isEmpty()) { m_problem->setTexts(state.warning, {}); m_reload->hide(); m_problem->show(); }
}
void ClipEditor::chooseRatio(int index) {
    if (!m_initialized) { for (int tile = 0; tile < m_ratios.size(); ++tile) m_ratios[tile]->setChecked(tile == m_ratio); return; }
    m_ratio = index; m_canvas->setAspect(ratios[index]);
    if (index == 0) updateCrop({QPoint(), m_info.size});
    else if (index < 4) {
        const double ratio = ratios[index];
        int width = m_info.size.width(), height = qRound(width / ratio); if (height > m_info.size.height()) { height = m_info.size.height(); width = qRound(height * ratio); }
        // Keep the place the user already chose when the new shape still fits around it.
        const auto centre = m_edit.crop == QRect(QPoint(), m_info.size) ? QPoint(m_info.size.width() / 2, m_info.size.height() / 2) : m_edit.crop.center();
        updateCrop({std::clamp(centre.x() - width / 2, 0, m_info.size.width() - width), std::clamp(centre.y() - height / 2, 0, m_info.size.height() - height), width, height});
        m_mode->setCurrentIndex(0);
    } else { updateCrop(m_edit.crop); m_mode->setCurrentIndex(0); }
}
void ClipEditor::updateCrop(QRect crop) {
    if (!m_initialized) return;
    m_edit.crop = boundedCrop(crop, m_info.size); m_updating = true;
    m_x->setValue(m_edit.crop.x()); m_y->setValue(m_edit.crop.y()); m_width->setValue(m_edit.crop.width()); m_height->setValue(m_edit.crop.height()); m_updating = false;
    // The tiles follow the crop: the whole image, a kept ratio, or a free shape.
    const bool whole = m_edit.crop == QRect(QPoint(), m_info.size); const double shape = m_edit.crop.width() / double(std::max(1, m_edit.crop.height()));
    if (whole && m_ratio != 4) m_ratio = 0;
    else if (!whole && (m_ratio == 0 || (m_ratio < 4 && std::abs(shape - ratios[m_ratio]) > 0.02))) m_ratio = 4;
    m_canvas->setAspect(ratios[m_ratio]); m_canvas->setFreeFrame(m_ratio == 4);
    for (int tile = 0; tile < m_ratios.size(); ++tile) m_ratios[tile]->setChecked(tile == m_ratio);
    m_canvas->setCropLabel(QStringLiteral("%1 · %2 × %3").arg(QString::fromLatin1(ratioNames[m_ratio])).arg(m_edit.crop.width()).arg(m_edit.crop.height()));
    m_canvas->setCrop(m_edit.crop); applyEdits();
}
void ClipEditor::applyEdits() {
    if (m_updating || !m_initialized) return;
    m_edit.startMs = qRound64(m_start->value() * 1000); m_edit.endMs = qRound64(m_end->value() * 1000);
    for (int track = 0; track < m_edit.tracks.size(); ++track) { m_edit.tracks[track].volume = m_volumes[track]->value() / 100.0; m_edit.tracks[track].muted = m_mutes[track]->isChecked(); }
    m_edit.separateTracks = audioExportTrackCount(m_edit) > 1 && m_audioMode->currentIndex() == 1;
    // The start and the end stop short of the removed passages.
    m_updating = true; m_start->setMaximum((m_edit.cuts.isEmpty() ? m_end->value() : m_edit.cuts.first().fromMs / 1000.0) - 0.05); m_end->setMinimum((m_edit.cuts.isEmpty() ? m_start->value() : m_edit.cuts.last().toMs / 1000.0) + 0.05); m_updating = false;
    m_keptTime->setText(QString::number(keptDuration(m_edit)/1000.,'f',2)+" s");
    m_invert->setEnabled(m_edit.cuts.isEmpty()&&(m_edit.startMs>=50||m_edit.endMs<=m_info.durationMs-50));
    m_selection->setText(timeText(keptDuration(m_edit))); m_timeline->setEdit(m_edit);
    if (m_overview) m_overview->setClip(m_info.durationMs, m_edit, m_marks);
    setThemedText(m_kept, QStringLiteral("Gardé : <span style=\"font-family:'Cascadia Mono','Consolas','Noto Sans Mono',monospace; color:{text}\">%1</span> sur %2").arg(timeText(keptDuration(m_edit)), timeText(m_info.durationMs)));
    if (m_drafts.size()>=128&&!m_drafts.contains(m_path)) {
        for(auto it=m_drafts.begin();it!=m_drafts.end();++it)if(!m_keptDrafts.contains(it.key())){m_identity.remove(it.key());m_drafts.erase(it);break;}
    }
    m_drafts.insert(m_path, m_edit); m_player.setEdit(m_edit); updateActions();
    // An edit the user made is kept for the next launch, and each pause in the changes is a step to undo.
    if (touched()) m_keptDrafts.insert(m_path); else m_keptDrafts.remove(m_path);
    if(!m_draftsFile.isEmpty()){
        m_draftStatus->setText(touched()?QStringLiteral("Sauvegarde du brouillon…"):QString());
        m_draftsSave.start();
    }
    noteChange(); keepDenoised();
}
void ClipEditor::updateSummary() {
    const bool loaded = m_initialized && m_player.snapshot().loaded; const int audioCount = loaded ? audioExportTrackCount(m_edit) : 0;
    QStringList kept, silent; for (const auto& track : m_edit.tracks) (track.muted ? silent : kept).append(track.name);
    QString text = audioCount == 0 ? QStringLiteral("Export sans audio") : audioCount == 1 ? QStringLiteral("Une piste audio conservée : %1.").arg(joined(kept))
        : m_edit.separateTracks ? QStringLiteral("%1, chacune sur sa piste.").arg(joined(kept)) : QStringLiteral("%1, mélangés en une piste.").arg(joined(kept));
    if (loaded && !silent.isEmpty()) text += silent.size() > 1 ? QStringLiteral(" %1 sont muets et ne seront pas exportés.").arg(joined(silent)) : QStringLiteral(" %1 est muet et ne sera pas exporté.").arg(silent.first());
    m_audioSummary->setText(text); m_audioMode->setVisible(loaded && audioCount > 1); showDenoise();
    // What becomes of the picture: copied as it is whenever it can be, the start moved back to a picture a copy can start on.
    // Lightened, it is encoded again from the chosen frame; a clip that would gain too little is exported as it would be without.
    const bool lightens = loaded && canLighten(m_info), light = lightens && m_lighten;
    const auto plan = planEditorExport(m_info, m_edit, m_exactStart, light); const bool cropped = m_edit.crop != QRect(QPoint(), m_info.size);
    // A clip that cannot be lightened can still be compressed.
    if (m_formatMode) { m_weightMode->setEnabled(loaded); m_weightMode->setOptionEnabled(1, lightens); } else m_weightMode->setEnabled(lightens);
    // The passages removed, what a copy makes of them, and what is added as the clip is exported.
    const int cuts = loaded ? int(m_edit.cuts.size()) : 0;
    m_cutsSummary->setText(cuts == 1 ? QStringLiteral("1 passage retiré") : QStringLiteral("%1 passages retirés").arg(cuts)); m_cutsSummary->setVisible(cuts > 0); m_restoreCuts->setVisible(cuts > 0);
    { auto whole = m_edit; whole.cuts.clear(); whole.startMs = 0; m_snapsKeys = loaded && !m_exactStart && !m_info.keyframesUs.isEmpty() && planEditorExport(m_info, whole, false, light).copyVideo; }
    m_timeline->setKeySnap(m_snapsKeys && cuts > 0); m_cutHere->setEnabled(loaded); m_markHere->setEnabled(loaded);

    // Said only once chosen: what it does stays in the tooltip otherwise.
    m_weightSummary->setText(!loaded || !m_lighten ? QString() : !lightens ? QStringLiteral("Ce format de vidéo ne s'allège pas ici. « Compresser » le fait pour le clip entier.")
        : planEditorExport(m_info, m_edit, m_exactStart).copyVideo ? QStringLiteral("La vidéo est réencodée à une qualité où rien ne se voit. Si le gain est trop faible, le clip est exporté sans perte.")
        : QStringLiteral("La vidéo est réencodée à une qualité où rien ne se voit, plutôt qu'en qualité maximale."));
    m_weightSummary->setVisible(!m_weightSummary->text().isEmpty());
    const QLocale french(QLocale::French, QLocale::France);
    m_cutSummary->setText(!loaded || cropped || compressChosen() ? QString() : light ? QStringLiteral("Allégée, la vidéo commence à l'image choisie.")
        : plan.copyVideo && plan.startMoves && cuts > 0 ? QStringLiteral("Sans perte, chaque partie commence sur l'image clé juste avant celle choisie : %1 s de plus en tout.").arg(french.toString(plan.extraUs / 1000000.0, 'f', 1))
            + (plan.cutsKept == 1 ? QStringLiteral(" Un passage est trop court pour être retiré ainsi.") : plan.cutsKept > 1 ? QStringLiteral(" %1 passages sont trop courts pour être retirés ainsi.").arg(plan.cutsKept) : QString())
        : plan.copyVideo && plan.startMoves ? QStringLiteral("Sans perte, le clip commencera à %1 : l'image clé juste avant votre début, %2 s plus tôt.").arg(timeText(plan.startUs / 1000), french.toString((m_edit.startMs * 1000 - plan.startUs) / 1000000.0, 'f', 1))
        : plan.copyVideo ? QStringLiteral("La vidéo est copiée telle quelle : aucune perte de qualité.")
        : plan.startMoves && cuts > 0 ? QStringLiteral("La vidéo est réencodée en qualité maximale pour être coupée à l'image près.")
        : plan.startMoves ? QStringLiteral("La vidéo est réencodée en qualité maximale pour commencer à l'image près.")
        : QStringLiteral("La vidéo est réencodée en qualité maximale."));
    m_cutSummary->setVisible(!m_cutSummary->text().isEmpty());
    QStringList removed; for (const auto& audio : m_info.audio) { bool present = false; for (const auto& track : m_edit.tracks) present |= track.stream == audio.stream; if (!present) removed.append(audio.name); }
    m_restoreTracks->setVisible(loaded && !removed.isEmpty());
    // Offered once the levels of this clip are not the usual ones. A clip mixed by an export says nothing of the habit.
    m_keepMix->setVisible(loaded && !m_info.mixed && !m_edit.tracks.isEmpty() && !sameMix(chosenMix(), m_mix));
    m_restoreTracks->setText(removed.size() == 1 ? QStringLiteral("Rétablir la piste « %1 »").arg(removed.first()) : QStringLiteral("Rétablir les %1 pistes retirées").arg(removed.size()));
    if (loaded) m_details[2]->setText(removed.isEmpty() ? QString::number(m_info.audio.size()) : QStringLiteral("%1, dont %2 retirée%3").arg(m_info.audio.size()).arg(removed.size()).arg(removed.size() > 1 ? "s" : ""));
}
void ClipEditor::updateActions() {
    const bool loaded = m_initialized && m_player.snapshot().loaded;
    const bool running = m_exporter.running(); const bool editable = loaded && !running;
    m_controls->setEnabled(editable); m_timeline->setEnabled(editable); m_zoomControls->setEnabled(editable); if (m_footer) { m_footer->setEnabled(editable); m_overviewBar->setEnabled(editable); } m_canvas->setEnabled(editable); m_mode->setEnabled(editable); m_fullScreen->setEnabled(editable); m_transport->setEnabled(editable);
    m_back->setEnabled(!running); m_rename->setEnabled(editable && !m_sharingBusy); m_delete->setEnabled(editable && !m_sharingBusy);
    m_canvas->setNotice(running ? QStringLiteral("Édition verrouillée pendant l'export") : QString());
    const bool denoising = m_denoiser.busy();
    if(auto* share=m_share) {
        share->setEnabled(editable && !m_sharingBusy && !denoising);
        share->setText(m_toolsBelow?QString():QStringLiteral("Discord"));
    }
    m_discord->setEnabled(editable && !m_sharingBusy && !denoising); m_discord->setText(m_sharingBusy ? QStringLiteral("Compression en cours…") : QStringLiteral("Compresser"));
    updateSummary();
    // What the export makes and what it weighs are in the bar of the title, and are held with the rest while the editor is.
    const bool compressing = compressChosen();
    if (m_formatMode) { m_formatMode->setEnabled(editable); if (!editable) m_weightMode->setEnabled(false); }
    const bool changed = hasExportChanges(), valid = loaded && validateEdit(m_info, m_edit).isEmpty();
    // Only what the user changed is exported: the usual levels alone, applied on opening, are not a change.
    const bool touched = changed && !sameClipEdits(m_edit, m_usualEdit);
    // A GIF, or the sound alone, is made of the clip as it is shown, changed or not.
    const int format = m_formatMode ? m_formatMode->currentIndex() : 0; const qint64 kept = loaded ? keptDuration(m_edit) : 0; const bool sounds = loaded && audioExportTrackCount(m_edit) > 0;
    const bool otherReady = format == 1 ? kept > 0 && kept <= 60000 : format == 2 && sounds;
    m_export->setEnabled(editable && !m_sharingBusy && !denoising && (compressing || (format ? otherReady : touched && valid)));
    if (m_formatMode) {
        m_export->setText(format == 1 ? QStringLiteral("Exporter le GIF") : format == 2 ? QStringLiteral("Exporter le son") : m_compact && !m_toolsBelow ? QStringLiteral("Exporter") : QStringLiteral("Exporter le clip"));
        m_weightMode->setVisible(format == 0); if (format || compressing) m_weightSummary->hide();
        m_formatSummary->setText(format == 1 ? (kept > 60000 ? QStringLiteral("Un GIF ne dépasse pas une minute : raccourcissez la sélection.") : QStringLiteral("Image animée sans son, 480 px de large, 15 images par seconde : environ %1 Mo. Le clip et la bibliothèque ne changent pas.").arg(std::max<qint64>(1, qRound64(kept / 1000.0))))
            : format == 2 ? (sounds ? QStringLiteral("Le son du montage en M4A, mixé en une piste. Le clip et la bibliothèque ne changent pas.") : QStringLiteral("Ce montage n'a pas de son à exporter.")) : QString());
        m_formatSummary->setVisible(format != 0 && loaded);
    }
    // A disabled export always says why, next to the button rather than in a tooltip.
    const QString reason = loaded && denoising ? QStringLiteral("Réduction du bruit en cours : l'export sera possible dès qu'elle sera finie.") : compressing && loaded && !m_sharingBusy ? QString() : format && loaded && !m_sharingBusy ? (otherReady ? QString() : m_formatSummary->text()) : !loaded ? (m_path.isEmpty() ? QStringLiteral("Ouvrez un clip depuis la bibliothèque.") : QStringLiteral("Chargement du clip…")) : m_sharingBusy ? QStringLiteral("Attendez la fin de la compression pour exporter.")
        : !changed ? QStringLiteral("Rien à exporter : coupez, recadrez ou réglez une piste.") : !touched ? QStringLiteral("Vos volumes habituels sont appliqués. Coupez, recadrez ou réglez une piste pour exporter.") : !valid ? validateEdit(m_info, m_edit) : QString();
    m_stateTag->setVisible(running || (loaded && touched));
    if (running) m_stateTag->set(QStringLiteral("Export en cours"), Tag::Info); else m_stateTag->set(QStringLiteral("Modifié"), Tag::Warn);
    const QString said = running ? QString() : !reason.isEmpty() ? reason : compressing ? QStringLiteral("« Exporter le clip » ouvre la compression de ce clip.") : !m_draftsFile.isEmpty() ? QStringLiteral("Ce montage est gardé d'un lancement à l'autre. Exportez pour en faire un clip.") : QStringLiteral("Exportez pour garder vos changements après la fermeture.");
    // The bar of the title holds what exports; why it cannot yet is said at the foot of the side, on as many lines as it takes.
    m_exportNote->setText(format && (otherReady || reason == m_formatSummary->text()) ? QString() : said); m_exportNote->setVisible(!m_exportNote->text().isEmpty());
    m_export->setToolTip(reason); updateHistory();
}
bool ClipEditor::touched() const { return hasExportChanges() && !sameClipEdits(m_edit, m_usualEdit); }
bool ClipEditor::hasExportChanges() const {
    return m_initialized && !sameClipEdits(m_edit, m_originalEdit) && !sameClipEdits(m_edit, m_baseline);
}
void ClipEditor::setSharingBusy(bool busy) { m_sharingBusy = busy; updateActions(); }
// The clip being edited keeps the levels it shows: the new mix is where the next ones start.
void ClipEditor::setDefaultMix(const TrackMix& mix) { m_mix = mix; if (m_initialized) m_usualEdit = defaultEdit(m_info, m_mix); updateActions(); }
TrackMix ClipEditor::chosenMix() const {
    auto mix = m_mix; const auto levels = editLevels(m_edit);
    for (auto track = levels.cbegin(); track != levels.cend(); ++track) mix.insert(track.key(), track.value());
    return mix;
}
void ClipEditor::noteHighQualityExport(const QString& original, const ClipEdit& edit) {
    if (m_exports.size() >= 128 && !m_exports.contains(original)) m_exports.erase(m_exports.begin());
    m_exports.insert(original, edit); if (m_path == original) { m_baseline = edit; updateActions(); }
}
void ClipEditor::removeTrack(int stream) {
    if (!m_initialized || m_exporter.running()) return;
    for (int i = 0; i < m_edit.tracks.size(); ++i) if (m_edit.tracks[i].stream == stream) { m_edit.tracks.removeAt(i); break; }
    m_timeline->setEdit(m_edit); m_volumes = m_timeline->volumes(); m_mutes = m_timeline->mutes();
    fitTimeline();
    applyEdits(); stopAnalysis(); beginAnalysis();
}
void ClipEditor::restoreTracks() {
    auto restored = defaultEdit(m_info, m_mix).tracks;
    for (auto& track : restored) for (const auto& kept : m_edit.tracks) if (kept.stream == track.stream) track = kept;
    m_edit.tracks = std::move(restored); m_timeline->setEdit(m_edit); m_volumes = m_timeline->volumes(); m_mutes = m_timeline->mutes();
    fitTimeline();
    applyEdits(); stopAnalysis(); beginAnalysis();
}
// The preview keeps a height worth looking at; within what is left, the timeline shows every track, or what the grip gave it.
void ClipEditor::fitTimeline() {
    int wanted = m_timeline->preferredHeight();
    // Around the picture and the timeline: the margins, the grip, the bar of tools, and the line of the whole clip while it shows.
    const auto margins = m_center->contentsMargins(); const int around = margins.top() + margins.bottom() + m_center->spacing() * 2 + 10 + m_transport->height() + (m_overviewBar && !m_overviewBar->isHidden() ? m_overviewBar->height() : 0) + 2;
    const int least = m_timeline->leastHeight(), page = height() - m_header->height() - 1 - around, room = page - 220;
    // Left to itself, the timeline leaves the side the height that keeps what exports at its foot, four tracks staying in view; the others scroll.
    if (m_timelineWanted <= 0) wanted = std::max(std::min(wanted, page - exportRoom), std::min(wanted, m_timeline->heightForTracks(4)));
    wanted = std::clamp(m_timelineWanted > 0 ? m_timelineWanted : wanted, least, std::max(least, room));
    m_timeline->setFixedHeight(wanted);
}
// The tools that cut stand in the middle of their bar, as long as it has the room for it.
void ClipEditor::placeTools() {
    if (!m_toolsGap) return;
    // From where the row has put them: the gap before the tools takes what brings their middle to the middle of the row,
    // and no more than what the row has left before the steps.
    m_transport->layout()->activate();
    const int gap = m_toolsGap->width(), after = m_toolsHost->x() + m_toolsHost->width();
    const int centred = gap + m_transport->width() / 2 - (m_toolsHost->x() + m_toolsHost->width() / 2), most = gap + m_stepsHost->x() - after - m_transport->layout()->spacing();
    const int wanted = std::max(4, std::min(centred, most)); if (wanted != gap) m_toolsGap->setFixedWidth(wanted);
}
void ClipEditor::exportClip() {
    if (m_exporter.running()) return;
    if (compressChosen()) { if (m_initialized && !m_sharingBusy && !m_denoiser.busy()) emit discordRequested(m_info, m_edit); return; }
    if (m_formatMode && m_formatMode->currentIndex() > 0) { exportOther(m_formatMode->currentIndex() == 1 ? ClipExportOptions::Kind::Gif : ClipExportOptions::Kind::Sound); return; }
    const QFileInfo original(m_path); const auto path = QFileDialog::getSaveFileName(this, QStringLiteral("Exporter le clip modifié"), original.dir().filePath(original.completeBaseName() + QStringLiteral(" (édité).mp4")), QStringLiteral("Vidéo MP4 (*.mp4)"), nullptr, QFileDialog::DontConfirmOverwrite); if (path.isEmpty()) return;
    QString error; if (!exportTo(path.endsWith(".mp4", Qt::CaseInsensitive) ? path : path + ".mp4", error)) emit failed(QStringLiteral("Export impossible"), error);
}
bool ClipEditor::exportTo(const QString& path, QString& error) {
    if (m_sharingBusy) { error = QStringLiteral("Attendez la fin de la compression avant un autre export."); return false; }
    if (!hasExportChanges() || !m_player.snapshot().loaded) { error = QStringLiteral("Modifiez le clip avant de l'exporter."); return false; }
    ClipExportOptions options; options.keepQuality = true; options.exactStart = m_exactStart; options.lighten = m_lighten;
    if (!m_exporter.start(m_info, m_edit, path, error, qualityEncoders(m_info.videoCodec), options)) return false;
    m_exportKind = ClipExportOptions::Kind::Video; m_exportSource = m_path; m_exportEdit = m_edit; m_exportClock.restart(); m_banner->hide();
    showExportDialog(QFileInfo(path).fileName());
    updateActions(); return true;
}
// The export holds the editor for its whole length: it is shown in the middle of the window, large,
// and stays until it ends. Then it says what was written and offers what may follow.
void ClipEditor::showExportDialog(const QString& name) {
    closeExportDialog();
    auto* dialog = new ExportDialog(this); m_exportDialog = dialog; dialog->setObjectName("export-dialog"); dialog->setAttribute(Qt::WA_DeleteOnClose);
    m_exportMark = new IconBox(QStringLiteral("save"), tk::accent, tk::accentSoft); dialog->setHeading(QStringLiteral("Export en cours"), name, m_exportMark, false);
    m_exportProgress = new QWidget; auto* progress = new QVBoxLayout(m_exportProgress); progress->setContentsMargins(0, 0, 0, 0); progress->setSpacing(10);
    auto* figures = new QHBoxLayout; m_exportPercent = monoLabel(QStringLiteral("0 %"), 26, tk::text, QFont::Bold); m_exportPercent->setObjectName("export-percent"); figures->addWidget(m_exportPercent, 0, Qt::AlignBottom); figures->addStretch();
    m_exportEta = label({}, "small"); figures->addWidget(m_exportEta, 0, Qt::AlignBottom); progress->addLayout(figures);
    m_exportBar = new Bar(nullptr, 8); m_exportBar->setObjectName("export-progress"); progress->addWidget(m_exportBar);
    progress->addWidget(label(QStringLiteral("L'édition reprend dès la fin de l'export. L'original n'est pas modifié."), "hint", true)); dialog->body()->addWidget(m_exportProgress);
    auto* cancel = new Button(QStringLiteral("Annuler l'export")); cancel->setObjectName("cancel-export"); dialog->footer()->addWidget(cancel);
    connect(cancel, &QPushButton::clicked, this, [this] { m_exporter.cancel(); });
    dialog->open();
}
void ClipEditor::showExportResult(const QString& path) {
    auto* dialog = static_cast<ExportDialog*>(m_exportDialog.data()); if (!dialog) return;
    dialog->unlock(); m_exportProgress->hide(); m_exportMark->set(QStringLiteral("ok"), tk::accent, tk::accentSoft); dialog->setFixedWidth(640);
    const QFileInfo file(path);
    // What lightening did: how much lighter the file is than a copy without loss, or why it was not lightened.
    if (const auto plain = m_exporter.plainVideoBytes(); m_exporter.outcome() == ClipExporter::Outcome::Lightened && plain > file.size()) {
        auto* gain = label(QStringLiteral("Allégé : %1 au lieu d'environ %2 sans perte, soit %3 % de moins.").arg(formatBytes(file.size()), formatBytes(plain)).arg(qRound(100.0 * (plain - file.size()) / plain)), "hint", true); gain->setObjectName("export-weight-result"); dialog->body()->addWidget(gain);
    } else if (m_exporter.outcome() == ClipExporter::Outcome::AlreadyLight) {
        auto* kept = label(QStringLiteral("Ce clip était déjà à son poids utile : l'alléger n'aurait presque rien gagné, il a été exporté sans perte."), "hint", true); kept->setObjectName("export-weight-result"); dialog->body()->addWidget(kept);
    }
    dialog->body()->addWidget(label(QStringLiteral("Le nouveau clip est dans la bibliothèque. L'original n'a pas changé : gardez-le, ou mettez-le à la corbeille s'il ne sert plus."), "hint", true));
    const bool beside = file.absolutePath() == QFileInfo(m_exportSource).absolutePath();
    dialog->setHeadingTexts(QStringLiteral("Exporté : %1 · %2").arg(file.fileName(), formatBytes(file.size())),
        !beside ? QDir::toNativeSeparators(file.absolutePath()) : m_game.isEmpty() ? QStringLiteral("Rangé à côté de l'original.") : QStringLiteral("Rangé dans %1, à côté de l'original.").arg(m_game));
    while (auto* item = dialog->footer()->takeAt(0)) { if (item->widget()) item->widget()->deleteLater(); delete item; }
    auto* trash = new Button(QStringLiteral("trash"), QStringLiteral("Mettre l'original à la corbeille…"), Button::Danger); trash->setObjectName("export-trash-original"); dialog->footerLeft()->addWidget(trash);
    auto* close = new Button(QStringLiteral("Fermer")); close->setObjectName("export-close");
    auto* open = new Button(QStringLiteral("open"), QStringLiteral("Ouvrir le nouveau clip"), Button::Primary); open->setObjectName("export-open"); open->setAutoDefault(false);
    dialog->footer()->addWidget(close); dialog->footer()->addWidget(open); close->setDefault(true);
    connect(close, &QPushButton::clicked, dialog, &QDialog::accept);
    // The dialog closes first: what follows (the editor on the new clip, a confirmation) opens on the window.
    connect(open, &QPushButton::clicked, this, [this, dialog] { dialog->accept(); if (!m_exportedPath.isEmpty()) emit openRequested(m_exportedPath); });
    connect(trash, &QPushButton::clicked, this, [this, dialog] { dialog->accept(); if (!m_exporter.running() && !m_exportSource.isEmpty()) emit deleteRequested(m_exportSource, false); });
    dialog->refit();
}
void ClipEditor::closeExportDialog() { if (auto* dialog = static_cast<ExportDialog*>(m_exportDialog.data())) { dialog->unlock(); dialog->accept(); } m_exportDialog = nullptr; }
// A passage is removed from the image shown, for a tenth of what the timeline shows (half a second to
// five): its ends are then moved in the timeline. Where the video is copied, it ends on a picture a
// copy can start on when one is near, so that nothing more than the passage is kept.
void ClipEditor::removePassage() {
    const auto state = m_player.snapshot(); if (!m_initialized || !state.loaded || m_exporter.running()) return;
    if (state.playing) m_player.setPlaying(false);
    const qint64 at = state.positionMs;
    for (const auto& kept : keptSpans(m_edit)) {
        if (at < kept.fromMs || at >= kept.toMs) continue;
        const qint64 from = std::max(at, kept.fromMs + 50); qint64 to = std::min(from + std::clamp<qint64>(m_timeline->visibleDuration() / 10, 500, 5000), kept.toMs - 50);
        if (m_snapsKeys) {
            qint64 nearest = -1;
            for (const auto key : m_info.keyframesUs) { const qint64 time = qRound64(key / 1000.0); if (time >= from + 50 && time <= kept.toMs - 50 && (nearest < 0 || std::abs(time - to) < std::abs(nearest - to))) nearest = time; }
            if (nearest >= 0 && std::abs(nearest - to) <= 2500) to = nearest;
        }
        if (to - from < 50) break;
        int index = 0; while (index < m_edit.cuts.size() && m_edit.cuts[index].fromMs < from) ++index;
        m_edit.cuts.insert(index, {from, to}); applyEdits(); return;
    }
    emit failed(QStringLiteral("Aucun passage à retirer ici"), QStringLiteral("Placez la lecture dans une partie gardée du clip, à plus d'un dixième de seconde de ses bords."));
}
// The interface set from an edit: what a step back, a step forward or the return to the clip as it opened shows.
void ClipEditor::showEdit(const ClipEdit& edit) {
    if (!m_initialized || !validateEdit(m_info, edit).isEmpty()) return;
    bool sameTracks = edit.tracks.size() == m_edit.tracks.size(); for (int track = 0; sameTracks && track < edit.tracks.size(); ++track) sameTracks = edit.tracks[track].stream == m_edit.tracks[track].stream;
    m_updating = true; m_edit = edit;
    m_start->setRange(0, m_info.durationMs / 1000.0 - 0.05); m_end->setRange(0.05, m_info.durationMs / 1000.0);
    m_start->setValue(m_edit.startMs / 1000.0); m_end->setValue(m_edit.endMs / 1000.0); m_audioMode->setCurrentIndex(m_edit.separateTracks ? 1 : 0);
    m_timeline->setEdit(m_edit); m_volumes = m_timeline->volumes(); m_mutes = m_timeline->mutes(); fitTimeline();
    for (int track = 0; track < m_edit.tracks.size(); ++track) { m_volumes[track]->setValue(qRound(m_edit.tracks[track].volume * 100)); m_mutes[track]->setChecked(m_edit.tracks[track].muted); }
    m_ratio = m_edit.crop == QRect(QPoint(), m_info.size) ? 0 : 4;
    if (m_ratio == 4) for (int shape = 1; shape < 4; ++shape) if (std::abs(m_edit.crop.width() / double(std::max(1, m_edit.crop.height())) - ratios[shape]) <= 0.02) m_ratio = shape;
    m_updating = false; updateCrop(m_edit.crop);
    if (!sameTracks) { stopAnalysis(); beginAnalysis(); }
}
// Each pause in the changes is one step: a handle dragged from one place to another is undone at once.
void ClipEditor::noteChange() { if (!sameClipEdits(m_edit, m_settled) || m_edit.separateTracks != m_settled.separateTracks) m_settle.start(); updateHistory(); }
void ClipEditor::settleChange() {
    m_settle.stop();
    if (!m_initialized || (sameClipEdits(m_edit, m_settled) && m_edit.separateTracks == m_settled.separateTracks)) { updateHistory(); return; }
    m_undone.append(m_settled); if (m_undone.size() > 200) m_undone.removeFirst();
    m_redone.clear(); m_settled = m_edit; updateHistory();
}
void ClipEditor::updateHistory() {
    const bool editable = m_initialized && !m_exporter.running();
    m_undo->setEnabled(editable && (!m_undone.isEmpty() || m_settle.isActive())); m_redo->setEnabled(editable && !m_redone.isEmpty() && !m_settle.isActive());
    m_reset->setEnabled(editable && !sameClipEdits(m_edit, m_usualEdit));
}
void ClipEditor::undo() {
    if (!m_initialized || m_exporter.running()) return;
    settleChange(); if (m_undone.isEmpty()) return;
    m_redone.append(m_settled); const auto edit = m_undone.takeLast(); showEdit(edit);
    // What the interface shows is what was settled: its controls may round a level by a hair.
    m_settle.stop(); m_settled = m_edit; updateHistory();
}
void ClipEditor::redo() {
    if (!m_initialized || m_exporter.running() || m_settle.isActive() || m_redone.isEmpty()) return;
    m_undone.append(m_settled); const auto edit = m_redone.takeLast(); showEdit(edit);
    m_settle.stop(); m_settled = m_edit; updateHistory();
}
void ClipEditor::showPage(int page) { motion::reveal(m_controls->parentWidget()); for (int index = 0; index < m_pages.size(); ++index) m_pages[index]->setVisible(index == page); }
// A level already made is heard at once; another is made first. « Aucune » gives the track back as it was recorded.
void ClipEditor::chooseDenoise(int stream, TrackDenoise mode) {
    if (!m_initialized || m_exporter.running()) return;
    m_denoiseErrors.remove(stream); m_denoiser.cancel(stream);
    if (mode != TrackDenoise::None && !denoisedTrackReady(m_path, stream, mode)) { m_denoiser.request(m_info, stream, mode); updateActions(); return; }
    for (auto& track : m_edit.tracks) if (track.stream == stream) track.denoise = mode;
    applyEdits();
}
// An edit found again (the next launch, a step undone) may ask for a sound no longer on the disk: it is made again.
void ClipEditor::keepDenoised() {
    for (const auto& track : std::as_const(m_edit.tracks))
        if (track.denoise != TrackDenoise::None && m_denoiser.pending(track.stream) == TrackDenoise::None && !m_denoiseErrors.contains(track.stream) && !denoisedTrackReady(m_path, track.stream, track.denoise)) m_denoiser.request(m_info, track.stream, track.denoise);
}
void ClipEditor::showDenoise() {
    if (!m_denoise) return;
    m_denoise->setVisible(m_initialized && !m_edit.tracks.isEmpty());
    QList<int> streams, shown; for (const auto& track : std::as_const(m_edit.tracks)) streams.append(track.stream); for (const auto& row : std::as_const(m_denoiseList)) shown.append(row.stream);
    if (streams != shown) {
        for (const auto& row : std::as_const(m_denoiseList)) delete row.host;
        m_denoiseList.clear();
        for (const auto& track : std::as_const(m_edit.tracks)) {
            DenoiseRow row; row.stream = track.stream; row.host = new QWidget; auto* column = new QVBoxLayout(row.host); column->setContentsMargins(0, 0, 0, 0); column->setSpacing(6);
            auto* name = new ElideLabel(track.name, "lbl"); name->setFullText(track.name); column->addWidget(name);
            row.level = new Segmented; row.level->setObjectName(QStringLiteral("track-noise-%1").arg(track.stream));
            for (const auto& level : {QStringLiteral("Aucune"), QStringLiteral("Normal"), QStringLiteral("Fort + silences")}) row.level->addOption(level);
            row.level->setToolTip(tip(QStringLiteral("Réduction du bruit"), QStringLiteral("Un seul niveau à la fois sur une piste."), {{QStringLiteral("Aucune"), QStringLiteral("La piste telle qu'elle a été enregistrée.")}, {QStringLiteral("Normal"), QStringLiteral("Retire le ronflement et le souffle, en gardant le naturel de la voix.")}, {QStringLiteral("Fort + silences"), QStringLiteral("Retire tout ce qui peut l'être, et baisse encore le son quand personne ne parle.")}}));
            column->addWidget(row.level);
            auto* foot = new QHBoxLayout; foot->setSpacing(6); row.state = label({}, "hint", true); row.state->setObjectName(QStringLiteral("track-noise-state-%1").arg(track.stream)); foot->addWidget(row.state, 1);
            row.stop = new Button(QStringLiteral("Arrêter"), Button::Ghost, Button::Small); row.stop->setObjectName(QStringLiteral("track-noise-stop-%1").arg(track.stream)); row.stop->setPadding(6); foot->addWidget(row.stop, 0, Qt::AlignTop); column->addLayout(foot);
            const int stream = track.stream;
            connect(row.level, &Segmented::currentChanged, this, [this, stream](int index) { chooseDenoise(stream, TrackDenoise(index)); });
            connect(row.stop, &QPushButton::clicked, this, [this, stream] { m_denoiser.cancel(stream); updateActions(); });
            m_denoiseRows->addWidget(row.host); m_denoiseList.append(row);
        }
    }
    for (int at = 0; at < m_denoiseList.size(); ++at) {
        const auto& row = m_denoiseList[at]; const auto& track = m_edit.tracks[at]; const auto waiting = m_denoiser.pending(row.stream);
        const bool done = std::any_of(m_info.audio.cbegin(), m_info.audio.cend(), [&](const ClipAudioInfo& audio) { return audio.stream == row.stream && audio.denoised; });
        // While a level is being made, it is the one shown: the track goes on sounding as it did until it is ready.
        { const QSignalBlocker block(row.level); row.level->setCurrentIndex(int(waiting != TrackDenoise::None ? waiting : track.denoise)); }
        row.level->setVisible(!done); row.stop->setVisible(waiting != TrackDenoise::None);
        row.state->setText(done ? QStringLiteral("Le bruit de cette piste a déjà été réduit : une seule réduction par piste.") : waiting != TrackDenoise::None ? (m_denoiser.running(row.stream) ? QStringLiteral("Réduction du bruit en cours…") : QStringLiteral("En attente de la piste précédente…"))
            : m_denoiseErrors.value(row.stream));
        row.state->setVisible(!row.state->text().isEmpty());
    }
}
void ClipEditor::setMarkLabels(const QHash<qint64,QString>& names) {
    m_names=names;m_labelInput->clear();refillMarks();
}
void ClipEditor::refillMarks() {
    while(auto* item=m_signets->takeAt(0)){
        if(auto* w=item->widget()){w->hide();w->deleteLater();}delete item;
    }
    for(qint64 at:std::as_const(m_marks)) {
        auto* row=new QWidget;auto* r=new QHBoxLayout(row);r->setContentsMargins(0,0,0,0);
        auto* go=new Button("flag",timeText(at),Button::Ghost,Button::Small);r->addWidget(go);
        auto* name=new QLineEdit(m_names.value(at));name->setMaxLength(100);name->setPlaceholderText("Sans titre");
        name->setObjectName("mark-"+QString::number(at));r->addWidget(name,1);
        auto* remove=new Button("x",QString(),Button::Ghost,Button::Small);remove->setToolTip("Retirer le signet");r->addWidget(remove);
        connect(name,&QLineEdit::textEdited,this,[this,at](QString text){if(m_marks.contains(at))m_names[at]=text.trimmed();});
        connect(name,&QLineEdit::editingFinished,this,[this,at]{if(m_marks.contains(at))emit marksChanged(m_path,m_marks);});
        connect(go,&QPushButton::clicked,this,[this,at]{m_player.seek(at);});
        connect(remove,&QPushButton::clicked,this,[this,at]{m_marks.removeAll(at);m_names.remove(at);setMarks(m_marks);emit marksChanged(m_path,m_marks);});
        m_signets->addWidget(row);
    }
}
void ClipEditor::addNamedMark() {
    if(!m_initialized)return;
    const auto at=m_player.snapshot().positionMs;
    if(!m_marks.contains(at)){
        if(m_marks.size()>=200)return;
        m_marks.append(at);
    }
    m_names[at]=m_labelInput->text().trimmed();m_labelInput->clear();
    setMarks(m_marks);emit marksChanged(m_path,m_marks);
}
void ClipEditor::setMarks(const QList<qint64>& marks) { m_marks = marks; std::sort(m_marks.begin(), m_marks.end()); refillMarks();if (m_overview && m_initialized) m_overview->setClip(m_info.durationMs, m_edit, m_marks); m_timeline->setMarks(m_marks); }
// A bookmark on the image shown; the one already there, within a third of a second, is removed instead.
void ClipEditor::toggleMark() {
    if (!m_initialized) return;
    const qint64 at = m_player.snapshot().positionMs; bool removed = false;
    for (int mark = 0; mark < m_marks.size() && !removed; ++mark) if (std::abs(m_marks[mark] - at) <= 300) { m_names.remove(m_marks[mark]); m_marks.removeAt(mark); removed = true; }
    if (!removed) { if (m_marks.size() >= 200) return; m_marks.insert(std::upper_bound(m_marks.begin(), m_marks.end(), at), at); }
    refillMarks();m_timeline->setMarks(m_marks); if (m_overview) m_overview->setClip(m_info.durationMs, m_edit, m_marks); emit marksChanged(m_path, m_marks);
}
void ClipEditor::setDraftsFile(const QString& path) {
    m_draftsFile = path; QFile file(path); if (!file.open(QIODevice::ReadOnly) || file.size() > 4 * 1024 * 1024) return;
    const auto drafts = QJsonDocument::fromJson(file.readAll()).object().value("drafts").toArray();
    for (const auto& value : drafts) {
        const auto entry = value.toObject(); const auto clip = entry.value("path").toString(); ClipEdit edit;
        if (clip.isEmpty() || m_drafts.size() >= 1024 || !editFromJson(entry.value("edit").toObject(), edit)) continue;
        m_identity[clip]=entry.value("identity").toString();
        m_resume[clip]=entry.value("position").toInteger();
        m_drafts.insert(clip, edit); m_keptDrafts.insert(clip);
    }
}
void ClipEditor::saveDrafts() {
    m_draftsSave.stop(); if (m_draftsFile.isEmpty()) return;
    if(m_initialized&&m_player.snapshot().loaded&&m_keptDrafts.contains(m_path))m_resume[m_path]=m_player.snapshot().positionMs;
    QJsonArray drafts;
    for(const auto& clip:std::as_const(m_keptDrafts))if(m_drafts.contains(clip))
        drafts.append(QJsonObject{{"path",clip},{"identity",m_identity.value(clip)},{"position",m_resume.value(clip)},{"edit",editToJson(m_drafts.value(clip))}});
    const auto data=QJsonDocument(QJsonObject{{"version",2},{"drafts",drafts}}).toJson(QJsonDocument::Compact);
    QSaveFile file(m_draftsFile);
    const bool saved=data.size()<=4*1024*1024&&drafts.size()<=1024&&file.open(QIODevice::WriteOnly)&&file.write(data)==data.size()&&file.commit();
    if(!saved)m_draftStatus->setText(QStringLiteral("Brouillon non enregistré · Vérifiez le disque"));
    else if(m_keptDrafts.contains(m_path))m_draftStatus->setText(QStringLiteral("Brouillon enregistré sur ce PC"));
}
void ClipEditor::exportOther(ClipExportOptions::Kind kind) {
    if (m_exporter.running() || !m_initialized) return;
    const bool gif = kind == ClipExportOptions::Kind::Gif; const QFileInfo original(m_path); const QString suffix = gif ? QStringLiteral(".gif") : QStringLiteral(".m4a");
    const auto path = QFileDialog::getSaveFileName(this, gif ? QStringLiteral("Exporter en GIF animé") : QStringLiteral("Exporter le son seul"), original.dir().filePath(original.completeBaseName() + suffix),
        gif ? QStringLiteral("Image animée GIF (*.gif)") : QStringLiteral("Son M4A (*.m4a)"), nullptr, QFileDialog::DontConfirmOverwrite);
    if (path.isEmpty()) return;
    QString error; if (!exportOtherTo(kind, path.endsWith(suffix, Qt::CaseInsensitive) ? path : path + suffix, error)) emit failed(QStringLiteral("Export impossible"), error);
}
bool ClipEditor::exportOtherTo(ClipExportOptions::Kind kind, const QString& path, QString& error) {
    if (m_sharingBusy) { error = QStringLiteral("Attendez la fin de la compression avant un autre export."); return false; }
    if (!m_initialized || !m_player.snapshot().loaded) { error = QStringLiteral("Le clip n'est pas encore chargé."); return false; }
    // About a megabyte a second: past a minute, a GIF is too heavy to be sent anywhere.
    if (kind == ClipExportOptions::Kind::Gif && keptDuration(m_edit) > 60000) { error = QStringLiteral("Un GIF de plus d'une minute pèserait des dizaines de Mo. Réduisez d'abord la sélection."); return false; }
    ClipExportOptions options; options.kind = kind;
    if (!m_exporter.start(m_info, m_edit, path, error, qualityEncoders(m_info.videoCodec), options)) return false;
    m_exportKind = kind; m_exportSource = m_path; m_exportClock.restart(); m_banner->hide();
    showExportDialog(QFileInfo(path).fileName());
    updateActions(); return true;
}
void ClipEditor::showOtherResult(const QString& path) {
    auto* dialog = static_cast<ExportDialog*>(m_exportDialog.data()); if (!dialog) return;
    dialog->unlock(); m_exportProgress->hide(); m_exportMark->set(QStringLiteral("ok"), tk::accent, tk::accentSoft); dialog->setFixedWidth(560);
    const QFileInfo file(path);
    dialog->body()->addWidget(label(m_exportKind == ClipExportOptions::Kind::Gif ? QStringLiteral("Le GIF se glisse tel quel dans Discord ou dans un message. Le clip n'a pas changé, et la bibliothèque non plus.")
        : QStringLiteral("Le son du montage, mixé en une piste. Le clip n'a pas changé, et la bibliothèque non plus."), "hint", true));
    dialog->setHeadingTexts(QStringLiteral("Exporté : %1 · %2").arg(file.fileName(), formatBytes(file.size())), QDir::toNativeSeparators(file.absolutePath()));
    while (auto* item = dialog->footer()->takeAt(0)) { if (item->widget()) item->widget()->deleteLater(); delete item; }
    auto* close = new Button(QStringLiteral("Fermer")); close->setObjectName("export-close");
    auto* reveal = new Button(QStringLiteral("folder"), QStringLiteral("Afficher dans le dossier"), Button::Primary); reveal->setObjectName("export-reveal"); reveal->setAutoDefault(false);
    dialog->footer()->addWidget(close); dialog->footer()->addWidget(reveal); close->setDefault(true);
    connect(close, &QPushButton::clicked, dialog, &QDialog::accept);
    connect(reveal, &QPushButton::clicked, this, [this, dialog, path] { dialog->accept(); emit revealRequested(path); });
    dialog->refit();
}
}
