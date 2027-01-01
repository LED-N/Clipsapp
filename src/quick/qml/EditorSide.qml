import QtQuick

Panel {
    id: side
    property int old: ed.tab
    readonly property real f: height/495
    readonly property real area: width-46
    Segment {
        id: tabs
        objectName: "editPanels"
        x: 23; cy: 45*side.f; width: side.area; height: 41
        labels: [qsTr("Extrait", "tab"),qsTr("Son"),qsTr("Cadrage"),qsTr("Signets")]; current: ed.tab<4?ed.tab:-1
        onPicked: i=>ed.tab=i
    }
    Hairline { x: 23; y: 87*side.f; width: side.area }
    Loader {
        id: sidePage
        x: 23; width: side.area; height: side.height
        sourceComponent: [excerpt,sound,frame,marks,details][ed.tab]
        onLoaded: {
            if (side.old!==ed.tab) {
                intro.from=ink.travel(side.old<ed.tab?17:-17)+23
                animate.restart()
                side.old=ed.tab
            }
        }
        ParallelAnimation {
            id: animate
            NumberAnimation { id: intro; target: sidePage; property: "x"; to: 23; duration: ink.ms(270); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
            NumberAnimation { target: sidePage; property: "opacity"; from: ink.animate?.065:1; to: 1; duration: ink.ms(270); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
        }
    }
    Component {
        id: excerpt
        Item {
            Txt { cy: 126*side.f; small: true; text: qsTr("Durée exportée") }
            Txt { id: length; cy: 166*side.f; px: 32; weight: 700; text: ed.seconds(deck.length) }
            Txt { x: Math.max(length.width+16,Math.min(154,parent.width*.31)); cy: 170*side.f; px: 15; weight: 500; tone: ink.sub; text: qsTr("sur ")+ed.seconds(deck.duration) }
            Badge { x: parent.width-width-10; cy: 161*side.f; text: deck.omit?qsTr("Passage retiré"):qsTr("Extrait conservé"); tone: ed.trim }
            Rectangle {
                y: 204*side.f; width: parent.width; height: 7; radius: 4; color: deck.omit?ink.accent:ink.border
                Rectangle {
                    x: parent.width*deck.begin/Math.max(1,deck.duration); width: Math.max(3,parent.width*(deck.end-deck.begin)/Math.max(1,deck.duration)); height: parent.height
                    color: ed.trim; radius: 4
                }
                Repeater {
                    model: ed.cut.cuts
                    Rectangle {
                        required property var modelData
                        x: parent.width*modelData.begin/Math.max(1,deck.duration); width: parent.width*(modelData.end-modelData.begin)/Math.max(1,deck.duration)
                        height: parent.height; radius: 3; color: ink.red
                    }
                }
            }
            Repeater {
                model: 2
                Item {
                    required property int index
                    y: (257+index*62)*side.f-22; height: 44; width: side.area
                    Txt { x: 8; cy: 21; text: parent.index?"]":"["; px: 21; weight: 700; tone: ink.accent }
                    Txt { x: 34; cy: 22; text: parent.index?qsTr("Fin"):qsTr("Début"); px: 16; weight: 600 }
                    Btn {
                        x: parent.width*.252; cy: 22; width: parent.width*.29; px: 17; mono: true
                        text: ed.tc(parent.index?deck.end:deck.begin)
                        tip: ink.tip(parent.index?qsTr("Aller à la fin de la sélection"):qsTr("Aller au début de la sélection"),"clock","Ctrl + T",qsTr("Le nombre après le point indique l’image dans la seconde. Clic droit pour saisir les deux bornes."))
                        MouseArea { anchors.fill: parent; acceptedButtons: Qt.RightButton; onClicked: { deck.pause(); ui.openSheet("CutPanel") } }
                        onClicked: ed.jump(parent.index?deck.end:deck.begin)
                    }
                    Btn {
                        x: parent.width*.573; cy: 22; width: parent.width-x; px: 14; icon: "locate"
                        text: qsTr("Définir ici    ")+(parent.index?"O":"I")
                        tip: ink.tip(parent.index?qsTr("Fixer la fin"):qsTr("Fixer le début"),"pick",parent.index?"O":"I")
                        onClicked: ed.locate(parent.index===1)
                    }
                }
            }
            Hairline { y: 361*side.f; width: parent.width }
            Segment {
                cy: 410*side.f; height: 41; width: parent.width; labels: [qsTr("Garder l’extrait"),qsTr("Retirer le passage")]
                tips: [qsTr("Garder le passage sélectionné"),ink.tip(qsTr("Retirer le passage"),"","",qsTr("Les deux séquences extérieures seront conservées."))]
                current: deck.omit?1:0; onPicked: i=>deck.setOmit(i===1)
            }
            Txt {
                cy: 462*side.f; tone: ink.sub; width: parent.width
                text: deck.omit?qsTr("Les deux parties extérieures seront réunies."):ed.cut.cuts.length?qsTr("Les coupes validées seront retirées de l’extrait."):qsTr("Seule la zone entre les poignées sera exportée.")
            }
        }
    }
    Component { id: sound; EditorSound {} }
    Component {
        id: frame
        Item {
            readonly property int amount: Math.round(100*ed.cut.width/Math.max(1,Math.min(ed.source.width,ed.source.height*ed.cut.width/Math.max(1,ed.cut.height))))
            Txt { cy: 124*side.f; small: true; text: qsTr("Format de l’image") }
            Segment {
                cy: 170*side.f; width: parent.width; labels: ["16:9","4:3","1:1","9:16"]; current: ed.aspect
                onPicked: i=>{ deck.settle(); ed.setScale(1,ed.aspects[i]); deck.settle() }
            }
            Txt { cy: 235*side.f; text: qsTr("Taille du cadre"); weight: 600; px: 16 }
            Txt { x: parent.width-width; cy: 235*side.f; text: parent.amount+qsTr(" %"); mono: true; px: 16; weight: 600; tone: ink.accent }
            SliderBar { cy: 277*side.f; width: parent.width; low: 10; high: 100; value: parent.amount; onMoved: n=>ed.setScale(n/100); onReleased: deck.settle() }
            Txt { cy: 323*side.f; text: qsTr("Déplacez le cadre directement dans l’image."); tone: ink.sub; width: parent.width-46 }
            Btn { objectName: "frameInDetail"; x: parent.width-43; cy: 323*side.f; icon: "expand"; tip: qsTr("Régler le cadrage au pixel près"); onClicked: ed.largeCrop=true }
            Btn { cy: 400*side.f; width: parent.width*.48; icon: "center"; text: qsTr("Recentrer"); onClicked: ed.adjust(Qt.rect((ed.source.width-ed.cut.width)/2,(ed.source.height-ed.cut.height)/2,ed.cut.width,ed.cut.height)) }
            Btn { x: parent.width*.51; cy: 400*side.f; width: parent.width-x; icon: "reset"; text: qsTr("Rétablir l’image"); onClicked: ed.adjust(Qt.rect(0,0,ed.source.width,ed.source.height)) }
            Txt { cy: 462*side.f; tone: ink.muted; text: qsTr("Le recadrage entraîne un réencodage de la vidéo."); width: parent.width }
        }
    }
    Component {
        id: marks
        Item {
            id: bookmark
            property int page: 0
            function reveal() {
                const index=deck.marks.findIndex(m=>m.time===ui.selectedMark)
                if (index>=0) page=Math.floor(index/5)
            }
            Component.onCompleted: reveal()
            Connections { target: ui; function onSelectedMarkChanged() { bookmark.reveal() } }
            readonly property int count: deck.marks.length
            readonly property int pages: Math.ceil(count/5)
            onCountChanged: page=Math.max(0,Math.min(page,pages-1))
            Txt { cy: 126*side.f; small: true; text: qsTr("Signets   ·   ")+bookmark.count }
            Btn { x: parent.width-244; cy: 126*side.f; icon: "expand"; tip: qsTr("Afficher les signets en grand"); onClicked: ui.detail=5 }
            Btn { x: parent.width-187; cy: 126*side.f; width: 187; icon: "plus"; variant: 1; text: qsTr("Ajouter ici"); onClicked: ed.pin() }
            Txt { cy: 224*side.f; visible: !bookmark.count; px: 16; tone: ink.sub; text: qsTr("Placez la tête de lecture puis appuyez sur B.") }
            Repeater {
                model: deck.marks.slice(bookmark.page*5,(bookmark.page+1)*5)
                Rectangle {
                    required property int index
                    required property var modelData
                    readonly property bool active: Math.abs(modelData.time-deck.position)<40
                    x: -6; y: (190+53*index)*side.f-height/2; width: side.area+12; height: 46
                    color: active?ink.tint:markHit.hover?ink.pan:"transparent"; radius: 10
                    Behavior on color { ColorAnimation { duration: ink.ms(114) } }
                    Txt { x: 13; cy: 23; px: 14; mono: true; weight: 600; tone: ink.accent; text: ed.tc(parent.modelData.time) }
                    Txt { x: 104; cy: 23; width: parent.width-205; text: parent.modelData.label||qsTr("Sans titre"); weight: 600; tone: parent.active?ink.accent:ink.text }
                    Item { width: parent.width-97; height: parent.height
                        Hit { id: markHit; tip: qsTr("Aller au signet"); onClicked: ui.selectMark(parent.parent.modelData.time) }
                    }
                    Btn { x: parent.width-94; cy: 23; icon: "edit"; variant: 3; glyphSize: 16; tip: qsTr("Renommer le signet"); onClicked: ed.pin(parent.modelData) }
                    Btn { x: parent.width-44; cy: 23; icon: "x"; variant: 3; glyphSize: 16; tip: qsTr("Retirer le signet"); onClicked: deck.removeMark(parent.modelData.time) }
                }
            }
            Item {
                y: 456*side.f-20; visible: bookmark.pages>1; height: 40; width: 150
                Btn { icon: "back"; variant: 3; tip: qsTr("Précédents"); available: bookmark.page>0; onClicked: --bookmark.page }
                Txt { anchors.centerIn: parent; mono: true; px: 14; tone: ink.sub; text: (bookmark.page+1)+" / "+bookmark.pages }
                Btn { x: 110; icon: "back"; angle: 180; variant: 3; tip: qsTr("Suivants"); available: bookmark.page<bookmark.pages-1; onClicked: ++bookmark.page }
            }
            Txt { x: parent.width-width; cy: 456*side.f; px: 14; tone: ink.muted; text: qsTr("B    Ajouter un signet") }
        }
    }
    Component {
        id: details
        Item {
            Txt { cy: 128*side.f; text: qsTr("Fichier d’origine"); px: 20; weight: 650 }
            Btn { x: parent.width-40; cy: 128*side.f; icon: "open"; variant: 3; tip: qsTr("Afficher dans le dossier"); onClicked: studio.reveal(deck.path) }
            Repeater {
                model: [[qsTr("Jeu"),ed.source.game||"—"],[qsTr("Fichier"),deck.path.split(/[\\/]/).pop()],
                    [qsTr("Image"),ed.source.width+" × "+ed.source.height+"   ·   "+ed.source.fps+qsTr(" i/s   ·   ")+ed.source.codec],
                    [qsTr("Durée"),ed.seconds(deck.duration)],[qsTr("Poids"),ed.source.size||"—"],[qsTr("Son"),ed.source.audio+qsTr(" piste")+(ed.source.audio===1?"":"s")]]
                Item {
                    required property int index
                    required property var modelData
                    y: (184+48*index)*side.f-17; width: side.area; height: 34
                    Txt { text: parent.modelData[0]; tone: ink.sub; cy: 17 }
                    Txt { text: parent.modelData[1]; x: 116; width: parent.width-x; cy: 17; horizontalAlignment: Text.AlignRight; px: 16; weight: 600
                        Hit { tip: parent.truncated?parent.text:""; keyboard: false; cursorShape: Qt.ArrowCursor }
                    }
                }
            }
            Txt { cy: 463*side.f; tone: ink.muted; text: qsTr("Les modifications laissent le fichier original intact."); width: parent.width }
        }
    }
}
