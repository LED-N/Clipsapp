import QtQuick

Item {
    id: cell
    required property var media
    property bool grid
    property bool photos
    readonly property var info: media ? media.details : ({})
    readonly property bool chosen: !!media && media.selected
    readonly property real u: width/1188
    readonly property real photoWidth: grid?width:Math.min(82,82*u)
    readonly property real photoHeight: grid?height-54:Math.round(photoWidth*.5625)
    objectName: "media-"+(info.name||"")
    signal picked(var mouse,bool check)
    signal opened(var preview)
    signal menu(var owner,point pos)
    Rectangle {
        visible: !cell.grid
        x: -4; y: 2; width: parent.width+4; height: parent.height-4; radius: 11
        color: cell.chosen ? ink.tint : tap.containsMouse?ink.alpha(ink.text,.038):"transparent"
        Behavior on color { ColorAnimation { duration: ink.ms(115) } }
    }
    Hairline { visible: !cell.grid && !cell.chosen; y: 67; width: parent.width }
    Preview {
        id: thumbnail
        x: cell.grid?0:45*cell.u
        y: cell.grid?0:(cell.height-height)/2
        width: cell.photoWidth; height: cell.photoHeight; radius: cell.grid?12:7
        media: cell.media
        zoom: tap.containsMouse?1+ink.travel(.017):1
        Behavior on zoom { NumberAnimation { duration: ink.ms(172); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve } }
        Skim { pointerArea: tap; info: cell.photos?null:cell.info; corner: thumbnail.radius }
        Rectangle {
            visible: cell.grid
            anchors.fill: parent; anchors.margins: cell.chosen?-4:0
            radius: cell.chosen?16:12
            color: "transparent"; border.width: cell.chosen?2:1
            border.color: cell.chosen?ink.accent:"#17ffffff"
        }
        Rectangle {
            visible: cell.grid && !cell.photos && !!cell.info.clock
            width: clock.width+16; height: 23; radius: 7; x: parent.width-width-8; y: parent.height-height-7
            color: "#e6101018"
            Txt { id: clock; anchors.centerIn: parent; mono: true; text: cell.info.clock||""; weight: 600; px: 14; tone: "white" }
        }
        Rectangle {
            visible: cell.grid && !!cell.info.locked
            x: parent.width-37; y: 9; width: 27; height: 27; radius: 8; color: "#d60a0a13"
            Glyph { anchors.centerIn: parent; name: "lock"; d: 15; tone: ink.accent }
        }
    }
    Txt {
        id: label
        x: cell.grid?0:149*cell.u; cy: cell.grid?cell.photoHeight+(cell.photos?24:21):34
        text: cell.info.name||""; weight: 600; px: cell.photos?17:16; tone: cell.chosen?ink.accent:ink.text
        width: cell.grid?cell.width-31:175*cell.u-(cell.info.locked?22:0)
    }
    // Reserve the timestamp even if the game itself has a very long name.
    Item {
        visible: cell.grid
        y: cell.photoHeight+(cell.photos?47:44)
        width: cell.width
        Txt {
            id: gameLabel
            cy: 0; px: 14; tone: ink.sub
            text: cell.info.game||""
            width: Math.min(implicitWidth,Math.max(0,parent.width-stamp.implicitWidth))
        }
        Txt {
            id: stamp
            x: gameLabel.width; cy: 0; px: 14; tone: ink.sub
            text: "  ·  "+(!cell.photos && cell.info.cardDate?cell.info.cardDate+"   ":"")+(cell.info.time||"")
        }
    }
    Loader {
        active: !cell.grid
        anchors.fill: parent
        sourceComponent: Item {
            Glyph { visible: !!cell.info.locked; name: "lock"; tone: ink.accent; d: 16; cx: 325*cell.u; cy: 34 }
            GameBadge { name: cell.info.game||""; logo: cell.info.logo||""; d: 24; cx: 359*cell.u; cy: 34 }
            Txt { x: 382*cell.u; cy: 34; text: cell.info.game||""; tone: ink.sub; width: 202*cell.u }
            Txt { x: 596*cell.u; cy: 34; text: (cell.info.date||"")+"   ·   "+(cell.info.time||""); width: 190*cell.u; tone: ink.sub }
            Txt { x: 800*cell.u; cy: 34; text: (cell.photos?cell.info.format:cell.info.clock)||"—"; mono: true; weight: 600; tone: ink.sub }
            Txt { x: 902*cell.u; cy: 34; width: 151*cell.u; text: cell.info.height>0?(cell.photos?cell.info.width+" × "+cell.info.height:cell.info.height+"p   "+cell.info.fps+qsTr(" i/s")):"—"; px: 14; tone: ink.sub }
            Txt { x: 1063*cell.u; cy: 34; width: 90*cell.u; text: cell.info.size||""; mono: true; weight: 600; tone: ink.sub }
        }
    }
    FileHit {
        id: tap
        shelf: cell.photos?shots:clips
        entry: cell.media
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        tip: label.truncated || (cell.grid && gameLabel.truncated) ? ink.tip(label.text,"","",(cell.info.game||"")+"  ·  "+(cell.info.date||"")+qsTr(" à ")+(cell.info.time||"")) : ""
        accessible: label.text
        onClicked: mouse=>{
            if (mouse && dragged) return
            ui.forceActiveFocus()
            if (mouse && mouse.button===Qt.RightButton) {
                if (!cell.chosen) cell.picked(null,false)
                cell.menu(tap,Qt.point(mouse.x,mouse.y))
            } else cell.picked(mouse,false)
        }
        onDoubleClicked: mouse=>{ if (mouse.button===Qt.LeftButton) cell.opened(thumbnail) }
    }
    Item {
        x: cell.grid?0:21*cell.u-19; y: cell.grid?0:15; width: 38; height: 38
        visible: !cell.photos || !cell.grid || cell.chosen || tap.containsMouse || check.containsMouse
        CheckBoxMark { anchors.centerIn: parent; checked: cell.chosen; photo: cell.grid }
        Hit { id: check; tip: cell.chosen?qsTr("Désélectionner"):qsTr("Ajouter à la sélection"); onClicked: mouse=>cell.picked(mouse,true) }
    }
    Item {
        x: cell.grid?cell.width-29:cell.width-40; y: label.cy-18; width: 36; height: 36
        Glyph { anchors.centerIn: parent; d: 16; tone: cell.info.favorite?ink.gold:star.hover?ink.text:ink.muted; name: cell.info.favorite?"starfill":"star"
                scale: star.hover?1+ink.travel(.13):1; Behavior on scale { NumberAnimation { duration: ink.ms(134) } } }
        Hit { id: star; tip: ink.tip(cell.info.favorite?qsTr("Retirer des favoris"):qsTr("Ajouter aux favoris"),"star","F"); onClicked: studio.favorite([cell.media.path],!cell.info.favorite) }
    }
}
