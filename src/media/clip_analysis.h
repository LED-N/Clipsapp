#pragma once
#include <QImage>
#include <QList>
#include <QMap>
#include <QVector>
#include <QString>
#include <atomic>
#include <functional>
#include <optional>
namespace clipsapp {
struct ClipAnalysis {
    QVector<QImage> thumbnails;
    QList<QVector<float>> peaks;
    QString error;
    QList<int> streams;
    QMap<qint64,QImage> previews;
};
using PreviewProgress = std::function<void(const ClipAnalysis&)>;
QVector<QImage> timelineImages(const QString& path,const std::atomic_bool& stop,qint64 start,qint64 span,int count,const PreviewProgress& progress={});
ClipAnalysis analyzeAudio(const QString& path,const std::atomic_bool& stop,std::optional<QList<int>> audioStreams={},const PreviewProgress& progress={});
ClipAnalysis analyzeClip(const QString& path, const std::atomic_bool& stop, std::optional<QList<int>> audioStreams = std::nullopt, const PreviewProgress& progress={});
}
