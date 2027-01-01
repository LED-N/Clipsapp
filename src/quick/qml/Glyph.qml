import QtQuick

Image {
    property string name
    property color tone: ink.text
    property real d: 18
    property real cx: width/2
    property real cy: height/2
    property real angle: 0
    x: cx-width/2
    y: cy-height/2
    width: d
    height: d
    rotation: angle
    sourceSize: Qt.size(Math.ceil(d*2),Math.ceil(d*2))
    source: name.length ? "image://art/icon/"+name+"/"+ink.hex(tone)+(name==="logo"?"/"+ink.hex(ink.on):"") : ""
    smooth: true
}
