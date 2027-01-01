#pragma once
#include "widgets.h"
#include "release_notes.h"
class QComboBox;
class QScrollArea;
namespace clipsapp {
// Inline markdown (bold, code, links) as the rich text of a label.
QString inlineMarkdown(const QString& text);

class JournalPage final : public QWidget {
    Q_OBJECT
public:
    explicit JournalPage(QWidget* parent=nullptr);
    void openInstalled(const QImage& cover, const QString& previous={});
    int shown() const { return release; }
signals:
    void navigate(int destination);
private:
    void openVersion(int index);
    void refreshDetails();
    QList<ReleaseNotes> versions;
    QList<NoteSection> sections;
    QList<Button*> choices;
    int release=0,section=0,part=0;
    QScrollArea* scroll;
    QImage artwork;
    QWidget* details=nullptr;
    QVBoxLayout* page;
    QString previous;
};
}
