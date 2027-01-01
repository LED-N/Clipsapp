#pragma once
#include "platform/install.h"
#include <QFutureWatcher>
#include <QQuickView>

namespace clipsapp::quick {
// The bootstrap and an upgraded portable ZIP share this window. It needs no
// library index, hotkeys, audio device, capture service or networking.
class SetupWizard final : public QQuickView {
    Q_OBJECT
    Q_PROPERTY(QVariantMap palette READ palette CONSTANT)
    Q_PROPERTY(int motion READ motion CONSTANT)
    Q_PROPERTY(QVariantMap setup READ setup CONSTANT)
    Q_PROPERTY(QString location READ location NOTIFY locationChanged)
    Q_PROPERTY(QString locationError READ locationError NOTIFY locationChanged)
    Q_PROPERTY(int phase READ phase NOTIFY changed)
    Q_PROPERTY(int progress READ progress NOTIFY changed)
    Q_PROPERTY(QString detail READ detail NOTIFY changed)
public:
    enum ExitCode { Success=0, Declined=1, Error=10 };
    SetupWizard(install::Plan plan,QString previousVersion,bool channel);
    int run();
    QVariantMap palette() const;
    int motion() const;
    QVariantMap setup() const;
    QString location() const;
    QString locationError() const { return m_locationError; }
    Q_INVOKABLE void chooseLanguage(bool english);
    Q_INVOKABLE void browse();
    Q_INVOKABLE void restoreLocation();
    int phase() const { return m_phase; }
    int progress() const { return m_progress; }
    QString detail() const { return m_detail; }
    Q_INVOKABLE void submit(bool login,bool shortcut,const QString& replay,const QString& updates);
    Q_INVOKABLE void finish(bool open=false);
    Q_INVOKABLE void moveWindow() { if (!m_plan.paths.isTest()) startSystemMove(); }
signals:
    void changed();
    void locationChanged();
    void completed(int result);
protected:
    void closeEvent(QCloseEvent* event) override;
private:
    void setLocation(const QString& path);
    void runIsolated();
    bool saveView(const QString& name);
    install::Plan m_plan;
    QString m_previous,m_detail,m_locationError,m_testPick;
    bool m_channel=false,m_failed=false,m_browsing=false,m_languageChosen=false;
    int m_phase=0,m_progress=0;
    QFutureWatcher<install::Result> m_task;
};
}
