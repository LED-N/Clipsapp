#pragma once
#include <QList>
#include <QStringList>
#include <QUrl>

class QWindow;
namespace clipsapp {
QList<QUrl> existingFileUrls(const QStringList& paths);
// Offer real files with copy semantics. The recipient can never request a move.
bool startWindowDrag(QWindow* source, const QList<QUrl>& urls, bool discord=false);
}
