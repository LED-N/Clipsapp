#pragma once
#include <QMap>
#include <QStringList>
#include <QVersionNumber>
#include <functional>

namespace clipsapp {
// The same catalogue travels in the setup and in the compatibility ZIP.
// Its digests check local integrity. Authenticating an update is the job of
// the download channel, before extracting or running any part of it.
struct InstallPackage {
    QString root, key, version;
    QMap<QString,QByteArray> files;
    qint64 bytes=0;
    QString program() const { return key+QStringLiteral(".exe"); }
    static QString catalogue() { return QStringLiteral("runtime/distribution.json"); }
    static QString manifest() { return QStringLiteral("runtime/manifest.txt"); }
    static QString remover() { return QStringLiteral("Uninstall.exe"); }
};
bool plainPath(const QString& path);
bool containsPath(const QString& directory,const QString& path);
bool installFileName(const QString& file,const QString& appKey);
QByteArray fileDigest(const QString& path);
bool inspectPackage(const QString& directory,const QString& key,InstallPackage& result,QString& error,
                    bool exact=false, const std::function<void(int)>& progress={});
}
