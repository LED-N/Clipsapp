import QtQuick

Item {
    id: mixer
    readonly property int mic: {
        const match=ed.audio.findIndex(t=>t.name.toLowerCase().includes("mic"))
        return match<0?0:match
    }
    readonly property var voice: ed.audio[mic]
    Txt { visible: !ed.n; cy: 200*side.f; text: qsTr("Ce clip ne contient aucune piste audio."); tone: ink.sub; px: 16 }
    Flickable {
        id: list
        y: 105*side.f; height: 190*side.f; width: parent.width; contentHeight: ed.n*63*side.f
        clip: true; boundsBehavior: Flickable.StopAtBounds
        Repeater {
            model: ed.n
            delegate: Item {
                required property int index
                readonly property var track: ed.audio[index]||{}
                readonly property color tone: track.muted?ink.muted:ink.track(index)
                y: index*63*side.f; height: 63*side.f; width: list.width-(ed.n>3?12:0)
                Btn {
                    x: -7; cy: parent.height/2; width: 137; tone: parent.tone; alignLeft: true; inset: 8
                    icon: ed.sound(parent.index); variant: 3; text: parent.track.name||qsTr("Piste"); px: 16; tip: qsTr("Actions de la piste")
                    onClicked: ed.trackMenu(this,parent.index)
                }
                Btn { x: 126; cy: parent.height/2; variant: 3; icon: parent.track.muted?"muted":"speaker"; tone: parent.tone; tip: parent.track.muted?qsTr("Activer la piste"):qsTr("Couper la piste"); onClicked: ed.mute(parent.index) }
                SliderBar {
                    x: 176; cy: parent.height/2; width: parent.width-x-80; high: 200; tone: parent.tone
                    value: parent.track.muted?0:(parent.track.volume||0)
                    onMoved: n=>{
                        if (parent.track.muted && n) ed.mute(parent.index)
                        deck.setTrack(parent.index,"volume",n)
                    }
                    onReleased: deck.settle()
                }
                Txt {
                    x: parent.width-width-2; cy: parent.height/2; px: 16; weight: 600; mono: true; text: (parent.track.volume??0)+qsTr(" %"); tone: parent.tone
                    Hit {
                        tip: qsTr("Saisir le volume")
                        onClicked: {
                            const i=parent.parent.index
                            ui.openSheet("NumberPanel",{title:qsTr("Volume de la piste"),number:ed.audio[i].volume,low:0,high:200,units:"%",callback:n=>{ deck.setTrack(i,"volume",n); deck.settle() }})
                        }
                    }
                }
            }
        }
    }
    ScrollThumb { view: list }
    Hairline { y: 308*side.f; width: parent.width }
    Txt { cy: 347*side.f; text: mixer.voice?qsTr("Réduction du bruit · ")+mixer.voice.name:qsTr("Réduction du bruit"); weight: 600; width: parent.width-210 }
    Choice {
        x: parent.width-200; width: 200; cy: 347*side.f; options: [qsTr("Désactivée"),qsTr("Normale"),qsTr("Forte")]
        visible: !mixer.voice?.pending; enabled: !!mixer.voice && !mixer.voice?.clean
        current: mixer.voice?.clean?-1:(mixer.voice?.denoise||0); empty: qsTr("Déjà traitée")
        onPicked: i=>deck.setTrack(mixer.mic,"denoise",i)
    }
    Btn { x: parent.width-200; width: 200; cy: 347*side.f; visible: !!mixer.voice?.pending; text: qsTr("En cours · Annuler"); icon: "x"; onClicked: deck.setTrack(mixer.mic,"cancel",0) }
    Segment {
        cy: 410*side.f; width: parent.width; labels: [qsTr("Mixage unique"),qsTr("Pistes séparées")]; enabled: ed.n>1
        current: ed.cut.separate?1:0; onPicked: i=>deck.separate(i===1)
    }
    Txt { cy: 462*side.f; tone: ink.sub; width: parent.width; text: qsTr("Ces volumes s’appliquent à ce clip uniquement.") }
}
