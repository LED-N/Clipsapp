#include "compressor_page.h"
#include "compress_batch.h"
#include "thumbnail_cache.h"
#include "widgets.h"
#include <QFileInfo>
#include <QHBoxLayout>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QVBoxLayout>
#include <algorithm>

namespace clipsapp {
namespace {
struct Preset { qint64 bytes; const char* name; };
const Preset presets[]{{20000000, "sans Nitro"}, {50000000, "Nitro Basic"}, {100000000, "serveur niveau 3"}, {1000000000, "Nitro"}};
class PartialBox final : public QWidget {
public:
    PartialBox() { setFixedSize(18, 18); }
protected:
    void paintEvent(QPaintEvent*) override { QPainter painter(this); Toggle::paintBox(painter, rect(), true, true); }
};
class Thumb final : public QWidget {
public:
    Thumb(ThumbnailCache* cache, const ClipEntry& clip) : m_cache(cache), m_path(clip.path), m_key(ThumbnailCache::keyFor(clip.path, clip.size, clip.modified)) { setFixedSize(80, 45); connect(cache, &ThumbnailCache::ready, this, qOverload<>(&QWidget::update)); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this); painter.setRenderHint(QPainter::Antialiasing); QPainterPath rounded; rounded.addRoundedRect(rect(), 4, 4); painter.setClipPath(rounded); painter.fillRect(rect(), tk::raised);
        const auto* preview = m_cache->preview(m_key);
        if (!preview) m_cache->request(m_key, m_path);
        if (preview && !preview->image.isNull()) { painter.setRenderHint(QPainter::SmoothPixmapTransform); const auto shown = QSizeF(preview->image.size()).scaled(QSizeF(size()), Qt::KeepAspectRatio); painter.drawImage(QRectF((width() - shown.width()) / 2, (height() - shown.height()) / 2, shown.width(), shown.height()), preview->image); }
        else paintIcon(painter, QStringLiteral("film"), QRectF(width() / 2.0 - 8, height() / 2.0 - 8, 16, 16), tk::text3);
    }
private:
    ThumbnailCache* m_cache; QString m_path, m_key;
};
}
QString CompressorPage::limitName(qint64 bytes) { for (const auto& preset : presets) if (preset.bytes == bytes) return QString::fromUtf8(preset.name); return QStringLiteral("personnalisée"); }
CompressorPage::CompressorPage(ThumbnailCache* cache, CompressBatch* batch, QWidget* parent) : QWidget(parent), m_cache(cache), m_batch(batch) {
    setObjectName("compressor-page");
    auto* outer = new QVBoxLayout(this); outer->setContentsMargins(0, 0, 0, 0); outer->setSpacing(0);
    auto* content = new QWidget; auto* layout = new QVBoxLayout(content); m_content = layout; layout->setContentsMargins(36, 34, 36, 24); layout->setSpacing(24);
    auto* scroll = new QScrollArea; scroll->setWidgetResizable(true); scroll->setFrameShape(QFrame::NoFrame); scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff); scroll->setWidget(content); outer->addWidget(scroll);
    auto* titles=new QHBoxLayout;
    auto* title=label("Compresseur","title");title->setFont(uiFont(32,QFont::Bold));
    titles->addWidget(title,1);
    m_goal=new Segmented;m_goal->setObjectName("compress-purpose");
    m_goal->addOption("Stockage local");m_goal->addOption("Copie Discord");
    m_goal->setCurrentIndex(0);m_goal->setMinimumWidth(330);
    titles->addWidget(m_goal);layout->addLayout(titles);

    // A library compressing behind the window says where it is.
    auto* running = card(); m_running = running; running->setObjectName("compressor-running"); auto* runningLayout = new QHBoxLayout(running); runningLayout->setContentsMargins(14, 12, 14, 12); runningLayout->setSpacing(14);
    runningLayout->addWidget(new IconBox(QStringLiteral("compress"), tk::accent, tk::accentSoft));
    auto* runningTexts = new QVBoxLayout; runningTexts->setSpacing(6); auto* runningLine = new QHBoxLayout; m_runningTitle = label({}, "strong"); runningLine->addWidget(m_runningTitle, 1); m_runningDetail = monoLabel({}, 12, tk::text2); runningLine->addWidget(m_runningDetail);
    runningTexts->addLayout(runningLine); m_runningBar = new Bar; runningTexts->addWidget(m_runningBar); runningLayout->addLayout(runningTexts, 1);
    auto* show = new Button(QStringLiteral("Voir"), Button::Secondary, Button::Small); show->setObjectName("compressor-running-show"); runningLayout->addWidget(show);
    auto* stop = new Button(QStringLiteral("Arrêter"), Button::Ghost, Button::Small); stop->setObjectName("compressor-running-stop"); stop->setTextColor(tk::danger); runningLayout->addWidget(stop);
    layout->addWidget(running); running->hide();

    auto* goals = new QHBoxLayout; goals->setSpacing(12);
    auto* dashboard=card();
    auto* panel=new QHBoxLayout(dashboard);
    panel->setContentsMargins(20,22,20,22);panel->setSpacing(30);
    auto* figures=new QVBoxLayout;
    figures->addWidget(caption("Sélection"));
    m_total=label({},"strong");m_total->setFont(uiFont(25,QFont::Bold));figures->addWidget(m_total);
    m_volume=label({},"t2");figures->addWidget(m_volume);
    panel->addLayout(figures);panel->addWidget(separator(true));
    auto* meter=new QVBoxLayout;
    meter->addWidget(caption("Part de la bibliothèque"));
    m_occupied=new Bar(nullptr,14);meter->addWidget(m_occupied);
    m_spaceFigures = label({}, "small"); m_discordFigures = label({}, "small");
    m_library = new Button(QStringLiteral("compress"), QStringLiteral("Toute la bibliothèque…"), Button::Secondary); m_library->setObjectName("compress-library"); m_library->setToolTip(tip(QStringLiteral("Compresser toute la bibliothèque"), QStringLiteral("Chaque clip est réencodé sans perte visible, l'un après l'autre, en arrière-plan."), {}, {}, QStringLiteral("Pour quelques clips seulement : cochez-les dans la liste, ou dans la bibliothèque, puis « Compresser ».")));
    m_limitButton = new Button(QString()); m_limitButton->setObjectName("compress-limit"); m_limitButton->setTrailingIcon(QStringLiteral("down")); m_limitButton->setSpread(true);
    m_limitButton->setToolTip(tip(QStringLiteral("Limite d'envoi de Discord"), QStringLiteral("Le poids qu'un fichier ne doit pas dépasser pour partir dans Discord, selon votre abonnement."), {}, {}, QStringLiteral("La bibliothèque marque chaque clip prêt pour Discord, ou non, selon cette limite.")));
    meter->addWidget(m_spaceFigures);meter->addWidget(m_discordFigures);panel->addLayout(meter,1);
    auto* choices=new QVBoxLayout;choices->setSpacing(9);
    choices->addWidget(m_library);choices->addWidget(m_limitButton);
    m_process=new Button("compress","Compresser la sélection",Button::Primary,Button::Large);
    m_process->setObjectName("compress-checked");
    choices->addWidget(m_process);
    panel->addLayout(choices);goals->addWidget(dashboard);layout->addLayout(goals);
    connect(m_process,&QPushButton::clicked,this,[this]{
        const auto files=checkedPaths();
        if(!files.isEmpty()&&!m_busy)emit compressRequested(files,m_goal->currentIndex()==1?Discord:Space);
    });
    connect(m_goal,&Segmented::currentChanged,this,[this]{updateSelection();});

    m_oldCopies = new Banner(Banner::Info, QStringLiteral("folder")); m_oldCopies->setObjectName("compressor-old-copies"); m_oldCopies->hide(); layout->addWidget(m_oldCopies);
    auto* openOld = new Button(QStringLiteral("Ouvrir le dossier"), Button::Secondary, Button::Small); auto* deleteOld = new Button(QStringLiteral("trash"), QStringLiteral("Supprimer…"), Button::Danger, Button::Small); deleteOld->setObjectName("compressor-old-delete");
    m_oldCopies->actions()->addWidget(openOld); m_oldCopies->actions()->addWidget(deleteOld);

    m_heaviestHost = new QWidget; auto* heaviestLayout = new QVBoxLayout(m_heaviestHost); heaviestLayout->setContentsMargins(0, 4, 0, 0); heaviestLayout->setSpacing(8);
    // The heaviest clips, ticked like those of the library to compress several at once.
    auto* heaviestHead = new QHBoxLayout; heaviestHead->addWidget(caption(QStringLiteral("Les plus lourds")), 1);
    m_checkAll = new Toggle(QStringLiteral("Tout cocher"), Toggle::Box); m_checkAll->setObjectName("heaviest-check-all"); m_checkAll->setFont(uiFont(12)); heaviestHead->addWidget(m_checkAll); heaviestLayout->addLayout(heaviestHead);
    auto* well = card("well"); well->setObjectName("compressor-heaviest"); m_heaviest = new QVBoxLayout(well); m_heaviest->setContentsMargins(1, 4, 1, 4); m_heaviest->setSpacing(0); heaviestLayout->addWidget(well);
    m_compressedNote = label({}, "small3", true); m_compressedNote->setObjectName("heaviest-compressed-note"); m_compressedNote->hide(); heaviestLayout->addWidget(m_compressedNote);
    // The bar of what is ticked floats at the bottom of the page, over the list, as in the library: its actions stay in reach wherever the list is scrolled.
    auto* selection = card("bar"); m_selection = selection; selection->setParent(this); selection->setObjectName("heaviest-selection"); selection->setFixedHeight(56); selection->hide(); auto* bar = new QHBoxLayout(selection); bar->setContentsMargins(16, 0, 10, 0); bar->setSpacing(8); bar->addWidget(new PartialBox);
    auto* barTexts = new QVBoxLayout; barTexts->setSpacing(0); barTexts->setContentsMargins(4, 0, 0, 0); barTexts->addStretch(); m_selectionTitle = label({}, "bold"); m_selectionTitle->setObjectName("heaviest-selection-count"); barTexts->addWidget(m_selectionTitle); m_selectionDetail = label({}, "small"); barTexts->addWidget(m_selectionDetail); barTexts->addStretch(); bar->addLayout(barTexts, 1);
    auto* roomSelected = new Button(QStringLiteral("compress"), QStringLiteral("Gagner de la place")); roomSelected->setObjectName("heaviest-compress"); bar->addWidget(roomSelected);
    auto* shareSelected = new Button(QStringLiteral("share"), QStringLiteral("Compresser pour Discord")); shareSelected->setObjectName("heaviest-discord"); bar->addWidget(shareSelected);
    auto* divider = separator(true); divider->setFixedHeight(28); bar->addSpacing(4); bar->addWidget(divider); bar->addSpacing(4);
    auto* uncheck = new Button(QStringLiteral("x"), QString(), Button::Ghost); uncheck->setToolTip(QStringLiteral("Tout décocher")); uncheck->setAccessibleName(uncheck->toolTip()); bar->addWidget(uncheck);
    m_selectionActions = {roomSelected, shareSelected};
    connect(roomSelected, &QPushButton::clicked, this, [this] { emit compressRequested(checkedPaths(), Space); });
    connect(shareSelected, &QPushButton::clicked, this, [this] { emit compressRequested(checkedPaths(), Discord); });
    connect(uncheck, &QPushButton::clicked, this, [this] { setChecked({}); });
    connect(m_checkAll, &QCheckBox::clicked, this, [this](bool all) { QSet<QString> paths; if (all) for (const auto& shown : m_shown) paths.insert(shown); setChecked(paths); });
    layout->addWidget(m_heaviestHost);
    m_empty = label(QStringLiteral("Aucun clip dans la bibliothèque pour l'instant : les clips sauvegardés apparaîtront ici, les plus lourds en premier."), "t2", true); layout->addWidget(m_empty);
    layout->addStretch();

    connect(m_library, &QPushButton::clicked, this, &CompressorPage::libraryRequested);
    connect(show, &QPushButton::clicked, this, &CompressorPage::batchRequested);
    connect(stop, &QPushButton::clicked, m_batch, &CompressBatch::cancel);
    connect(openOld, &QPushButton::clicked, this, &CompressorPage::openOldCopiesRequested);
    connect(deleteOld, &QPushButton::clicked, this, &CompressorPage::deleteOldCopiesRequested);
    connect(m_limitButton, &QPushButton::clicked, this, [this] {
        auto* menu = popupMenu(this); menu->setAttribute(Qt::WA_DeleteOnClose); menu->setMinimumWidth(m_limitButton->width());
        for (const auto& preset : presets) {
            const auto bytes = preset.bytes; auto* action = menu->addAction(bytes == m_limit ? icon(QStringLiteral("check"), tk::accent) : QIcon(iconPixmap(QString(), tk::text, 16)), formatLimit(bytes) + QStringLiteral(" · ") + QString::fromUtf8(preset.name));
            connect(action, &QAction::triggered, this, [this, bytes] { emit limitChosen(bytes); });
        }
        menu->popup(m_limitButton->mapToGlobal(QPoint(0, m_limitButton->height() + 4)));
    });
    connect(m_batch, &CompressBatch::changed, this, &CompressorPage::refreshBatch);
    connect(m_batch, &CompressBatch::runningChanged, this, &CompressorPage::refreshBatch);
    // A clip already compressed by Clipsapp is not offered again: a second pass would lose a little more for little room.
    connect(m_cache, &ThumbnailCache::marksReady, this, [this] { refreshFigures(); refreshHeaviest(); });
    setClips({}, m_limit); refreshBatch();
}
void CompressorPage::setBusy(bool busy) { m_busy = busy; m_library->setEnabled(!busy && !m_clips.isEmpty()); m_heaviestSignature.clear(); refreshHeaviest(); }
void CompressorPage::setClips(const QList<ClipEntry>& clips, qint64 limitBytes) {
    m_clips = clips; m_limit = limitBytes; int over = 0; for (const auto& clip : clips) over += clip.size > limitBytes;
    QList<QPair<QString, QString>> keys; for (const auto& clip : clips) keys.append({ThumbnailCache::keyFor(clip.path, clip.size, clip.modified), clip.path});
    m_cache->requestMarks(keys); refreshFigures();
    m_discordFigures->setText(over ? QStringLiteral("%1 clip%2 dépasse%3 %4").arg(over).arg(over > 1 ? "s" : "", over > 1 ? "nt" : "").arg(formatLimit(limitBytes)) : QStringLiteral("Tous les clips tiennent dans %1").arg(formatLimit(limitBytes)));
    m_limitButton->setText(QStringLiteral("Limite : %1 · %2").arg(formatLimit(limitBytes), limitName(limitBytes)));
    m_library->setEnabled(!m_busy && !clips.isEmpty());
    refreshHeaviest();
}
bool CompressorPage::compressed(const ClipEntry& clip) const { return m_cache->compressed(ThumbnailCache::keyFor(clip.path, clip.size, clip.modified)).value_or(false); }
void CompressorPage::refreshFigures() {
    qint64 total = 0; int done = 0; for (const auto& clip : std::as_const(m_clips)) { total += clip.size; done += compressed(clip); }
    const int count = int(m_clips.size());
    m_spaceFigures->setText(!count ? QStringLiteral("Bibliothèque vide") : done ? QStringLiteral("%1 clip%2 · %3 · %4 déjà compressé%5").arg(count).arg(count > 1 ? "s" : "").arg(formatBytes(total)).arg(done).arg(done > 1 ? "s" : "")
                                    : QStringLiteral("%1 clip%2 · %3 dans la bibliothèque").arg(count).arg(count > 1 ? "s" : "").arg(formatBytes(total)));
}
void CompressorPage::setOldCopies(int count, qint64 bytes) {
    m_oldCopies->setTexts(count > 1 ? QStringLiteral("%1 anciennes copies Discord · %2").arg(count).arg(formatBytes(bytes)) : QStringLiteral("Une ancienne copie Discord · %1").arg(formatBytes(bytes)),
        QStringLiteral("Elles datent d'avant le Compresseur, dans le dossier « Partage Discord ». Les copies pour Discord sont maintenant temporaires : celles-ci peuvent partir."));
    m_oldCopies->setVisible(count > 0);
}
void CompressorPage::refreshBatch() {
    const bool running = m_batch->running() && !m_batch->options().review;
    m_running->setVisible(running); if (!running) return;
    const auto& jobs = m_batch->jobs(); int done = 0; for (const auto& job : jobs) done += job.state != CompressJob::Pending && job.state != CompressJob::Running;
    m_runningTitle->setText(QStringLiteral("Compression de %1 clips · %2 %").arg(jobs.size()).arg(m_batch->percent()));
    m_runningDetail->setText(QStringLiteral("%1 sur %2 · %3 gagnés").arg(std::min<int>(done + 1, int(jobs.size()))).arg(jobs.size()).arg(formatBytes(m_batch->savedBytes())));
    m_runningBar->setValue(m_batch->percent() / 100.0);
}
void CompressorPage::refreshHeaviest() {
    QList<ClipEntry> sorted; int hidden = 0; for (const auto& clip : std::as_const(m_clips)) { if (compressed(clip)) ++hidden; else sorted.append(clip); }
    std::sort(sorted.begin(), sorted.end(), [](const ClipEntry& left, const ClipEntry& right) { return left.size > right.size; }); sorted = sorted.mid(0, 12);
    m_compressedNote->setText(hidden > 1 ? QStringLiteral("%1 clips déjà compressés par Clipsapp ne sont pas proposés ici.").arg(hidden) : QStringLiteral("Un clip déjà compressé par Clipsapp n'est pas proposé ici."));
    m_compressedNote->setVisible(hidden > 0 && !sorted.isEmpty());
    m_empty->setText(m_clips.isEmpty() ? QStringLiteral("Aucun clip dans la bibliothèque pour l'instant : les clips sauvegardés apparaîtront ici, les plus lourds en premier.") : QStringLiteral("Tous vos clips ont déjà été compressés par Clipsapp : il n'y a plus rien à proposer ici."));
    m_empty->setVisible(sorted.isEmpty()); m_heaviestHost->setVisible(!sorted.isEmpty());
    QString signature = QString::number(m_limit) + (m_busy ? "b" : ""); for (const auto& clip : sorted) signature += clip.path + QString::number(clip.size);
    if (signature == m_heaviestSignature) {updateSelection();return;}
    m_heaviestSignature = signature;
    while (auto* child = m_heaviest->takeAt(0)) { if (child->widget()) { child->widget()->hide(); child->widget()->deleteLater(); } delete child; }
    m_shown.clear(); m_checks.clear(); for (const auto& clip : sorted) m_shown.append(clip.path);
    // What is no longer among them is no longer ticked.
    for (auto it = m_checked.begin(); it != m_checked.end();) if (m_shown.contains(*it)) ++it; else it = m_checked.erase(it);
    for (int index = 0; index < sorted.size(); ++index) {
        const auto& clip = sorted[index];
        if (index) { auto* line = separator(); setThemedStyleSheet(line, QStringLiteral("background: {lineSoft};")); m_heaviest->addWidget(line); }
        auto* row = new QFrame; row->setFixedHeight(66); row->setProperty("path", clip.path); row->setCursor(Qt::PointingHandCursor); row->installEventFilter(this);
        auto* line = new QHBoxLayout(row); line->setContentsMargins(12, 0, 12, 0); line->setSpacing(12);
        auto* check = new Toggle({}, Toggle::Box); check->setObjectName(QStringLiteral("heaviest-check-%1").arg(index)); check->setChecked(m_checked.contains(clip.path)); line->addWidget(check); m_checks.append(check);
        auto highlight=[row](bool checked){
            setThemedStyleSheet(row,checked?"QFrame#compress-entry {background: {accentSoft};border-radius: 9px;}":"");
        };
        row->setObjectName("compress-entry");highlight(check->isChecked());
        connect(check,&QCheckBox::toggled,row,highlight);
        connect(check, &QCheckBox::clicked, this, [this, path = clip.path](bool on) { auto paths = m_checked; if (on) paths.insert(path); else paths.remove(path); setChecked(paths); });
        line->addWidget(new Thumb(m_cache, clip));
        auto* texts = new QVBoxLayout; texts->setSpacing(0); texts->addStretch(); texts->addWidget(new ElideLabel(clip.name, "strong", Qt::ElideMiddle)); texts->addWidget(new ElideLabel(clip.game, "small")); texts->addStretch(); line->addLayout(texts, 1);
        const bool fits = clip.size <= m_limit;
        // The weight drawn against the heaviest of the list, then written; a tick when the clip passes in Discord as it is.
        auto* weight = new Bar(nullptr, 4); weight->setFixedWidth(135); weight->setColors(check->isChecked()?tk::accent:tk::text3);connect(check,&QCheckBox::toggled,weight,[weight](bool on){weight->setColors(on?tk::accent:tk::text3);}); weight->setValue(sorted.first().size > 0 ? clip.size / double(sorted.first().size) : 0); line->addWidget(weight);
        auto* bytes = label(formatBytes(clip.size)); bytes->setFont(uiFont(12)); bytes->setFixedWidth(62); bytes->setAlignment(Qt::AlignRight | Qt::AlignVCenter); line->addWidget(bytes);
        auto* state = new QWidget; state->setFixedWidth(92); auto* stateRow = new QHBoxLayout(state); stateRow->setContentsMargins(0, 0, 0, 0);
        if (fits) { auto* tick = new IconLabel(QStringLiteral("check"), tk::accent, 14); tick->setToolTip(QStringLiteral("Prêt pour Discord : sous la limite de %1").arg(formatLimit(m_limit))); stateRow->addWidget(tick); stateRow->addStretch(); }
        else stateRow->addWidget(label(QStringLiteral("Plus de %1").arg(formatLimit(m_limit)), "small3"));
        line->addWidget(state);
        auto* room = new Button(QStringLiteral("compress"), QStringLiteral("Gagner de la place"), Button::Secondary, Button::Small); room->setObjectName(QStringLiteral("compress-space-%1").arg(index)); room->setEnabled(!m_busy); line->addWidget(room);
        auto* share = new Button(QStringLiteral("share"), QString(), Button::Ghost, Button::Small); share->setToolTip(QStringLiteral("Compresser pour Discord")); share->setAccessibleName(share->toolTip()); share->setEnabled(!m_busy); line->addWidget(share);
        const auto path = clip.path;
        connect(room, &QPushButton::clicked, this, [this, path] { emit compressRequested({path}, Space); });
        connect(share, &QPushButton::clicked, this, [this, path] { emit compressRequested({path}, Discord); });
        m_heaviest->addWidget(row);
    }
    updateSelection();
}
QStringList CompressorPage::checkedPaths() const { QStringList paths; for (const auto& path : m_shown) if (m_checked.contains(path)) paths.append(path); return paths; }
void CompressorPage::setChecked(const QSet<QString>& paths) {
    m_checked = paths; for (int index = 0; index < m_checks.size() && index < m_shown.size(); ++index) m_checks[index]->setChecked(m_checked.contains(m_shown[index]));
    updateSelection();
}
void CompressorPage::updateSelection() {
    const auto paths = checkedPaths(); qint64 bytes = 0; for (const auto& clip : m_clips) if (paths.contains(clip.path)) bytes += clip.size;
    const bool discord=m_goal->currentIndex()==1;
    qint64 total=0;for(const auto& clip:std::as_const(m_clips))total+=clip.size;
    m_occupied->setValue(total?double(bytes)/total:0.);
    m_total->setText(QString::number(paths.size())+(paths.size()==1?" clip":" clips"));
    m_volume->setText(formatBytes(bytes)+" au total");
    m_process->setEnabled(!paths.isEmpty()&&!m_busy);
    m_process->setText(discord?"Créer une copie Discord":"Compresser la sélection");
    m_library->setVisible(!discord);m_limitButton->setVisible(discord);
    m_spaceFigures->setVisible(!discord);m_discordFigures->setVisible(discord);
    m_selectionTitle->setText(paths.size() > 1 ? QStringLiteral("%1 clips cochés").arg(paths.size()) : QStringLiteral("1 clip coché"));
    m_selectionDetail->setText(QStringLiteral("%1 à compresser").arg(formatBytes(bytes)));
    for (auto* action : m_selectionActions) action->setEnabled(!m_busy);
    if (const bool visible = !paths.isEmpty(); visible == m_selection->isHidden()) {
        m_selection->setVisible(visible); m_content->setContentsMargins(36,34,36,visible?96:24);
        if (visible) { placeSelection(); m_selection->raise(); }
        emit selectionBarVisible(visible);
    }
    m_checkAll->setChecked(!m_shown.isEmpty() && paths.size() == m_shown.size()); m_checkAll->setVisible(!m_shown.isEmpty());
}
// A click on a row, beside its buttons, ticks it as its box does.
bool CompressorPage::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::MouseButtonRelease && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
        if (const auto path = watched->property("path").toString(); !path.isEmpty()) { auto paths = m_checked; if (!paths.remove(path)) paths.insert(path); setChecked(paths); return true; }
    }
    return QWidget::eventFilter(watched, event);
}
bool CompressorPage::selectionShown() const { return !m_selection->isHidden(); }
void CompressorPage::placeSelection() { m_selection->setGeometry(20, height() - 16 - 56, width() - 40, 56); }
void CompressorPage::resizeEvent(QResizeEvent* event) { QWidget::resizeEvent(event); placeSelection(); }
}
