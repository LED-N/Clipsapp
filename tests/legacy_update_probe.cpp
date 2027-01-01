// Optional, local-only compatibility check. test-setup.ps1 links this program
// with *the old portable edition's own* update.cpp and runs it from a synthetic
// installation. Never link the installed edition of the updater here.
#include "update.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QDebug>

int main(int argc,char** argv) {
    QCoreApplication app(argc,argv);
    using namespace clipsapp;
    const auto root=QCoreApplication::applicationDirPath();
    const QString name="Clipsapp.exe";
    static const QRegularExpression allowed("/build/qa-setup/test-[a-f0-9]{32}/portable$");
    QFile marker(QFileInfo(root).dir().filePath("isolated.txt"));
    if (!allowed.match(root).hasMatch() || !marker.open(QIODevice::ReadOnly) ||
        marker.readAll().trimmed()!="Clipsapp installer integration test" ||
        QFileInfo(QCoreApplication::applicationFilePath()).fileName()!=name) return 31;
    const auto asset=[](const QString& name) {
        return QJsonObject{{"name",name},{"state","uploaded"},{"size",1000},
            {"browser_download_url","https://github.com/Test/Clipsapp/releases/download/v1.0.0/"+name}};
    };
    // Put the setup first. The legacy updater must still find its own ZIP.
    const QString archive="Clipsapp-windows-x64.zip";
    const auto release=QJsonDocument(QJsonObject{{"tag_name","v1.0.0"},
        {"assets",QJsonArray{asset("Clipsapp-Setup-x64.exe"),asset(archive)}}}).toJson();
    QString error;
    const auto info=parseRelease(release,updateAssetSuffix(),error);
    if (!info || info->fileName!=archive || !trustedDownload(info->download,"Test/Clipsapp") ||
        !newerVersion(info->version,versionOfTag("0.8.5"))) return 32;
    const auto files=stagedRoot(QDir(updateWorkDirectory(root)).filePath("new"),name);
    if (!publishedCopy(root) || !canUpdateInPlace(root) || files.isEmpty()) return 33;
    // Windows must be able to move this process's still-loaded executable.
    if (!applyUpdate(files,root,name,error)) {
        qWarning().noquote()<<error;
        return 34;
    }
    return 0;
}
