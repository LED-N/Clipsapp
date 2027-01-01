import QtQuick

Rectangle {
    id: rail
    width: 90
    readonly property int active: ui.page===26?4:ui.page===2||ui.page===4?1:ui.page===5||ui.page===11?2:ui.page===6||ui.page===13||ui.page===20?3:0
    readonly property var offsets: [104,195,286,height-175,height-74]
    gradient: Gradient {
        GradientStop { position: 0; color: ink.mix(ink.bg,ink.accent,.057) }
        GradientStop { position: .47; color: ink.mix(ink.bg,"#000000",.21) }
        GradientStop { position: 1; color: ink.mix(ink.bg,"#000000",.17) }
    }
    Hairline { x: 89; height: parent.height }
    Item {
        id: brand
        objectName: "brand"
        x: 21; y: 11; width: 48; height: 48
        property int clicks: 0
        property real burst: 0
        property bool celebrating: false
        function tap() {
            if (celebrating) return
            if (ui.page!==0) { clicks=0; ui.go(0); return }
            if (ui.modal || ui.menuOpen) return
            recovery.restart()
            ++clicks
            if (clicks===1) return
            if (clicks<7) {
                if (ink.travel(1)) {
                    turn.stop()
                    turn.to=Math.ceil((logo.angle+78)/90)*90
                    turn.restart()
                }
                return
            }
            recovery.stop(); clicks=0; celebrating=true
            turn.stop()
            if (ink.travel(1)) {
                turn.to=Math.ceil((logo.angle+360)/360)*360
                turn.restart()
            }
            studio.logoReward()
            if (ink.animate) pop.restart()
            cooldown.restart()
        }
        Timer {
            id: recovery; interval: 510
            onTriggered: {
                brand.clicks=0
                if (logo.angle%360) { turn.stop(); turn.to=Math.ceil(logo.angle/360)*360; turn.restart() }
            }
        }
        Timer {
            id: cooldown; interval: 1280
            onTriggered: { brand.celebrating=false; logo.angle=0; brand.burst=0 }
        }
        NumberAnimation {
            id: turn; target: logo; property: "angle"
            duration: ink.ms(brand.celebrating?555:275); easing.type: Easing.OutCubic
            onFinished: if (!brand.celebrating && !brand.clicks) logo.angle=0
        }
        NumberAnimation {
            id: pop; target: brand; property: "burst"
            from: 0; to: 1; duration: ink.ms(765); easing.type: Easing.OutQuad
        }
        Rectangle {
            anchors.centerIn: parent
            width: 40+ink.travel(36)*brand.burst; height: width; radius: width/2
            color: "transparent"; border.color: ink.accent; border.width: 2
            visible: pop.running; opacity: 1-brand.burst
        }
        Repeater {
            model: pop.running && ink.travel(1)?8:0
            delegate: Rectangle {
                required property int index
                readonly property real distance: 19+brand.burst*(index%2?18:13)
                x: 24-width/2+Math.cos(index*Math.PI/4)*distance
                y: 24-height/2+Math.sin(index*Math.PI/4)*distance
                rotation: index*45
                width: 8; height: 3; radius: 1.5
                color: index%2?ink.text:ink.accent
                opacity: Math.sin(brand.burst*Math.PI)
            }
        }
        Glyph {
            id: logo
            name: "logo"; cx: 24; cy: 24; d: 40; tone: ink.accent
            scale: pop.running?1+ink.travel(.22)*Math.sin(brand.burst*2*Math.PI)*(1-brand.burst):1
        }
        Hit { objectName: "logo-hit"; tip: qsTr("Bibliothèque"); onClicked: mouse=>mouse?brand.tap():ui.go(0) }
    }
    SlidingFill {
        x: 8; width: 74; height: rail.active===4?63:72; radius: 17
        target: rail.offsets[rail.active]
        duration: 393
    }
    Repeater {
        model: ["Clips",qsTr("Captures"),qsTr("Compresser"),qsTr("Réglages"),qsTr("Journal")]
        delegate: Item {
            id: tab
            required property int index
            required property string modelData
            objectName: "nav-"+index
            property bool selected: rail.active===index
            readonly property bool progress: !!work.mode && index===(work.mode==="local"?0:2)
            readonly property int destination: [0,2,5,6,26][index]
            x: 8; y: rail.offsets[index]; width: 74; height: index===4?63:72
            Rectangle {
                anchors.fill: parent; radius: 17; color: ink.text
                opacity: tap.pressed?.075:tap.hover?.04:0
                Behavior on opacity { NumberAnimation { duration: ink.ms(135) } }
            }
            Glyph {
                cx: 37; cy: 26; d: 23
                name: ["clips","image","compress","settings",""][tab.index]
                tone: tab.selected?ink.accent:tap.hover?ink.text:ink.sub
                scale: tap.pressed?.91:tap.hover?1+ink.travel(.055):1
                Behavior on scale { NumberAnimation { duration: ink.ms(165); easing.type: Easing.OutCubic } }
            }
            Txt {
                visible: tab.index===4; cy: 22; width: parent.width; horizontalAlignment: Text.AlignHCenter
                text: "v"+studio.version; px: 14; weight: 600; tone: tab.selected?ink.accent:ink.text
            }
            Txt {
                cy: tab.index===4?45:52; width: parent.width; horizontalAlignment: Text.AlignHCenter
                text: tab.modelData; px: 12; weight: 600
                tone: tab.selected ? ink.accent : tap.hover ? ink.text : tab.index===4 ? ink.muted : ink.sub
            }
            Rectangle {
                visible: tab.progress; x: 10; width: 54; height: 3; y: 65; radius: 2; color: ink.line
                Rectangle { width: work.running?Math.max(3,54*work.activity.percent/100):54; height: 3; radius: 2; color: ink.accent
                    Behavior on width { NumberAnimation { duration: ink.ms(185); easing.type: Easing.OutCubic } }
                }
            }
            Hit {
                id: tap
                tip: tab.progress?ink.tip(work.running?qsTr("En cours · ")+work.activity.percent+qsTr(" %"):qsTr("Voir le résultat"),work.mode==="local"?"clips":"compress"):tab.index===4?qsTr("Journal des versions"):ink.tip(tab.modelData,"","Ctrl + "+(tab.index+1))
                readonly property bool job: tab.progress && (work.mode==="share" || (work.mode==="local" && ui.page===0))
                onPressed: if (!job) ui.preparePage(tab.destination)
                onReleased: ui.endPress()
                onCanceled: ui.endPress()
                onClicked: job?ui.openSheet("JobPanel"):ui.go(tab.destination)
            }
        }
    }
    Hairline { x: 18; y: parent.height-83; width: 54 }
}
