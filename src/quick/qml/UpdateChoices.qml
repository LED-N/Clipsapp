import QtQuick

Item {
    id: modes
    height: 74
    property string value: "notify"
    signal chosen(string value)
    readonly property string help: value==="auto"
        ? qsTr("Téléchargement au repos ou en quittant. Installation à la fermeture complète.")
        : value==="notify" ? qsTr("Une notification vous prévient. Vous choisissez quand télécharger et installer.")
        : qsTr("Vous lancez la recherche de mises à jour depuis les réglages.")
    Repeater {
        model: [
            ["notify",qsTr("Me prévenir"),qsTr("Avant le téléchargement"),"info"],
            ["auto",qsTr("Automatique"),qsTr("À la fermeture"),"refresh"],
            ["manual",qsTr("Manuel", "update"),qsTr("À ma demande"),"search"]
        ]
        delegate: Rectangle {
            id: mode
            required property int index
            required property var modelData
            readonly property bool selected: modes.value===modelData[0]
            objectName: "update-"+modelData[0]
            width: Math.floor((modes.width-20)/3); height: modes.height
            x: index*(width+10); radius: ink.radius
            color: selected?ink.tint:hit.hover?ink.hover:ink.soft
            border.width: 1
            border.color: selected?ink.alpha(ink.accent,.71):hit.hover?ink.border:ink.line
            Behavior on color { ColorAnimation { duration: ink.ms(180) } }
            Behavior on border.color { ColorAnimation { duration: ink.ms(155) } }
            scale: hit.pressed?1-ink.travel(.023):1
            Behavior on scale { NumberAnimation { duration: ink.ms(120); easing.type: Easing.OutCubic } }
            Txt { x: 16; cy: 25; width: parent.width-48; text: mode.modelData[1]; weight: 600; tone: mode.selected?ink.accent:ink.text }
            Txt { x: 16; cy: 49; width: parent.width-23; text: mode.modelData[2]; px: 13; tone: ink.sub }
            Rectangle {
                x: parent.width-32; y: 17; width: 16; height: 16; radius: 8
                border.color: mode.selected?ink.accent:ink.quiet; border.width: 1.3
                color: "transparent"
                Rectangle {
                    anchors.centerIn: parent; radius: 4; width: 8; height: 8
                    color: ink.accent; scale: mode.selected?1:0
                    Behavior on scale { NumberAnimation { duration: ink.ms(175); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.spring } }
                }
            }
            Hit {
                id: hit; Accessible.role: Accessible.RadioButton; Accessible.checked: mode.selected
                accessible: mode.modelData[1]+" · "+mode.modelData[2]
                tip: ink.tip(mode.modelData[1],mode.modelData[3],"",
                    mode.index===0?qsTr("Recevoir une notification et décider du moment de la mise à jour.")
                    :mode.index===1?qsTr("Si le replay reste actif, le téléchargement attend la fermeture complète. Vous pouvez alors le reporter.")
                    :qsTr("Vérifier uniquement depuis les réglages."))
                onClicked: modes.chosen(mode.modelData[0])
            }
        }
    }
}
