import QtQuick
import Clipsapp 1.0

DialogFrame {
    id: picker
    objectName: "capturePicker"
    title: qsTr("Choisir la source")
    // DWM composites the window thumbnails separately. Keep the Qt labels and
    // the native image slots on the same stationary grid.
    fixedPosition: true
    panelWidth: 884
    panelHeight: 744
    property int sourceTab: 0
    readonly property bool foreground: enabled && studio.active && studio.visible && studio.visibility!==Window.Minimized
    readonly property var sources: (prefs.devices.video||[]).filter(s=>s.id.startsWith(sourceTab?"window:":"screen:"))
    Component.onCompleted: { prefs.choosingSource(true); prefs.scan() }
    Component.onDestruction: prefs.choosingSource(false)
    onSourceTabChanged: grid.positionViewAtBeginning()
    Segment {
        objectName: "captureTabs"
        x: 30; cy: 110; height: 45; width: parent.width-122
        labels: [qsTr("Écran entier"),qsTr("Applications")]; icons: ["monitor","window"]; px: 16
        current: picker.sourceTab; onPicked: n=>picker.sourceTab=n
    }
    Btn { x: parent.width-75; cy: 110; icon: "refresh"; tip: qsTr("Actualiser les sources")
          available: !prefs.discovering; onClicked: prefs.scan() }
    GridView {
        id: grid
        objectName: "captureGrid"
        x: 24; y: 151; width: parent.width-48; height: Math.min(cellHeight*2,parent.height-y-53)
        cellWidth: width/2; cellHeight: 267
        clip: true; pixelAligned: true
        boundsBehavior: Flickable.StopAtBounds
        boundsMovement: Flickable.StopAtBounds
        currentIndex: -1
        function scrollBy(pixels,steps) {
            cancelFlick()
            const limit=Math.max(0,contentHeight-height)
            const position=contentY-originY
            // One mouse wheel notch replaces a row in place. High-resolution
            // touchpads keep direct control of the offset, with no interpolation.
            const next=pixels ? position-pixels : position-steps*cellHeight/120
            contentY=originY+Math.round(Math.max(0,Math.min(limit,next)))
        }
        // Instantiate visible rows synchronously. A cached delegate must never
        // outlive the dialog or register a thumbnail behind another page.
        cacheBuffer: 0
        model: picker.sources
        delegate: Item {
            id: tile
            required property int index
            required property var modelData
            objectName: "captureTile"+index
            width: grid.cellWidth; height: grid.cellHeight
            readonly property bool current: modelData.id===studio.profile.video.targetId
            readonly property bool exposed: y+height>grid.contentY && y<grid.contentY+grid.height
            Rectangle {
                x: 7; y: 4; width: parent.width-14; height: 218
                radius: 12; color: ink.bg; border.width: 2
                border.color: tile.current?ink.accent:tap.hover?ink.sub:ink.line
                Glyph { visible: !preview.ready; cx: parent.width/2; cy: 87; d: 29; tone: ink.muted; name: picker.sourceTab?"window":"monitor" }
                Txt { visible: !preview.ready; anchors.horizontalCenter: parent.horizontalCenter; cy: 132; px: 14; tone: ink.sub
                      text: !picker.foreground?qsTr("Aperçu en pause"):prefs.discovering?qsTr("Actualisation…"):qsTr("Aperçu indisponible") }
                CaptureThumbnail {
                    id: preview
                    anchors.fill: parent; anchors.margins: 6
                    target: prefs.livePreviews && picker.foreground && tile.exposed?tile.modelData.id:""
                }
            }
            Glyph { cx: 20; cy: 241; name: tile.current?"check":picker.sourceTab?"window":"monitor"; d: 18; tone: tile.current?ink.accent:ink.sub }
            Txt { x: 39; cy: 241; width: parent.width-54; text: tile.modelData.text; weight: 600; tone: tile.current?ink.accent:ink.text }
            Hit {
                id: tap
                enabled: !studio.capture.busy
                accessible: tile.modelData.text
                onClicked: { prefs.set("target",tile.modelData.id); picker.finish() }
            }
        }
        Txt { visible: !grid.count; x: 12; cy: 81; tone: ink.muted; text: prefs.discovering?qsTr("Recherche en cours…"):qsTr("Aucune source disponible. Actualisez la liste.") }
    }
    MouseArea {
        anchors.fill: grid
        acceptedButtons: Qt.NoButton
        onWheel: wheel=>{
            grid.scrollBy(wheel.pixelDelta.y,wheel.angleDelta.y)
            wheel.accepted=true
        }
    }
    ScrollThumb { view: grid }
    Txt { x: 31; cy: parent.height-29; tone: ink.muted; px: 14
          text: picker.sourceTab?qsTr("Cliquez sur une fenêtre pour la choisir. Une fenêtre réduite ou protégée peut masquer son contenu."):qsTr("Cliquez sur l’écran à capturer.") }
}
