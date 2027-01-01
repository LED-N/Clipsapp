#include "update_service.h"
#include "core/i18n.h"
#include "core/install_package.h"
#include "core/variant.h"
#include "platform/install.h"
#include <QFutureWatcher>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtConcurrent/QtConcurrentRun>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace clipsapp {
namespace {
#ifdef Q_OS_WIN
QString executableName() { return appKey()+".exe"; }
const auto setupName=QStringLiteral("Clipsapp-Setup-x64.exe");

// Keep parseRelease's version, state, size and digest checks. A suffix
// match alone is insufficient for a file that will be executed.
std::optional<UpdateInfo> windowsRelease(const QByteArray& body, bool installed, QString& error) {
    if (installed && !labBuild()) {
        auto release=QJsonDocument::fromJson(body).object();
        // A regular update never needs to start the installer. Keep supporting
        // releases that only have a setup, without bypassing a bad ZIP digest.
        for (const auto& value:release.value("assets").toArray()) {
            const auto asset=value.toObject();
            if (asset.value("name").toString().endsWith(updateAssetSuffix(),Qt::CaseInsensitive) &&
                asset.value("state").toString("uploaded")=="uploaded")
                return parseRelease(body,updateAssetSuffix(),error);
        }
        for (const auto& value:release.value("assets").toArray()) {
            const auto asset=value.toObject();
            if (asset.value("name").toString()!=setupName ||
                asset.value("state").toString("uploaded")!="uploaded") continue;
            release.insert("assets",QJsonArray{asset});
            return parseRelease(QJsonDocument(release).toJson(QJsonDocument::Compact),setupName,error);
        }
    }
    return parseRelease(body,updateAssetSuffix(),error);
}

// Re-read the on-disk executable off the UI thread, holding a read-only
// sharing lock until CreateProcess has opened it. Cancellation retains
// the private transfer directory only for the lifetime of this check.
using SetupLock=std::shared_ptr<void>;
SetupLock checkedSetup(const std::shared_ptr<QTemporaryDir>& transfer, const QString& path,
                       const QByteArray& digest, qint64 size) {
    if (!transfer || path!=transfer->filePath(setupName) || !plainPath(path)) return {};
    const auto native=QDir::toNativeSeparators(path).toStdWString();
    HANDLE handle=CreateFileW(native.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                              FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if (handle==INVALID_HANDLE_VALUE) return {};
    SetupLock lock(handle,[transfer](void* file){CloseHandle(file);});
    if (digest.size()!=64 || QFileInfo(path).size()!=size || fileDigest(path)!=digest) return {};
    return lock;
}
#else
QString executableName() { return QStringLiteral("clipsapp"); }
#endif
QNetworkRequest request(const QUrl& url, const QString& version, int quietMilliseconds) {
    QNetworkRequest result(url); result.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Clipsapp/%1").arg(version));
    result.setRawHeader("Accept", "application/vnd.github+json, application/octet-stream");
    result.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    // Gives up after that long without a byte, not after that long in total: a slow line still finishes.
    result.setTransferTimeout(quietMilliseconds); return result;
}
}
UpdateService::UpdateService(QString currentVersion, QString installDirectory, QObject* parent)
    : QObject(parent), m_network(new QNetworkAccessManager(this)), m_current(versionOfTag(currentVersion)), m_install(std::move(installDirectory)) {
    m_catalogued=QFileInfo::exists(QDir(m_install).filePath(InstallPackage::catalogue()));
}
UpdateService::~UpdateService() {
    if (m_reply) { m_reply->disconnect(this); m_reply->abort(); }
    if (m_unpacker) { m_unpacker->disconnect(this); m_unpacker->kill(); m_unpacker->waitForFinished(2000); }
    discardTransfer();
}
void UpdateService::discardTransfer() {
    if (m_file.isOpen()) m_file.close();
    if (!m_transfer) return;
    m_archive.clear();
    m_staged.clear();
    m_transfer.reset();
    const auto work=updateWorkDirectory(m_install);
    if (plainPath(work)) QDir().rmdir(work);
}
void UpdateService::setRepository(const QString& repository) { m_repository = repository.trimmed(); m_feed = latestReleaseUrl(m_repository); m_local = false; }
void UpdateService::setFeed(const QUrl& feed) { m_feed = feed; m_local = feed.isLocalFile(); }
QString UpdateService::executablePath() const { return QDir(m_install).filePath(executableName()); }
void UpdateService::setState(State state, const QString& error) { m_state = state; m_error = error; emit changed(); }
void UpdateService::fail(const QString& error) {
    discardTransfer();
    setState(State::Failed, error);
}
void UpdateService::check(bool manual) {
    if (!enabled() || m_state == State::Checking) return;
    // A download under way, or a version waiting for its restart, already answers the question.
    if (m_state == State::Downloading || m_state == State::Unpacking || m_state == State::Ready) { if (manual) emit available(true); return; }
    const State before = m_state == State::Available || m_state == State::Failed ? m_state : State::Idle; const QString errorBefore = m_error;
    setState(State::Checking);
    auto* reply = m_network->get(request(m_feed, m_current.toString(), 15000)); m_reply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, manual, before, errorBefore] {
        reply->deleteLater(); if (m_state != State::Checking || m_reply!=reply) return;
        const auto problem = reply->error(); const auto body = reply->readAll();
        // A repository without any release answers "not found": there is simply nothing newer.
        if (problem == QNetworkReply::ContentNotFoundError) { setState(State::Idle); emit upToDate(manual); return; }
        if (problem != QNetworkReply::NoError) { setState(before, errorBefore); emit checkFailed(trText("GitHub n'a pas répondu (%1).").arg(reply->errorString()), manual); return; }
        QString error;
#ifdef Q_OS_WIN
        const auto found=windowsRelease(body,m_catalogued,error);
#else
        const auto found=parseRelease(body,updateAssetSuffix(),error);
#endif
        if (!found) { setState(before, errorBefore); emit checkFailed(error, manual); return; }
        if (!newerVersion(found->version, m_current)) { m_info = {}; setState(State::Idle); emit upToDate(manual); return; }
        if (!m_local && !trustedDownload(found->download, m_repository)) { setState(before, errorBefore); emit checkFailed(trText("L'archive annoncée ne vient pas des publications du projet."), manual); return; }
        if (m_local && !found->download.isLocalFile()) {
            setState(before,errorBefore); emit checkFailed(trText("Le flux local ne peut tester que des archives locales."),manual); return;
        }
#ifdef Q_OS_WIN
        if (found->fileName==setupName && (found->download.fileName()!=setupName ||
            (!m_local && (m_feed!=latestReleaseUrl(m_repository) || !found->download.userInfo().isEmpty() ||
                          found->download.port(443)!=443)))) {
            setState(before,errorBefore); emit checkFailed(trText("L'archive annoncée ne vient pas des publications du projet."),manual); return;
        }
#endif
        const bool news = found->version != m_announced; m_info = *found; m_announced = found->version; setState(State::Available);
        if (news || manual) emit available(manual);
    });
}
void UpdateService::download() {
    if ((m_state != State::Available && m_state != State::Failed) || m_info.version.isNull()) return;
    if (!canUpdateInPlace(m_install)) { fail(trText("Le dossier de Clipsapp n'est pas modifiable par votre compte. Déplacez-le, par exemple dans Documents, ou téléchargez la nouvelle version depuis la page du projet.")); return; }
    static const QRegularExpression name("^[A-Za-z0-9][A-Za-z0-9_.-]*\\z");
    static const QRegularExpression digest("^[0-9a-f]{64}\\z");
    if (!name.match(m_info.fileName).hasMatch() || (m_catalogued && !digest.match(QString::fromLatin1(m_info.sha256)).hasMatch())) {
        fail(trText("Le nom ou l’empreinte de la mise à jour est absent ou invalide.")); return;
    }
    const QDir work(updateWorkDirectory(m_install));
    if (!plainPath(work.path()) || !QDir().mkpath(work.path())) {
        fail(trText("Le dossier des mises à jour est inaccessible.")); return;
    }
    m_transfer=std::make_shared<QTemporaryDir>(work.filePath("XXXXXX"));
    if (!m_transfer->isValid() || !plainPath(m_transfer->path())) {
        fail(trText("Impossible de réserver un dossier de téléchargement.")); return;
    }
    m_archive=m_transfer->filePath(m_info.fileName);
    m_staged.clear();
    m_file.setFileName(m_archive); m_hash.reset(); m_received = 0; m_fallbackTried = false;
    if (!QDir().mkpath(QFileInfo(m_archive).absolutePath()) || !m_file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) { fail(trText("Impossible d'écrire le téléchargement dans le dossier de Clipsapp.")); return; }
    setState(State::Downloading);
    auto* reply = m_network->get(request(m_info.download, m_current.toString(), 30000)); m_reply = reply;
    reply->setReadBufferSize(512*1024);
    const auto drain = [this, reply] {
        while (m_reply==reply && m_file.isOpen() && reply->bytesAvailable()>0) {
            const auto data=reply->read(256*1024);
            if (data.isEmpty()) return;
            if (data.size()>m_info.bytes-m_received || m_file.write(data)!=data.size()) {
                reply->abort(); return;
            }
            const int before=int(progress()*200);
            m_hash.addData(data); m_received+=data.size();
            if (int(progress()*200)!=before) emit changed();
        }
    };
    connect(reply, &QNetworkReply::readyRead, this, drain);
    connect(reply, &QNetworkReply::finished, this, [this, reply, drain] {
        reply->deleteLater(); if (m_state != State::Downloading || m_reply != reply) return;
        if (reply->error() == QNetworkReply::NoError) drain();
        if (reply->error() != QNetworkReply::NoError) { fail(trText("Le téléchargement s'est interrompu (%1).").arg(reply->errorString())); return; }
        finishDownload();
    });
}
void UpdateService::finishDownload() {
    const bool written = m_file.flush(); m_file.close();
    if (!written || m_received != m_info.bytes) { fail(trText("Le téléchargement est incomplet.")); return; }
    // GitHub publishes the fingerprint of each archive: a file altered on the way is not unpacked.
    if (!m_info.sha256.isEmpty() && m_hash.result().toHex() != m_info.sha256) { fail(trText("L'archive reçue n'est pas celle qui a été publiée. Rien n'a été installé.")); return; }
    unpack();
}
void UpdateService::unpack() {
    const auto transfer=m_transfer;
    if (m_state != State::Unpacking) setState(State::Unpacking);
    if (m_state!=State::Unpacking || !transfer || transfer!=m_transfer) return;
#ifdef Q_OS_WIN
    if (m_catalogued && m_info.fileName==setupName) {
        // A setup has only one possible output, created exclusively by
        // the bootstrapper. Never pass it a user-controlled destination.
        const auto target=transfer->filePath("p");
        auto* job=new QFutureWatcher<SetupLock>(this);
        connect(job,&QFutureWatcher<SetupLock>::finished,this,[this,job,transfer,target]{
            job->deleteLater();
            if (m_state!=State::Unpacking || transfer!=m_transfer) return;
            const auto lock=job->result();
            if (!lock || !plainPath(target) || QFileInfo::exists(target)) {
                fail(trText("L'archive reçue n'est pas celle qui a été publiée. Rien n'a été installé.")); return;
            }
            startUnpacker(m_archive,{QStringLiteral("/STAGE")},target,true);
        });
        job->setFuture(QtConcurrent::run(checkedSetup,transfer,m_archive,m_info.sha256,m_info.bytes));
        return;
    }
#endif
    const QString target=m_transfer->filePath(m_fallbackTried?"fallback":"new");
    if (!plainPath(target) || QFileInfo::exists(target) || !QDir().mkpath(target)) { fail(trText("Impossible de préparer le dossier de la nouvelle version.")); return; }
    QString program = QStringLiteral("tar"); QStringList arguments{QStringLiteral("-xf"), QDir::toNativeSeparators(m_archive), QStringLiteral("-C"), QDir::toNativeSeparators(target)};
#ifdef Q_OS_WIN
    // Windows ships its own tar, which reads zip archives and refuses paths that leave the target folder.
    const QDir system(QDir(qEnvironmentVariable("SystemRoot", QStringLiteral("C:/Windows"))).filePath(QStringLiteral("System32")));
    program = system.filePath(QStringLiteral("tar.exe"));
    if (m_fallbackTried || !QFileInfo::exists(program)) {
        m_fallbackTried = true; const auto quoted = [](QString path) { return QStringLiteral("'") + path.replace(QStringLiteral("'"), QStringLiteral("''")) + QStringLiteral("'"); };
        program = system.filePath(QStringLiteral("WindowsPowerShell/v1.0/powershell.exe"));
        arguments = {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"), QStringLiteral("-Command"), QStringLiteral("Expand-Archive -LiteralPath %1 -DestinationPath %2 -Force").arg(quoted(QDir::toNativeSeparators(m_archive)), quoted(QDir::toNativeSeparators(target)))};
    }
#endif
    startUnpacker(program,arguments,target,false);
}
void UpdateService::startUnpacker(const QString& program,const QStringList& arguments,const QString& target,bool setup) {
    auto* process = new QProcess(this); m_unpacker = process; process->setProcessChannelMode(QProcess::MergedChannels);
    const auto done = [this, process, target, setup](bool succeeded) {
        if (m_unpacker != process) return;
        m_unpacker = nullptr; process->deleteLater(); if (m_state != State::Unpacking) return;
        auto root = succeeded ? (setup ? target : stagedRoot(target, executableName())) : QString();
        if (!root.isEmpty()) {
            // The Windows side-by-side loader still rejects very long paths
            // to private DLL assemblies. Drop the ZIP's wrapper folder before
            // the start check. The payload remains inside the same transfer.
            if (root!=target) {
                const auto compact=m_transfer->filePath("p");
                if (!plainPath(root) || !plainPath(compact) || !QDir().rename(root,compact)) {
                    fail(trText("Impossible de préparer le dossier de vérification.")); return;
                }
                root=compact;
            }
            QFile::remove(m_archive);
            if (m_catalogued) validatePackage(root);
            else { m_staged=root; setState(State::Ready); }
            return;
        }
#ifdef Q_OS_WIN
        if (!setup && !m_fallbackTried) { m_fallbackTried = true; unpack(); return; }
#endif
        fail(trText("L'archive n'a pas pu être décompressée."));
    };
    connect(process, &QProcess::finished, this, [done](int code, QProcess::ExitStatus status) { done(code == 0 && status == QProcess::NormalExit); });
    connect(process, &QProcess::errorOccurred, this, [done](QProcess::ProcessError error) { if (error == QProcess::FailedToStart) done(false); });
    process->start(program, arguments);
}
void UpdateService::validatePackage(const QString& root) {
    // Decompression is not sufficient. Verify the catalogue, release identity,
    // entry point, runtime and uninstaller off the presentation thread.
    auto* job=new QFutureWatcher<QString>(this);
    const auto transfer=m_transfer;
    connect(job,&QFutureWatcher<QString>::finished,this,[this,job,transfer,root] {
        job->deleteLater();
        if (m_state!=State::Unpacking || m_transfer!=transfer) return;
        const auto error=job->result();
        if (!error.isEmpty()) {fail(error);return;}
        m_staged=root;
        setState(State::Ready);
    });
    job->setFuture(QtConcurrent::run([transfer,root,expected=m_info.version,key=appKey()]() -> QString {
        QString error;
        InstallPackage pack;
        if (!transfer || !containsPath(transfer->path(),root) || !inspectPackage(root,key,pack,error,true) ||
            versionOfTag(pack.version)!=expected)
            return error.isEmpty()?trText("La version reçue ne correspond pas à la version annoncée."):error;
        if (!install::probeStart(QDir(root).filePath(pack.program()),error)) return error;
        return {};
    }));
}
void UpdateService::cancel() {
    const bool checking=m_state==State::Checking;
    if (!busy()) return;
    if ((checking || m_state==State::Downloading) && m_reply) {
        auto* reply=m_reply.data(); m_reply=nullptr;
        reply->disconnect(this); reply->abort(); reply->deleteLater();
    }
    if (m_unpacker) {
        auto* process=m_unpacker; m_unpacker=nullptr;
        process->disconnect(this); process->kill(); process->waitForFinished(2000); process->deleteLater();
    }
    discardTransfer();
    m_received=0;
    setState(m_info.version.isNull()?State::Idle:State::Available);
}
bool UpdateService::install(QString& error) {
    if (m_state!=State::Ready || !m_transfer || !containsPath(m_transfer->path(),m_staged)) {
        error=trText("Aucune mise à jour n’est prête."); return false;
    }
    if (m_catalogued) {
        // Files could have changed since validation. Never replace unknown
        // files or a different edition in the same folder.
        InstallPackage incoming,live;
        if (!inspectPackage(m_staged,appKey(),incoming,error,true) || !inspectPackage(m_install,appKey(),live,error)) return false;
        if (versionOfTag(incoming.version)!=m_info.version || versionOfTag(live.version)!=m_current ||
            !newerVersion(m_info.version,m_current)) {
            error=trText("La version en place ou celle préparée a changé."); return false;
        }
    }
    if (!applyUpdate(m_staged,m_install,executableName(),error)) return false;
    discardTransfer(); m_info={}; setState(State::Idle); return true;
}
}
