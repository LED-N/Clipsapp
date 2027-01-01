#include "studio.h"
#include "core/i18n.h"
#include <QDir>
#include <QJsonArray>
#include <QEventLoop>
#include <QQuickItem>
#include <QSGRendererInterface>

namespace clipsapp::quick {
namespace {
void nextPaint(int delay) {
    QEventLoop wait;
    QTimer::singleShot(delay,&wait,&QEventLoop::quit);
    wait.exec(QEventLoop::ExcludeUserInputEvents);
}
}
QJsonObject Studio::smokeReport() const {
    const auto& catalog=m_prefs->catalog();
    const auto* scene=rootObject()?rootObject()->findChild<QQuickItem*>("scene"):nullptr;
    return {{"version",version()},{"configPath",m_store.filePath()},{"profiles",m_config.profiles.size()},
            {"microphones",catalog.microphones.size()},{"applications",catalog.applications.size()},
            {"outputs",catalog.outputs.size()},{"videoTargets",catalog.videoTargets.size()},
            {"captureImplemented",ReplayEngine::supported()},{"configurationError",m_error},{"interface","Qt Quick / QML"},
            {"graphicsApi",int(rendererInterface()->graphicsApi())},{"software",software()},
            {"page",scene?scene->property("page").toInt():-1},{"qmlWarnings",QJsonArray::fromStringList(m_qmlIssues)}};
}
bool Studio::smokeCheck(QString& error) {
    if (!m_isolated || !m_error.isEmpty() || !rootObject()) {
        error=m_error.isEmpty()?trText("Session de test indisponible."):m_error; return false;
    }
    const auto* const scene=rootObject()->findChild<QQuickItem*>("scene");
    if (!scene || (!m_updatedFrom.isEmpty() && scene->property("page").toInt()!=26) || grabWindow().isNull()) {
        error=trText("La fenêtre Qt Quick n’a pas rendu la page attendue."); return false;
    }
    const auto original=m_config;
    const auto probe=profile().video.fps==30?60:30;
    m_prefs->set("fps",probe);
    if (profile().video.fps!=probe || !dirty()) { error=trText("Le profil n’a pas été modifié."); return false; }
    if (!m_store.save(m_config,error)) return false;
    AppConfig read;
    const bool saved=m_store.load(read,error) && read.activeProfile() && read.activeProfile()->video.fps==probe;
    m_config=m_saved=original;
    if (!m_store.save(original,error)) return false;
    syncConfig();
    if (!saved) { error=trText("La relecture du profil a échoué."); return false; }
    if (!m_qmlIssues.isEmpty()) { error=m_qmlIssues.join("\n"); return false; }
    return true;
}
bool Studio::writePreviews(const QString& directory,QString& error) {
    if (!m_isolated || !QDir().mkpath(directory)) { error=trText("Dossier des aperçus inaccessible."); return false; }
    auto* const scene=rootObject()->findChild<QQuickItem*>("scene");
    if (!scene) { error=trText("Scène absente."); return false; }
    const int page=scene->property("page").toInt(), detail=scene->property("detail").toInt();
    struct Sample { const char* file; int page,section; };
    for (const Sample shot: {
        Sample{"library",0,0},{"captures",2,0},{"compressor",5,0},{"settings-capture",6,0},{"settings-audio",6,1},
        {"shortcuts",6,2},{"settings-general",6,3},{"system",6,4},{"diagnostic",20,0},{"journal",26,0},{"onboarding",13,0}
    }) {
        scene->setProperty("page",shot.page); scene->setProperty("detail",shot.section);
        nextPaint(432);
        const auto file=QDir(directory).filePath(QString::fromLatin1(shot.file)+".png");
        if (!grabWindow().save(file,"PNG")) { error=trText("Impossible d’enregistrer ")+file; return false; }
    }
    scene->setProperty("detail",detail); scene->setProperty("page",page);
    if (!m_qmlIssues.isEmpty()) { error=m_qmlIssues.join("\n"); return false; }
    return true;
}
}
