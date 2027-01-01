#include "web_share.h"
#include "studio.h"
#include "core/i18n.h"
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QHttpMultiPart>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSslSocket>

namespace clipsapp::quick {
namespace {
constexpr qint64 maxReply=65536;
}
WebShare::WebShare(bool isolated):m_isolated(isolated) {}
WebShare::~WebShare() {
    if (m_reply) {
        disconnect(m_reply,nullptr,this,nullptr);
        m_reply->abort();
    }
    delete m_network.data();
    if (m_encoder) disconnect(m_encoder.get(),nullptr,this,nullptr);
}
void WebShare::useTestServer(quint16 port) {
    if (m_isolated && !busy()) m_localPort=port;
}
bool WebShare::uses(const QString& path) const {
    return busy() && samePath(path,m_source);
}
QString WebShare::playerPage(const QByteArray& response,qint64 expected) {
    if (response.size()>maxReply || expected<=0) return {};
    const auto json=QJsonDocument::fromJson(response).object();
    const auto data=json.value("data").toObject();
    const auto code=data.value("code").toString();
    // Gofile's downloadPage points at a folder. Its file code instead
    // opens the browser player. Never return a raw/direct download URL,
    // a guest token or any arbitrary URL supplied in the response.
    static const QRegularExpression valid(QStringLiteral(R"(\A[A-Za-z0-9]{8}\z)"));
    if (json.value("status").toString()!="ok" || data.value("type").toString()!="file" ||
        data.value("mimetype").toString()!="video/mp4" || data.value("size").toInteger(-1)!=expected ||
        data.value("parentFolderCode").toString()==code || !valid.match(code).hasMatch()) return {};
    return "https://gofile.io/d/"+code;
}
QString WebShare::catboxLink(const QByteArray& response) {
    // The guest API returns a single public URL in plain text.
    if (response.size()>maxReply) return {};
    static const QRegularExpression allowed(QStringLiteral(R"(\Ahttps://files\.catbox\.moe/[a-zA-Z0-9_-]{1,64}\.mp4\z)"));
    const QString link=QString::fromLatin1(response.trimmed());
    return allowed.match(link).hasMatch()?link:QString();
}
void WebShare::reset() {
    if (busy()) return;
    m_link.clear(); m_size.clear(); m_problem.clear(); m_source.clear();
    m_phase="idle"; m_progress=0; m_abort=false; m_tooLarge=false;
    emit changed();
}
bool WebShare::copyLink() const {
    if (m_phase!="ready" || m_link.isEmpty() || m_isolated) return false;
    auto* clipboard=QGuiApplication::clipboard();
    if (!clipboard) return false;
    clipboard->setText(m_link);
    return clipboard->text()==m_link;
}
void WebShare::complete(const QString& state,const QString& error) {
    const bool live=busy();
    m_reply.clear();
    if (m_network) { m_network->deleteLater(); m_network.clear(); }
    m_directory.reset();
    m_source.clear();
    m_phase=m_abort?"cancelled":state;
    m_problem=m_abort?QString():error;
    if (m_phase!="ready") m_link.clear();
    m_progress=m_phase=="ready"?100:0;
    emit changed();
    if (live) emit busyChanged();
}
void WebShare::updateProgress(int percent) {
    if (percent==m_progress || m_abort) return;
    m_progress=percent; emit changed();
}
void WebShare::start(const ClipInfo& info,ClipEdit edit,bool sound,Host host,bool fitCatbox) {
    if (busy() || m_phase=="ready" || (fitCatbox && host!=Host::Catbox)) return;
    reset();
    m_host=host;
    if (m_isolated && !m_localPort) {
        complete("failed",trText("L’envoi en ligne est désactivé dans cette session de test.")); return;
    }
    if (!m_isolated && !QSslSocket::supportsSsl()) {
        complete("failed",trText("La connexion sécurisée à l’hébergeur est indisponible.")); return;
    }
    m_directory=std::make_unique<QTemporaryDir>(QDir::temp().filePath("Clipsapp-web-XXXXXX"));
    if (!m_directory->isValid()) { complete("failed",trText("Impossible de créer la copie temporaire sur ce PC.")); return; }
    if (!m_encoder) {
        m_encoder=std::make_unique<ClipExporter>();
        connect(m_encoder.get(),&ClipExporter::progress,this,&WebShare::updateProgress);
        connect(m_encoder.get(),&ClipExporter::cancelled,this,[this]{complete("cancelled");});
        connect(m_encoder.get(),&ClipExporter::failed,this,[this] {
            complete("failed",trText("Préparation MP4 impossible. Vérifiez le clip et l’espace libre sur votre PC."));
        });
        connect(m_encoder.get(),&ClipExporter::completed,this,&WebShare::transfer);
    }
    m_source=info.path;
    m_phase="export";
    emit changed(); emit busyChanged();
    // Produce a seekable MP4 containing the selected range and one mix,
    // without the original filename, track names, metadata or muted stems.
    edit.separateTracks=false;
    for (auto& track:edit.tracks) {
        if (!sound) track.muted=true;
        track.name="Audio";
    }
    ClipExportOptions opts;
    // The user explicitly requested a capped copy. Re-use the original edit,
    // with its crop, cuts and audio mix, never re-encode a failed temporary file.
    opts.highQuality=!fitCatbox;
    opts.publicCopy=true;
    opts.maxBytes=fitCatbox?catboxLimit():0;
    opts.tryCopyVideo=!fitCatbox && info.browserAvc;
    if (fitCatbox && !planSizedExport(info,edit,QFileInfo(info.path).size(),opts).feasible) {
        complete("failed",trText("Ce clip est trop long pour tenir dans 200 Mo. Raccourcissez-le dans l’éditeur ou choisissez GoFile."));
        return;
    }
    QString error;
    if (!m_encoder->start(info,edit,m_directory->filePath("clip.mp4"),error,qualityEncoders("h264"),opts))
        complete("failed",error);
}
void WebShare::cancel() {
    if (!busy() || m_abort) return;
    m_abort=true;
    if (m_reply) m_reply->abort();
    else if (m_encoder && m_encoder->running()) m_encoder->cancel();
    else complete("cancelled");
}
void WebShare::transfer(const QString& path) {
    if (m_abort) { complete("cancelled"); return; }
    const QFileInfo target(path);
    if (!m_directory || path!=m_directory->filePath("clip.mp4") || !target.isFile() || target.isSymLink() || !target.size()) {
        complete("failed",trText("La copie MP4 préparée est introuvable.")); return;
    }
    const bool catbox=m_host==Host::Catbox;
    const auto route=catbox?QStringLiteral("/user/api.php"):QStringLiteral("/uploadfile");
    const auto server=m_isolated ? QString("http://127.0.0.1:%1").arg(m_localPort)
                                : catbox?QStringLiteral("https://catbox.moe"):QStringLiteral("https://upload.gofile.io");
    const QUrl endpoint(server+route);
    QNetworkRequest request(endpoint);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute,QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute,QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute,QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute,false);
    request.setTransferTimeout(60000);
    request.setRawHeader("Accept",catbox?"text/plain":"application/json");
    request.setRawHeader("User-Agent","Clipsapp/1.0");
    auto* parts=new QHttpMultiPart(QHttpMultiPart::FormDataType);
    auto* file=new QFile(path,parts);
    if (!file->open(QIODevice::ReadOnly)) {
        delete parts; complete("failed",trText("Impossible de lire la copie locale.")); return;
    }
    const qint64 bytes=file->size();
    // Check the actual final export, accounting for trimming, audio and encoding.
    // In particular, do this before creating any network manager or posting a byte.
    m_size=formatBytes(bytes);
    if (!accepts(m_host,bytes)) {
        delete parts;
        m_tooLarge=catbox && bytes>catboxLimit();
        complete("failed",m_tooLarge?trText("La copie dépasse 200 Mo. Compressez-la ou choisissez GoFile. Aucun envoi effectué.")
                                    :trText("La copie MP4 préparée est introuvable."));
        return;
    }
    if (catbox) {
        QHttpPart operation;
        operation.setHeader(QNetworkRequest::ContentDispositionHeader,QStringLiteral("form-data; name=\"reqtype\""));
        operation.setBody("fileupload");
        parts->append(operation);
    }
    QHttpPart part;
    part.setHeader(QNetworkRequest::ContentTypeHeader,"video/mp4");
    part.setHeader(QNetworkRequest::ContentDispositionHeader,catbox?
        QStringLiteral("form-data; name=\"fileToUpload\"; filename=\"clip.mp4\""):
        QStringLiteral("form-data; name=\"file\"; filename=\"clip.mp4\""));
    part.setBodyDevice(file); // stream the file, never allocate a QByteArray the size of the clip
    parts->append(part);
    m_phase="upload"; m_progress=0;
    m_network=new QNetworkAccessManager(this);
    m_reply=m_network->post(request,parts);
    parts->setParent(m_reply);
    m_reply->setReadBufferSize(maxReply+1);
    connect(m_reply,&QNetworkReply::uploadProgress,this,[this](qint64 sent,qint64 total) {
        if (total>0) updateProgress(int(qBound(0LL,100*sent/total,100LL)));
    });
    connect(m_reply,&QNetworkReply::readyRead,this,[this] {
        if (m_reply->bytesAvailable()>maxReply) m_reply->abort();
    });
    connect(m_reply,&QNetworkReply::finished,this,[this,file,bytes,catbox] {
        file->close();
        auto* reply=m_reply.data();
        const int status=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto failure=reply->error();
        if (m_abort) { complete("cancelled"); return; }
        if (status<200 || status>=300 || failure!=QNetworkReply::NoError) {
            complete("failed",status==429 ? trText("L’hébergeur reçoit trop de demandes. Réessayez plus tard.") :
                status==413 ? trText("L’hébergeur refuse cette taille. Raccourcissez le clip dans l’éditeur avant de réessayer.") :
                trText("Envoi interrompu. Vérifiez votre connexion ou réessayez plus tard.")); return;
        }
        const auto response=reply->read(maxReply+1);
        m_link=catbox?catboxLink(response):playerPage(response,bytes);
        if (m_link.isEmpty()) {
            complete("failed",trText("L’hébergeur n’a pas confirmé le lien. Une copie peut déjà être en ligne.")); return;
        }
        complete("ready");
    });
    emit changed();
}
}
