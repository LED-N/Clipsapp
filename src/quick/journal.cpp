#include "studio.h"
#include "core/i18n.h"
#include "ui/release_notes.h"
#include <QRegularExpression>

namespace clipsapp::quick {
namespace {
const QList<ReleaseNotes>& journal() {
    static const auto list=bundledChangelog();
    return list;
}
QString clean(QString text) {
    // All notes are local. Only display link labels; no remote content.
    static const QRegularExpression link(R"(\[([^\]]+)\]\([^)]+\))");
    return text.replace(link,"\\1").remove("**").remove(QChar(0x60));
}
}
void Studio::announceUpdated(const QString& from) {
    m_updatedFrom=from.trimmed().left(40);
    emit installed(); emit navigate(26,0);
}
QStringList Studio::versions() const {
    QStringList result;
    for (const auto& release:journal()) result.append(release.version);
    return result;
}
QVariantMap Studio::release(int index) const {
    if (index<0 || index>=journal().size()) return {};
    const auto& entry=journal().at(index);
    const auto story=journalStory(entry.version);
    QVariantList groups;
    auto notes=entry.notes;
    if (englishUi()) {
        // Keep section IDs stable for the tabs. Translate each item as a whole
        // (including Markdown), retaining indentation for nested lists.
        auto lines=notes.split('\n');
        for (auto& line:lines) {
            const auto key=line.trimmed();
            if (key.isEmpty() || key.startsWith("**") || key.startsWith('#')) continue;
            line.replace(line.indexOf(key),key.size(),trText(key));
        }
        notes=lines.join('\n');
    }
    for (const auto& section:parseReleaseNotes(notes)) {
        QVariantList rows;
        for (const auto& item:section.items) {
            QString text=clean(item.text);
            for (const auto& detail : item.details) text+="\n• "+clean(detail);
            if (!item.where.isEmpty()) text+="\n"+clean(item.where);
            rows.append(QVariantMap{{"head",clean(item.lead)},{"body",text}});
        }
        for (const auto& line : section.paragraphs) rows.append(QVariantMap{{"head",""},{"body",clean(line)}});
        if (!rows.isEmpty()) groups.append(QVariantMap{{"kind",section.title},{"name",section.title.isEmpty()?QString("Notes"):trText(section.title)},{"rows",rows}});
    }
    return {{"version",entry.version},{"name",story.name},{"summary",story.summary},{"action",story.action},
            {"glyph",story.glyph},{"target",story.target},{"groups",groups}};
}
}
