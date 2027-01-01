import QtQuick

Item {
    id: pad
    property string model: "ps"
    property int buttons: 0
    property bool interactive: false
    property bool initialized: false
    property int lastButtons: 0
    property int changing: 0
    property real push: 1
    Component.onCompleted: { lastButtons=buttons; initialized=true }
    onButtonsChanged: {
        if (initialized && interactive && ink.travel(1) && studio.visible) {
            changing=buttons^lastButtons
            keyMotion.restart()
        }
        lastButtons=buttons
    }
    SequentialAnimation {
        id: keyMotion
        NumberAnimation { target: pad; property: "push"; from: .825; to: 1.05; duration: 164; easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
        NumberAnimation { target: pad; property: "push"; to: 1; duration: 41; easing.type: Easing.OutQuad }
    }
    readonly property bool sony: model==="ps" || model==="ds4"
    readonly property var labels: (sony?["L1","R1","L2","R2"]:["LB","RB","LT","RT"]).concat([qsTr("Haut", "direction"),qsTr("Droite"),qsTr("Bas"),qsTr("Gauche")],
            sony?[model==="ps"?qsTr("Créer"):"Share","Options","L3","R3","△","○","×","□","PS",qsTr("Pavé tactile")]:
            [qsTr("Vue"),"Menu",model==="steam"?"L3":"LS",model==="steam"?"R3":"RS","Y","B","A","X",model==="steam"?"Steam":"Xbox",qsTr("Accès"),qsTr("Pavé gauche"),qsTr("Pavé droit"),"L4","R4","L5","R5"])
    readonly property var bits: [8,9,16,17,0,3,1,2,5,4,6,7,15,13,12,14]
    readonly property var extras: ["Steam",qsTr("Accès"),qsTr("Pavé gauche"),qsTr("Pavé droit"),"L4","R4","L5","R5"]
    function bitAt(n) {
        if (n<16) return 1<<bits[n]
        if (model==="steam" && n<24) return 1<<(n+5)
        return sony && n<18 ? 1<<(n+2) : 0
    }
    readonly property var keys: prefs.padLayout(model)
    signal toggle(int bit)
    signal auxiliary(string name)
    implicitWidth: interactive?560:358.4
    implicitHeight: width*.75
    function describe(mask) {
        if (mask<=0) return ""
        const out=[]
        for (let i=0;i<16;++i) if (mask & (1<<bits[i])) out.push(i>=4 && i<8?["↑","→","↓","←"][i-4]:labels[i])
        if (sony && (mask & (1<<18))) out.push("PS")
        if (sony && (mask & (1<<19))) out.push(qsTr("Pavé tactile"))
        if (model==="ps" && (mask & (1<<20))) out.push(qsTr("Micro"))
        if (model==="steam") for (let i=0;i<8;++i) if (mask & (1<<(21+i))) out.push(extras[i])
        return out.join(" + ")
    }
    Item {
        id: drawing
        width: 1120; height: 840; scale: pad.width/1120; transformOrigin: Item.TopLeft
        // The Steam artwork ends halfway through the four rear caps.
        // Keep the body at its original scale, with the caps drawn in bounds.
        Image {
            x: pad.model==="steam"?80:0; width: parent.width-2*x; height: parent.height
            sourceClipRect: Qt.rect(x,0,width,height)
            source: "qrc:/pad05/"+pad.model+".png"; smooth: true; cache: false
        }
        Repeater {
            model: pad.keys
            delegate: Item {
                id: key
                required property var modelData
                readonly property int n: modelData[0]
                readonly property int bit: pad.bitAt(n)
                readonly property string caption: pad.labels[n]||""
                readonly property bool on: !!(bit & pad.buttons)
                readonly property bool rear: pad.model==="steam" && n>=20 && n<=23
                x: rear?(n%2?1026:8):modelData[1]; y: modelData[2]
                width: rear?86:modelData[3]; height: modelData[4]
                Loader {
                    active: key.rear
                    y: 2; width: key.width; height: 58
                    sourceComponent: Rectangle {
                        id: cap
                        radius: 17
                        property real amount: key.on?1:area.hover?.42:0
                        Behavior on amount { NumberAnimation { duration: ink.ms(165); easing.type: Easing.OutCubic } }
                        scale: (key.bit & pad.changing)?pad.push:1
                        border.width: 2; border.color: ink.mix("#485263",ink.accent,amount)
                        gradient: Gradient {
                            GradientStop { position: 0; color: ink.mix("#303847",ink.accent,cap.amount) }
                            GradientStop { position: 1; color: ink.mix("#1f2634",ink.accent,cap.amount*.85) }
                        }
                        Txt { anchors.centerIn: parent; text: key.caption; px: 26; weight: 700; tone: ink.mix("#e1e8f4",ink.on,parent.amount) }
                    }
                }
                Image {
                    source: key.rear?"":"image://art/pad/"+pad.model+"/"+key.n+"/"+ink.hex(ink.accent)
                    x: key.modelData[5]-key.x; y: key.modelData[6]-key.y
                    scale: (key.bit & pad.changing)?pad.push:1
                    opacity: key.on?1:area.hover && key.bit?.45:0
                    visible: opacity>0
                    Behavior on opacity { NumberAnimation { duration: ink.ms(170); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve } }
                }
                Hit {
                    id: area
                    objectName: "padButton"+key.n
                    enabled: pad.interactive
                    accessible: key.caption
                    tip: key.bit?key.caption:ink.tip(key.caption,"pad","",qsTr("Ce bouton système n’est pas transmis par XInput."))
                    onClicked: if (key.bit) pad.toggle(key.bit); else pad.auxiliary(key.caption)
                }
            }
        }
        ParallelAnimation {
            id: change
            NumberAnimation { target: drawing; property: "opacity"; from: ink.animate?.065:1; to: 1; duration: ink.ms(310); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
            NumberAnimation { target: drawing; property: "x"; from: ink.travel(25); to: 0; duration: ink.ms(310); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
        }
    }
    onModelChanged: change.restart()
}
