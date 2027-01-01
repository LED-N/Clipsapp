#pragma once
#include "core/config.h"
#include "core/install_package.h"
#include <QJsonObject>
#include <functional>
#include <optional>

namespace clipsapp::install {
// Only current-user locations. Test runs replace every writable shell target,
// including the login key and the uninstall entry, with files in a private tree.
struct Locations {
    QString root, config, programs, login, registration, testRoot;
    QString defaultRoot() const;
    QString program() const;
    QString receipt() const;
    QString launcher() const;
    bool sameRoot(const QString& path) const;
    bool registered() const;
    QString previousVersion() const;
    bool isTest() const { return !testRoot.isEmpty(); }
};
Locations currentUser();
QString instanceName(const QString& config);
std::optional<Locations> testLocations(const QString& base);
struct Choices {
    bool login=false;
    bool shortcut=true;
    QString replay="off";
    QString updates="notify";
    QString language="fr";
};
struct Plan {
    Locations paths;
    QString source;
    bool migration=false;
    bool existing=false;
    bool reinstall=false;
    Choices suggested;
    AppConfig config;
    QByteArray original;
    QString problem;
    QString previous;
};
Plan prepare(Locations user,const QString& source,bool migrate);
// The directory picker returns an existing folder. Preview the actual target
// before committing anything, including when a dedicated child is needed.
QString pickedRoot(const Locations& paths,const QString& folder);
QString destinationError(const Plan& plan);
struct Result {
    bool ok=false;
    QString error;
};
using Progress=std::function<void(int,const QString&)>;
using Probe=std::function<bool(const QString&,QString&)>;
Result commit(const Plan& plan,const Choices& choices,const Probe& validate,const Progress& notify={});
bool probeStart(const QString& exe,QString& error);
bool prepareRemoval(const Locations& paths,QString& error);
bool recordVersion(const Locations& paths,const InstallPackage& package);
// Called by the installed version only after a working UI has been created.
bool refreshRegistration(const Locations& paths);
// Called after the new window is known to work. A cancelled or failed wizard
// never authorizes removal. Unrelated files are not installation files.
enum class Retirement { None, Busy, Complete, Kept, Unsafe };
Retirement retirePortable(const Locations& paths);
}
