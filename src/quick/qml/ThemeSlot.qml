import QtQuick
import QtQuick.Shapes

Item {
    id: slot
    required property int index
    property real localScale: 1
    objectName: "themeSlot"+index
    readonly property var theme: prefs.favorites[index]||{}
    readonly property bool occupied: !!theme.background
    readonly property bool chosen: occupied && !!theme.selected
    readonly property string title: theme.name||qsTr("Thème ")+(index+1)
    function store() {
        ui.openSheet("NamePanel",{title:qsTr("Enregistrer le thème"),label:qsTr("Nom du thème"),limit:14,value:title,
            callback:name=>prefs.keepTheme(index,name)})
    }
    function manage() {
        ui.menu(slot,[{text:qsTr("Renommer"),icon:"edit"},{text:qsTr("Copier le code"),icon:"copy"},{text:qsTr("Remplacer par le thème actuel"),icon:"save"},{text:qsTr("Supprimer"),danger:true,icon:"trash"}],i=>{
            if (i===0) ui.openSheet("NamePanel",{title:qsTr("Renommer le thème"),label:qsTr("Nom"),value:title,limit:14,callback:name=>prefs.renameTheme(index,name)})
            else if (i===1) prefs.copySlot(index)
            else if (i===2) ui.confirm(qsTr("Remplacer « %1 » ?").arg(title),qsTr("La palette actuelle sera conservée à cet emplacement."),qsTr("Remplacer"),()=>prefs.keepTheme(index,title))
            else ui.confirm(qsTr("Supprimer « %1 » ?").arg(title),qsTr("Le thème sera retiré de vos favoris."),qsTr("Supprimer"),()=>prefs.removeTheme(index),true)
        },305)
    }
    height: 53
    Rectangle {
        anchors.fill: parent; radius: 11; visible: slot.occupied || area.hover
        color: slot.chosen?ink.mix(ink.soft,slot.theme.accent,.12):area.hover?ink.hover:ink.pan
        border.color: slot.chosen?slot.theme.accent:ink.line; border.width: 1.35
        Row {
            x: 10; y: 9; spacing: -4
            Repeater {
                model: slot.occupied?[slot.theme.background,slot.theme.accent,slot.theme.buttons?slot.theme.duo:slot.theme.text]:[]
                delegate: Rectangle { required property string modelData; width: 15; height: 15; radius: 8; color: modelData; border.color: ink.mix(color,ink.text,.15) }
            }
        }
        Txt { visible: slot.occupied; x: 11; width: parent.width-21; cy: 36; text: slot.title; tone: slot.chosen?slot.theme.accent:ink.text; weight: 600; px: 13 }
    }
    Shape {
        id: outline
        anchors.fill: parent; visible: !slot.occupied
        // A subpixel stroke rendered as bare triangles can lose an entire
        // edge at fractional window scales. Keep the dashes in layout units.
        preferredRendererType: Shape.CurveRenderer
        readonly property real pen: Math.max(1,1/(ui.scale*slot.localScale*Screen.devicePixelRatio || 1))
        ShapePath {
            strokeColor: area.hover?ink.accent:ink.border; fillColor: "transparent"
            strokeStyle: ShapePath.DashLine; strokeWidth: outline.pen
            dashPattern: [4/outline.pen,4/outline.pen]
            PathRectangle { x: outline.pen; y: outline.pen; width: slot.width-2*x; height: slot.height-2*y; radius: 11 }
        }
    }
    Glyph { cx: parent.width/2; cy: parent.height/2; name: "plus"; d: 19; tone: ink.muted; visible: !slot.occupied }
    Hit {
        id: area; acceptedButtons: Qt.LeftButton | Qt.RightButton
        tip: slot.occupied?slot.title:qsTr("Enregistrer le thème ici")
        onClicked: mouse=>{
            if (!slot.occupied) slot.store()
            else if (mouse?.button===Qt.RightButton) slot.manage()
            else ui.changeTheme(slot,3+slot.index,mouse)
        }
    }
    Btn { x: parent.width-34; cy: 16; height: 31; icon: "more"; glyphSize: 16; variant: 3; visible: slot.occupied; tip: qsTr("Gérer le thème"); onClicked: slot.manage() }
}
