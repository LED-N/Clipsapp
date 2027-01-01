import QtQuick

DialogFrame {
    id: dialog
    property string action
    property var paths
    property string original
    property string category: ""
    property var games: studio.categories
    readonly property bool classify: action==="classify"
    readonly property bool rename: action==="rename"
    title: classify?qsTr("Classer la sélection"):qsTr("Renommer")
    subtitle: classify?qsTr("Choisissez le jeu associé aux fichiers."):qsTr("L’extension du fichier sera conservée.")
    panelHeight: classify?638:302
    objectName: "file-panel"
    Component.onCompleted: {
        if (rename) { field.text=original; Qt.callLater(()=>field.edit()) }
    }
    function commit() {
        if (!confirm.available) return
        const target=field.text.trim() || category
        if (classify) studio.classify(paths,target==="*origin"?"":target)
        else if (rename) studio.renameFile(paths[0],target)
        finish()
    }
    ListView {
        id: choices
        visible: dialog.classify
        x: 22; y: 126; width: parent.width-44; height: 334; clip: true
        model: dialog.classify?dialog.games.concat(["*origin"]):[]
        boundsBehavior: Flickable.StopAtBounds
        delegate: Item {
            id: row
            required property string modelData
            objectName: "file-game-"+modelData
            readonly property bool selected: dialog.category===modelData && !field.text
            readonly property bool reset: modelData==="*origin"
            width: choices.width; height: 67
            Rectangle { width: parent.width; height: 56; y: 5; radius: 12; color: row.selected?ink.tint:tap.hover?ink.hover:"transparent" }
            GameBadge { visible: !row.reset; d: 32; cx: 32; cy: 33; name: row.modelData; logo: (clips.games.find(g=>g.name===row.modelData)||{}).logo||"" }
            Glyph { visible: row.reset; cx: 32; cy: 33; name: "undo"; tone: ink.sub }
            Txt { x: 66; cy: 33; text: row.reset?qsTr("Revenir au dossier d’origine"):row.modelData; width: parent.width-124; px: 17; weight: 600; tone: row.selected?ink.accent:ink.text }
            Glyph { visible: row.selected; cx: parent.width-32; cy: 33; name: "check"; tone: ink.accent }
            Hit { id: tap; onClicked: { field.text=""; dialog.category=row.modelData } }
        }
    }
    ScrollThumb { view: choices }
    Entry {
        id: field; objectName: "file-entry"
        x: 30; y: dialog.classify?473:132; height: 46; width: parent.width-60
        placeholder: dialog.classify?qsTr("Ou créer un jeu…"):qsTr("Nom du fichier")
        icon: dialog.classify?"plus":"edit"
        lengthLimit: dialog.classify?80:120
        onAccepted: dialog.commit()
    }
    Hairline { x: 23; width: parent.width-46; y: parent.height-98 }
    Btn { x: parent.width-386; cy: parent.height-52; width: 145; text: qsTr("Annuler"); onClicked: dialog.dismiss() }
    Btn {
        id: confirm; objectName: "file-confirm"; x: parent.width-228; cy: parent.height-52; width: 198
        text: dialog.classify?qsTr("Classer"):qsTr("Renommer")
        icon: dialog.classify?"folder":"edit"
        variant: 1; available: !!field.text.trim() || (dialog.classify && !!dialog.category)
        onClicked: dialog.commit()
    }
}
