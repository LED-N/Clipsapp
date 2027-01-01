#include "release_notes.h"
#include "core/i18n.h"
#include <QFile>
#include <QMap>
#include <QRegularExpression>
namespace clipsapp {
QList<NoteSection> parseReleaseNotes(const QString& markdown) {
    QList<NoteSection> sections; NoteSection current; bool inItem = false;
    static const QRegularExpression version(QStringLiteral("^v?\\d+(\\.\\d+)*$")), aloneBold(QStringLiteral("^\\*\\*([^*]+)\\*\\*:?$")), lead(QStringLiteral("^\\*\\*([^*]+)\\*\\*\\s*(?::|—)\\s*(.*)$"));
    const auto close = [&] { if (!current.title.isEmpty() || !current.paragraphs.isEmpty() || !current.items.isEmpty()) sections << current; current = {}; inItem = false; };
    const auto open = [&](const QString& title) { close(); current.title = title; };
    for (const auto& raw : markdown.split('\n')) {
        const auto line = QString(raw).remove('\r'); const auto trimmed = line.trimmed();
        if (trimmed.isEmpty()) { inItem = false; continue; }
        if (trimmed.startsWith('#')) {
            // The heading of the release itself ("## 0.8.3") says nothing the dialog's title does not.
            const auto title = trimmed.mid(trimmed.indexOf(QRegularExpression(QStringLiteral("[^#]")))).trimmed();
            if (!version.match(title).hasMatch() && !title.startsWith(QStringLiteral("Clipsapp"))) open(title);
            continue;
        }
        if (const auto bold = aloneBold.match(trimmed); bold.hasMatch()) { open(bold.captured(1).trimmed()); continue; }
        const int indent = int(line.indexOf(QRegularExpression(QStringLiteral("\\S"))));
        if (trimmed.startsWith(QStringLiteral("- ")) || trimmed.startsWith(QStringLiteral("* "))) {
            const auto text = trimmed.mid(2).trimmed();
            if (indent >= 2 && !current.items.isEmpty()) { current.items.last().details << text; continue; }
            NoteItem item;
            if (const auto match = lead.match(text); match.hasMatch() && !match.captured(2).isEmpty()) {
                item.lead = match.captured(1).trimmed(); item.text = match.captured(2).trimmed(); item.afterLead = item.text;
                if (!item.text.isEmpty()) item.text[0] = item.text[0].toUpper();
            } else item.text = text;
            // In the settings, or a page of the side bar such as the compressor.
            static const QRegularExpression place(QStringLiteral("\\s*(?:\\*\\*)?((?:Réglages|Barre latérale|Settings|Sidebar)\\s*→[^*.]*)(?:\\*\\*)?\\.?\\s*$"));
            if (const auto found = place.match(item.text); found.hasMatch() && found.capturedStart() > 0) { item.where = found.captured(1).trimmed(); item.text = item.text.left(found.capturedStart()).trimmed(); }
            if (const auto found = place.match(item.afterLead); found.hasMatch() && found.capturedStart() > 0) item.afterLead = item.afterLead.left(found.capturedStart()).trimmed();
            current.items << item; inItem = true; continue;
        }
        // A line that follows an item without a blank line continues it.
        if (inItem && !current.items.isEmpty()) {
            auto& item = current.items.last(); (item.details.isEmpty() ? item.text : item.details.last()) += ' ' + trimmed;
            if (item.details.isEmpty() && !item.afterLead.isEmpty()) item.afterLead += ' ' + trimmed;
            continue;
        }
        current.paragraphs << trimmed;
    }
    close(); return sections;
}
QList<ReleaseNotes> changelogReleases(const QString& markdown) {
    QList<ReleaseNotes> releases; static const QRegularExpression heading(QStringLiteral("^##\\s+v?(\\d+(?:\\.\\d+)*)\\s*$"));
    for (const auto& raw : markdown.split('\n')) {
        const auto line = QString(raw).remove('\r');
        if (const auto match = heading.match(line.trimmed()); match.hasMatch()) { releases.append({match.captured(1), {}}); continue; }
        if (!releases.isEmpty()) releases.last().notes += line + '\n';
    }
    for (auto& release : releases) release.notes = release.notes.trimmed();
    return releases;
}
QList<ReleaseNotes> bundledChangelog() {
    QFile file(QStringLiteral(":/CHANGELOG.md")); if (!file.open(QIODevice::ReadOnly)) return {};
    return changelogReleases(QString::fromUtf8(file.readAll()));
}

namespace {
const QMap<QString,Story> stories={
    {"1.0.0",{"Vos clips, du jeu au montage","Retrouvez une action par jeu ou par signet. Un clic lance l’aperçu, un double-clic ouvre le montage. Vos fichiers restent sur votre PC.","Voir mes clips","clips",0}},
    {"0.8.5",{"Le compresseur arrive","Réduisez la taille de vos clips pour libérer de l’espace ou préparez une copie à partager sur Discord.","Voir le compresseur","compress",5}},
    {"0.8.4",{"Enregistrez toute la partie","Démarrez ou arrêtez l’enregistrement avec votre raccourci. Le replay peut continuer à tourner en parallèle.","Voir les raccourcis","video",8}},
    {"0.8.3",{"Les captures d’écran","Capturez l’écran ou la fenêtre du replay dans sa résolution d’origine. Les images sont rangées par jeu.","Voir les captures","camera",2}},
    {"0.8.2",{"Quitter ferme aussi le replay","Quand vous quittez Clipsapp depuis la zone de notification, le logiciel et son replay s’arrêtent ensemble.","Voir les réglages","power",10}},
    {"0.8.1",{"Le replay jusqu’à 144 i/s","Choisissez 120 ou 144 images par seconde pour suivre le rythme de votre écran.","Régler la capture","gauge",6}},
    {"0.8.0",{"Vos clips sur votre PC","Gardez les dernières secondes d’une partie et retrouvez vos clips par jeu dans la bibliothèque.","Voir les clips","clips",0}}
};
}
Story journalStory(const QString& version) {
    auto story = stories.value(version,Story{trText("Nouveautés de la version ")+version,trText("Découvrez les nouveautés et les correctifs de cette version."),"Voir les clips","spark",0});
    story.name = trText(story.name);
    story.summary = trText(story.summary);
    story.action = trText(story.action);
    return story;
}
}
