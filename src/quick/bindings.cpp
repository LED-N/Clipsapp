#include "preferences.h"
#include "core/i18n.h"
#include "platform/global_hotkey.h"
#include <QFileInfo>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QKeySequence>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace clipsapp::quick {
void Preferences::route(int row,int track) {
    auto& p=active();
    if (row<0 || row>=p.sources.size() || track<0 || track>=p.tracks.size()) return;
    if (p.sources[row].trackId==p.tracks[track].id) return;
    p.sources[row].trackId=p.tracks[track].id;
    emit changed();
}
void Preferences::enableSource(int row,bool enabled) {
    auto& p=active();
    if (row<0 || row>=p.sources.size()) return;
    if (enabled && p.sources[row].kind!=SourceKind::ApplicationMix && p.sources[row].targetId.isEmpty()) {
        emit message(trText("Source à configurer"),trText("Choisissez d’abord une application dans Modifier."),true); return;
    }
    const auto previous=p.sources[row].enabled;
    p.sources[row].enabled=enabled;
    const auto errors=m_config.validationErrors();
    if (!errors.isEmpty()) { p.sources[row].enabled=previous; emit message(trText("Source indisponible"),errors.first(),true); return; }
    emit changed();
}
bool Preferences::saveSource(int row,const QVariantMap& value) {
    auto& p=active();
    if (row>=p.sources.size()) return false;
    auto previous=p.sources;
    AudioSource source=row>=0?p.sources.at(row):AudioSource{};
    if (source.id.isEmpty()) source.id=newId();
    source.name=value["name"].toString().trimmed().left(64);
    if (source.name.isEmpty()) { emit message(trText("Nom de la source"),trText("Donnez un nom à la source."),true); return false; }
    const auto type=value["kind"].toString();
    source.kind=type=="applicationMix"?SourceKind::ApplicationMix:type=="application"?SourceKind::Application:
                type=="output"?SourceKind::Output:SourceKind::Microphone;
    source.enabled=value.value("enabled",true).toBool();
    source.excludeFromMix.reset();
    if (source.kind==SourceKind::Application) {
        const int mode=value.value("mixPolicy",-1).toInt();
        if (mode==0 || mode==1) source.excludeFromMix=(mode==1);
    }
    source.targetId=value["targetId"].toString();
    source.targetLabel=value["targetLabel"].toString();
    if (source.kind==SourceKind::ApplicationMix) {
        source.targetId="@applications"; source.targetLabel=trText("Toutes les applications sauf exclusions");
        source.excludedApplications=value["excludedApplications"].toStringList();
        source.excludeSeparateApplications=value.value("excludeSeparateApplications",true).toBool();
    } else if (source.targetId.isEmpty() && source.enabled) {
        emit message(trText("Source incomplète"),trText("Choisissez une application ou un périphérique."),true); return false;
    }
    source.trackId=value["trackId"].toString();
    if (source.trackId.isEmpty()) {
        const AudioTrack lane{newId(),source.name};
        p.tracks.append(lane); source.trackId=lane.id;
    }
    if (row>=0) p.sources.replace(row,source); else p.sources.append(source);
    const auto errors=m_config.validationErrors();
    if (!errors.isEmpty()) {
        p.sources=previous;
        if (value["trackId"].toString().isEmpty()) p.tracks.removeLast();
        emit message(trText("Source invalide"),errors.first(),true); return false;
    }
    emit changed();
    return true;
}
void Preferences::removeSource(int row) {
    if (row<0 || row>=active().sources.size()) return;
    active().sources.removeAt(row);
    emit changed();
}
bool Preferences::track(int row,const QString& name) {
    auto& p=active();
    const auto label=name.trimmed().left(56);
    if (row>=p.tracks.size() || label.isEmpty()) return false;
    for (int i=0;i<p.tracks.size();++i) if (i!=row && mixKey(p.tracks[i].name)==mixKey(label)) {
        emit message(trText("Piste existante"),trText("Choisissez un nom différent."),true); return false;
    }
    if (row<0) p.tracks.append({newId(),label});
    else {
        const auto key=mixKey(p.tracks[row].name);
        if (m_config.defaultMix.contains(key)) m_config.defaultMix[mixKey(label)]=m_config.defaultMix[key];
        p.tracks[row].name=label;
    }
    emit changed();
    return true;
}
void Preferences::removeTrack(int row) {
    auto& p=active();
    if (row<0 || row>=p.tracks.size()) return;
    for (const auto& source:std::as_const(p.sources)) if (source.trackId==p.tracks[row].id) {
        emit message(trText("Piste utilisée"),trText("Réaffectez les sources de cette piste avant de la retirer."),true); return;
    }
    p.tracks.removeAt(row); emit changed();
}
void Preferences::mix(int row,int volume) {
    const auto& tracks=active().tracks;
    if (row<0 || row>=tracks.size()) return;
    const auto key=mixKey(tracks[row].name);
    m_config.defaultMix[key]=std::clamp(volume,0,200)/100.;
    emit changed();
}
void Preferences::exclusions(bool exclude) {
    for (auto& source:active().sources) if (source.kind==SourceKind::ApplicationMix) source.excludeSeparateApplications=exclude;
    emit changed();
}
void Preferences::forgetMix(const QString& game) {
    if (game.isEmpty()) { m_config.defaultMix.clear(); m_config.mixHistory.clear(); m_config.mixDeclined.clear(); }
    else { m_config.gameMixes.remove(game); m_config.gameMixHistory.remove(game); m_config.gameMixDeclined.remove(game); }
    emit changed();
}
int Preferences::shortcutKey(int key,quint32 scanCode) const {
    // On AZERTY, the unshifted key on the number row can be '&', 'é', etc.
    // Normalize only command keys. Fields continue to receive the original text
    // and the numeric keypad retains its distinct Windows bindings.
#ifdef Q_OS_WIN
    if (scanCode) {
        const auto vk=MapVirtualKeyW(scanCode,MAPVK_VSC_TO_VK_EX);
        if (vk>='0' && vk<='9') return int(vk);
    } else if (key>=0x20 && key<=0xff && !(key>='0' && key<='9')) {
        // Some virtual keyboards supply only a symbol and no scan code.
        const auto value=VkKeyScanW(QChar(key).toLower().unicode());
        const int vk=value&255;
        if (vk>='0' && vk<='9' && !(value&0x0600)) return vk;
    }
#else
    Q_UNUSED(scanCode);
#endif
    return key;
}
QString Preferences::keyName(int key,int modifiers) const {
    if (key==Qt::Key_Shift || key==Qt::Key_Control || key==Qt::Key_Alt || key==Qt::Key_Meta || key==Qt::Key_AltGr || key==Qt::Key_unknown) return {};
    const auto combo=QKeyCombination(Qt::KeyboardModifiers::fromInt(modifiers),Qt::Key(key));
    if (!windowsVirtualKey(combo)) return {};
    return QKeySequence(combo).toString(QKeySequence::PortableText);
}
bool Preferences::bind(int action,const QString& input) {
    if (action<0 || action>=5) return false;
    QString* entries[]={&active().replay.hotkey,&m_config.recordHotkey,&m_config.bookmarkHotkey,&m_config.screenshotHotkey,&m_config.regionHotkey};
    const auto value=QKeySequence::fromString(input,QKeySequence::PortableText);
    if (!input.isEmpty() && (value.count()!=1 || !windowsVirtualKey(value[0]))) {
        emit message(trText("Raccourci invalide"),trText("Choisissez une touche reconnue par Windows."),true); return false;
    }
    auto& key=*entries[action];
    const auto old=key;
    key=value.toString(QKeySequence::PortableText);
    const auto errors=m_config.validationErrors();
    if (!errors.isEmpty()) { key=old; emit message(trText("Raccourci indisponible"),errors.first(),true); return false; }
    emit changed();
    return true;
}
QVariantMap Preferences::pad() const {
    const auto online=m_pad.devices();
    const auto saved=m_config.padBindings.keys();
    QVariantList devices;
    QStringList known;
    const QStringList models={"ps","ds4","xbox","steam"};
    const QStringList names={"DualSense","DualShock 4","Xbox","Steam Controller"};
    for (int i=0;i<models.size();++i) {
        const auto& model=models.at(i);
        QStringList ids;
        for (const auto& id:online+saved)
            if (id.startsWith(model+":") && !ids.contains(id)) ids.append(id);
        ids.sort();
        if (ids.isEmpty()) ids.append(model); // prepare shortcuts before connecting
        for (int n=0;n<ids.size();++n) {
            const auto& id=ids.at(n);
            auto name=names.at(i);
            if (model=="xbox" && id!=model) name+=" "+id.section(':',1);
            else if (ids.size()>1) name+=" "+QString::number(n+1);
            const auto keys=m_config.padButtons(id);
            devices.append(QVariantMap{{"id",id},{"name",name},{"model",model},{"online",online.contains(id)},
                                      {"allowed",PadButtons::supported(model)},{"replay",keys.replay},{"screenshot",keys.screenshot}});
            known.append(id);
        }
    }
    auto current=m_selectedPad;
    if (!known.contains(current)) current=m_pad.activeId();
    if (!known.contains(current)) current=m_config.preferredPad;
    if (!known.contains(current)) {
        const bool steam=(m_config.replayButtons|m_config.screenshotButtons)&PadButtons::steamMask;
        current=steam ? known.last() : known.first();
    }
    auto selected=devices.at(known.indexOf(current)).toMap();
    selected.insert("devices",devices);
    selected.insert("count",online.size());
    selected.insert("active",m_pad.activeId());
    selected.insert("steam",m_pad.steamConnected());
    selected.insert("sony",m_pad.showingSony());
    return selected;
}
QVariantList Preferences::padLayout(const QString& model) const {
    if (!QStringList{"xbox","ps","ds4","steam"}.contains(model)) return {};
    QFile file(":/pad05/"+model+".json");
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(file.readAll()).array().toVariantList();
}
void Preferences::learn(bool enabled) { m_wantsLearn=enabled; updatePad(); }
QString Preferences::describe(int mask,bool sony) const { return Gamepad::describe(mask,sony); }
void Preferences::selectPad(const QString& id) {
    if (!PadButtons::validId(id)) return;
    m_selectedPad=id;
    emit padChanged();
}
bool Preferences::bindPads(const QVariantMap& changes,const QString& id) {
    if (!PadButtons::validId(id)) return false;
    // Validate every pending controller as one transaction. This also allows
    // swapping replay and screenshot without an intermediate conflict.
    auto next=m_config;
    for (auto it=changes.cbegin();it!=changes.cend();++it) {
        const auto pair=it.value().toMap();
        bool okReplay=false,okScreenshot=false;
        PadButtons buttons{pair.value("replay").toInt(&okReplay),pair.value("screenshot").toInt(&okScreenshot)};
        if (!okReplay || !okScreenshot || !PadButtons::validId(it.key())) return false;
        next.padBindings.insert(it.key(),buttons);
    }
    const auto errors=next.validationErrors();
    if (!errors.isEmpty()) { emit message(trText("Combinaison non disponible"),errors.first(),true); return false; }
    learn(false);
    m_selectedPad=id;
    if (changes.isEmpty()) { emit padChanged(); return true; }
    m_config.padBindings=next.padBindings;
    m_config.preferredPad=m_config.padBindings.contains(id)?id:changes.firstKey();
    emit changed();
    return true;
}
bool Preferences::bindPad(bool screenshot,int mask) {
    const auto id=pad().value("id").toString();
    auto buttons=m_config.padButtons(id);
    (screenshot?buttons.screenshot:buttons.replay)=mask;
    return bindPads({{id,QVariantMap{{"replay",buttons.replay},{"screenshot",buttons.screenshot}}}},id);
}
void Preferences::retryKey() { emit retryRequested(); }
}
