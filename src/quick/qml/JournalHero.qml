import QtQuick

Panel {
    id: hero
    property var release
    signal action()
    radius: 19; fill: ink.bg
    RoundedImage { x: parent.width*.414; width: parent.width-x; height: parent.height; source: "qrc:/temple.jpg"; radius: 19; zoom: 1.08 }
    Rectangle {
        anchors.fill: parent; radius: 19
        border.color: "#18ffffff"
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: ink.tint }
            GradientStop { position: .47; color: ink.mix(ink.bg,ink.accent,.138) }
            GradientStop { position: .67; color: ink.alpha(ink.bg,.44) }
            GradientStop { position: .93; color: ink.alpha(ink.bg,.027) }
            GradientStop { position: 1; color: ink.alpha(ink.bg,.066) }
        }
    }
    Glyph { cx: 45; cy: 45; d: 19; name: hero.release.glyph||"spark"; tone: ink.accent }
    Txt { x: 66; cy: 45; small: true; text: qsTr("À la une"); tone: ink.accent }
    Txt { x: 35; cy: 94; px: 33; weight: 700; text: hero.release.name||""; width: parent.width*.60; fontSizeMode: Text.HorizontalFit; minimumPixelSize: 26 }
    Txt { x: 36; y: 127; width: Math.min(544,parent.width*.5-29); text: hero.release.summary||""; tone: ink.sub; px: 16; lineHeight: 1.15; wrapMode: Text.Wrap }
    Btn { objectName: "hero-action"; x: 36; cy: 219; width: 222; height: 41; text: hero.release.action||""; icon: "arrow"; variant: 1; onClicked: hero.action() }
    Rectangle {
        x: parent.width-width-40; y: 140; width: 448; height: 102
        color: ink.alpha(ink.bg,.94); radius: 14; border.color: ink.alpha(ink.accent,.35)
        visible: hero.release.version==="1.0.0"
        Repeater {
            model: 8
            delegate: Item {
                id: cell
                required property int index
                x: 15+52.5*index; y: 14; width: 51; height: 39; clip: true
                Image { height: 65; width: 116; x: -65*cell.index*.12; y: -11; source: "qrc:/temple.jpg" }
            }
        }
        Canvas {
            id: waves
            x: 16; y: 54; width: 416; height: 38
            property color pigment: ink.accent
            onPigmentChanged: requestPaint()
            onPaint: {
                const c=getContext("2d"); c.clearRect(0,0,width,height)
                for (let lane=0;lane<2;lane++) {
                    c.fillStyle=lane?pigment:ink.live
                    for (let j=0;j<208;j++) {
                        const k=j*.37+lane*63
                        const amp=2+15*Math.abs(Math.sin(k)*Math.cos(.34*k)*Math.sin(.19*k))
                        c.fillRect(j*2,9+lane*18-amp/2,1.58,amp)
                    }
                }
            }
        }
        Rectangle { x: 74; y: 12; width: 287; height: 82; radius: 6; color: "transparent"; border.color: ink.accent; border.width: 2 }
        Item {
            id: cursor
            x: 207; y: 6
            Rectangle { width: 2; height: 91; color: ink.text }
            Rectangle { x: -4; y: -1; width: 10; height: 10; radius: 2; color: ink.text }
            NumberAnimation on x {
                running: cursor.visible && ink.travel(1)>0
                from: 82; to: 207; duration: 760; easing.type: Easing.OutCubic
            }
        }
    }
}
