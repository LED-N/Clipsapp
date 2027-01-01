#include "i18n.h"
#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <atomic>

namespace clipsapp {
namespace {
std::atomic_bool enabled{false};
using Strings=QHash<QString,QString>;
Strings read(const QString& name) {
    QFile file(":/i18n/"+name+".en.json");
    if (!file.open(QIODevice::ReadOnly)) qFatal("Missing translation file: %s",qPrintable(name));
    const auto json=QJsonDocument::fromJson(file.readAll());
    if (!json.isObject()) qFatal("Invalid translations: %s",qPrintable(name));
    const auto items=json.object();
    Strings strings;
    strings.reserve(items.size());
    for (auto it=items.begin();it!=items.end();++it) strings.insert(it.key(),it.value().toString());
    return strings;
}
QString lookup(const QString& text,bool qml) {
    // All maps are read-only after initialization, including access from capture and export workers.
    static const Strings shell=read("shell");
    if (qml) {
        static const Strings ui=read("qml");
        const auto it=ui.constFind(text);
        if (it!=ui.cend()) return *it;
    } else {
        static const Strings native=read("native");
        const auto it=native.constFind(text);
        if (it!=native.cend()) return *it;
    }
    return shell.value(text);
}
}
bool englishUi() { return enabled.load(std::memory_order_relaxed); }
QString trText(const char* source) { return trText(QString::fromUtf8(source)); }
QString trText(const QString& source) {
    if (!englishUi() || source.isEmpty()) return source;
    const auto value=lookup(source,false);
    return value.isNull()?source:value;
}
UiLanguage& UiLanguage::instance() {
    static UiLanguage lang;
    return lang;
}
void UiLanguage::select(bool english) {
    if (englishUi()==english) return;
    enabled.store(english,std::memory_order_relaxed);
    if (english) QCoreApplication::installTranslator(this);
    else QCoreApplication::removeTranslator(this);
    emit changed();
}
QString UiLanguage::translate(const char*,const char* source,const char* comment,int) const {
    if (!englishUi() || !source) return {};
    QString key=QString::fromUtf8(source);
    if (comment && *comment) {
        const auto specific=lookup(key+"|"+QString::fromUtf8(comment),true);
        if (!specific.isNull()) return specific;
    }
    return lookup(key,true);
}
}
