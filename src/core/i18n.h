#pragma once
#include <QTranslator>

namespace clipsapp {
// Static UI strings only. File names, project metadata and device names are
// never looked up from a rendered label.
bool englishUi();
QString trText(const char* source);
QString trText(const QString& source);

class UiLanguage final : public QTranslator {
    Q_OBJECT
    Q_PROPERTY(bool english READ english NOTIFY changed)
public:
    static UiLanguage& instance();
    bool english() const { return englishUi(); }
    void select(bool english);
    bool isEmpty() const override { return !english(); }
    QString translate(const char* context, const char* source, const char* comment=nullptr, int n=-1) const override;
signals:
    void changed();
};
}
