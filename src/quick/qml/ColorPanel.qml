import QtQuick

DialogFrame {
    id: picker
    property string channel
    property color original
    property real hue: Math.max(0,original.hsvHue)
    property real sat: original.hsvSaturation
    property real val: original.hsvValue
    property color result: Qt.hsva(hue,sat,val,1)
    property bool invalid: false
    panelWidth: 612; panelHeight: 604
    function sync() { field.text="#"+ink.hex(result).toUpperCase(); invalid=false }
    function parse(c: color) {
        if (c.hsvHue>=0) hue=c.hsvHue
        sat=c.hsvSaturation; val=c.hsvValue
        invalid=false
    }
    function apply() {
        if (invalid) return
        prefs.custom(channel,"#"+ink.hex(result))
        finish()
    }
    Rectangle {
        id: swatch
        x: 32; y: 87; width: parent.width-64; height: 245; radius: ink.radius
        gradient: Gradient { orientation: Gradient.Horizontal
            GradientStop { position: 0; color: "white" }
            GradientStop { position: 1; color: Qt.hsva(picker.hue,1,1,1) }
        }
        Rectangle { anchors.fill: parent; radius: ink.radius
            gradient: Gradient {
                GradientStop { position: 0; color: "#00000000" }
                GradientStop { position: 1; color: "#ff000000" }
            }
        }
        Rectangle { x: picker.sat*parent.width-9; y: (1-picker.val)*parent.height-9; width: 18; height: width; radius: 9
            color: picker.result; border.color: "white"; border.width: 2
            Rectangle { anchors.fill: parent; anchors.margins: -1; radius: 10; color: "transparent"; border.color: "#66000000" } }
        MouseArea { anchors.fill: parent; cursorShape: Qt.CrossCursor
            function pick(pt) { picker.sat=Math.max(0,Math.min(1,pt.x/width)); picker.val=Math.max(0,Math.min(1,1-pt.y/height)); picker.sync() }
            onPressed: mouse=>pick(mouse)
            onPositionChanged: mouse=>{ if (pressed) pick(mouse) }
        }
    }
    Rectangle {
        x: 32; y: 353; width: parent.width-64; height: 20; radius: 10
        gradient: Gradient { orientation: Gradient.Horizontal
            GradientStop { position: 0; color: "#ff0000" }
            GradientStop { position: .1667; color: "#ffff00" }
            GradientStop { position: .3333; color: "#00ff00" }
            GradientStop { position: .5; color: "#00ffff" }
            GradientStop { position: .6667; color: "#0000ff" }
            GradientStop { position: .8333; color: "#ff00ff" }
            GradientStop { position: 1; color: "#ff0000" }
        }
        Rectangle { width: 26; height: 26; radius: 13; x: picker.hue*parent.width-13; y: -3; border.color: "white"; border.width: 2; color: Qt.hsva(picker.hue,1,1,1) }
        MouseArea { anchors.fill: parent; anchors.topMargin: -6; anchors.bottomMargin: -6; cursorShape: Qt.PointingHandCursor
            function pick(x) { picker.hue=Math.min(1,Math.max(0,x/width)); picker.sync() }
            onPressed: mouse=>pick(mouse.x)
            onPositionChanged: mouse=>{ if (pressed) pick(mouse.x) }
        }
    }
    Rectangle { x: 32; y: 407; width: 46; height: 40; radius: 9; color: picker.original; border.color: ink.border
        Hit { tip: qsTr("Rétablir la couleur"); onClicked: { picker.parse(picker.original); picker.sync() } } }
    Glyph { cx: 100; cy: 427; d: 17; name: "arrow"; angle: 45; tone: ink.sub }
    Rectangle { x: 121; y: 407; width: 46; height: 40; radius: 9; color: picker.result; border.color: ink.border }
    Entry {
        id: field
        x: 188; cy: 427; width: 138; mono: true; lengthLimit: 7; text: "#"+ink.hex(picker.original).toUpperCase()
        invalid: picker.invalid
        onEdited: v=>{
            if (/^#?[A-Fa-f0-9]{6}$/.test(v)) picker.parse("#"+v.slice(-6))
            else picker.invalid=true
        }
        onAccepted: picker.apply()
    }
    Repeater {
        model: ["#69e1bc","#7bb7ff","#c99bf4","#ff8d8e","#ffd469","#f2f7f6"]
        delegate: Rectangle {
            required property int index
            required property string modelData
            width: 26; height: 26; radius: 13; color: modelData; x: 355+39*index; y: 414
            Hit { tip: parent.modelData.toUpperCase(); onClicked: { picker.parse(parent.color); picker.sync() } }
        }
    }
    Txt { x: 32; cy: 486; px: 14; tone: ink.muted; text: qsTr("Clipsapp conserve un fond sombre et un texte clair pour faciliter la lecture.") }
    Btn { x: parent.width-339; cy: 552; width: 143; text: qsTr("Annuler"); onClicked: picker.dismiss() }
    Btn { x: parent.width-184; cy: 552; width: 152; text: qsTr("Appliquer"); variant: 1; available: !picker.invalid; onClicked: picker.apply() }
}
