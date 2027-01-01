import QtQuick

Item {
    id: region
    focus: true
    property size pixels: Qt.size(0,0)
    readonly property int cropWidth: Math.round((area.x+area.width)*pixels.width/Math.max(1,width))-Math.round(area.x*pixels.width/Math.max(1,width))
    readonly property int cropHeight: Math.round((area.y+area.height)*pixels.height/Math.max(1,height))-Math.round(area.y*pixels.height/Math.max(1,height))
    StudioPalette { id: ink }
    Image { anchors.fill: parent; source: "image://art/frozen"; cache: false }
    function clampX(v) { return Math.min(region.width,Math.max(0,v)) }
    function clampY(v) { return Math.min(region.height,Math.max(0,v)) }
    readonly property rect area: Qt.rect(Math.min(draw.anchorX,draw.endX),Math.min(draw.anchorY,draw.endY),Math.abs(draw.endX-draw.anchorX),Math.abs(draw.endY-draw.anchorY))
    Repeater {
        model: [[0,0,region.width,region.area.y],
                [0,region.area.y,region.area.x,region.area.height],
                [region.area.x+region.area.width,region.area.y,region.width-region.area.x-region.area.width,region.area.height],
                [0,region.area.y+region.area.height,region.width,region.height-region.area.height-region.area.y]]
        Rectangle { required property var modelData; x: modelData[0]; y: modelData[1]; width: modelData[2]; height: modelData[3]; color: "#a3080a12" }
    }
    Rectangle {
        visible: draw.pressed
        x: region.area.x-1; y: region.area.y-1; width: region.area.width+2; height: region.area.height+2
        color: "transparent"; border.color: ink.accent; border.width: 2; radius: 2
    }
    Repeater {
        model: draw.pressed?4:0
        Rectangle {
            required property int index
            x: region.area.x+(index%2?region.area.width:0)-5
            y: region.area.y+(index<2?0:region.area.height)-5
            width: 10; height: 10; radius: 1; color: "white"
        }
    }
    Panel {
        x: Math.max(5,Math.min(region.width-width-5,region.area.x))
        y: region.area.y>57?region.area.y-51:Math.min(region.height-height-3,region.area.y+region.area.height+12)
        width: Math.max(177,dimensions.width+56); height: 38; radius: 8; visible: draw.pressed; fill: ink.pan
        Txt { id: dimensions; x: 41; cy: 19; weight: 600; text: region.cropWidth+" × "+region.cropHeight+" px" }
        Glyph { name: "expand"; d: 16; tone: ink.accent; cx: 22; cy: 19 }
    }
    Panel {
        x: (parent.width-width)/2; y: region.area.y+region.area.height>parent.height-97 && draw.pressed?26:parent.height-102
        width: help.width+92; height: 58
        Glyph { cx: 28; cy: 29; d: 22; name: "crop"; tone: ink.accent }
        Txt { id: help; x: 54; cy: 29; px: 16; weight: 600
            text: (draw.pressed?qsTr("Relâchez pour capturer"):qsTr("Dessinez la zone à capturer"))+qsTr("    ·    Échap pour annuler") }
    }
    MouseArea {
        id: draw
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        cursorShape: Qt.CrossCursor
        property real anchorX: 0
        property real anchorY: 0
        property real endX: 0
        property real endY: 0
        onPressed: mouse=>{
            if (mouse.button===Qt.RightButton) { studio.finishRegion(Qt.rect(0,0,0,0)); return }
            anchorX=endX=mouse.x; anchorY=endY=mouse.y
        }
        onPositionChanged: mouse=>{ if (pressed) { endX=region.clampX(mouse.x); endY=region.clampY(mouse.y) } }
        onReleased: mouse=>{
            if (mouse.button!==Qt.LeftButton) return
            endX=region.clampX(mouse.x); endY=region.clampY(mouse.y)
            if (region.area.width>=1 && region.area.height>=1) studio.finishRegion(region.area)
        }
    }
}
