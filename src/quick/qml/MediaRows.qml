import QtQuick

Item {
    id: collection
    property var shelf: clips
    property bool photos: false
    property bool multi: false
    property real gap: 20
    property alias list: list
    ResultsMotion { id: motion; shelf: collection.shelf; view: collection }
    transform: motion.offset
    function remember() { memory.remember() }
    // Reserve room for two dated rows over the preview. Selecting a file
    // must not change the number of columns or move the thumbnail clicked.
    readonly property real lineLimit: photos ? Math.min(389, Math.max(293,(parent.height-535)*8/9))
                                            : Math.min(347, Math.max(250,(parent.height-585)*8/9))
    readonly property int wantedColumns: Math.min(16,Math.max(photos?3:4, Math.ceil((width-12+gap)/(lineLimit+gap))))
    function layoutGrid() {
        if (width>0 && visible && shelf.grid && shelf.columns!==wantedColumns) {
            memory.remember()
            shelf.columns=wantedColumns
        }
    }
    Timer { id: resizeDelay; interval: 86; onTriggered: collection.layoutGrid() }
    onWantedColumnsChanged: if (visible) resizeDelay.restart()
    onVisibleChanged: if (visible) Qt.callLater(layoutGrid)
    Component.onCompleted: layoutGrid()
    Connections { target: collection.shelf; function onViewChanged() { collection.layoutGrid() } }
    readonly property real cell: (width-12-(shelf.columns-1)*gap)/shelf.columns
    readonly property real photoHeight: Math.round(cell*(photos?.568:.5625))
    readonly property var columns: [46,347,596,800,902,1063]
    signal open(var media,var preview)
    signal actions(var media,var owner,point pos)
    function choose(media,mouse,box) {
        const shift=mouse && (mouse.modifiers & Qt.ShiftModifier)!==0
        const ctrl=mouse && (mouse.modifiers & Qt.ControlModifier)!==0
        shelf.select(media.path,!!(box || multi || ctrl),!!shift)
    }
    function sort(key) { shelf.sortBy(key,shelf.sortKey===key?!shelf.descending:key===0||key===2||key===3) }
    Item {
        visible: !collection.shelf.grid
        width: parent.width; height: 47
        Repeater {
            model: [qsTr("Nom"),qsTr("Jeu"),"Date",collection.photos?"Type":qsTr("Durée"),collection.photos?"Dimensions":"Format",qsTr("Taille")]
            Item {
                required property int index
                required property string modelData
                property int sortId: [1,4,0,collection.photos?-1:3,-1,2][index]
                x: 6+collection.columns[index]*(collection.width-12)/1188
                width: (index===5?90:collection.columns[index+1]-collection.columns[index])*(collection.width-12)/1188
                height: 47
                Txt { text: parent.modelData; small: true; cy: 24; tone: tap.hover ? ink.accent : ink.muted }
                Hit { id: tap; enabled: parent.sortId>=0; tip: qsTr("Trier par ")+parent.modelData.toLowerCase(); onClicked: collection.sort(parent.sortId) }
            }
        }
    }
    ListView {
        id: list
        objectName: collection.photos?"photo-rows":"clip-rows"
        y: collection.shelf.grid?0:47
        width: parent.width; height: parent.height-y
        clip: true
        model: collection.visible ? collection.shelf : null
        boundsBehavior: Flickable.StopAtBounds
        cacheBuffer: 170
        reuseItems: true
        delegate: Item {
            id: group
            ListView.onPooled: visible=false
            ListView.onReused: visible=true
            required property string heading
            required property int groupSize
            required property var cells
            required property bool folder
            readonly property bool grid: collection.shelf.grid
            readonly property real offset: heading ? 50 : grid?6:0
            width: list.width
            height: grid ? offset+collection.photoHeight+(collection.photos?76:61) : 68
            Item {
                visible: !!group.heading
                x: 6; width: parent.width-12; height: 50
                Txt { id: day; cy: 20; text: group.heading; px: 17; weight: 600 }
                Txt { id: num; cy: 21; x: day.width+17; text: group.groupSize; tone: ink.muted; weight: 600; px: 14 }
                Hairline { x: num.x+num.width+16; y: 21; width: Math.max(0,parent.width-x) }
            }
            Repeater {
                model: group.cells
                delegate: MediaCell {
                    required property int index
                    required property var modelData
                    media: modelData; grid: group.grid; photos: collection.photos
                    x: 6+index*(collection.cell+collection.gap); y: group.offset
                    width: group.grid?collection.cell:list.width-12
                    height: group.grid?collection.photoHeight+54:68
                    onPicked: (mouse,check)=>collection.choose(media,mouse,check)
                    onOpened: preview=>collection.open(media,preview)
                    onMenu: (owner,point)=>collection.actions(media,owner,point)
                }
            }
            Loader {
                active: group.folder
                x: 6+group.cells.length*(collection.cell+collection.gap)
                y: group.offset; width: collection.cell; height: collection.photoHeight
                sourceComponent: Rectangle {
                    radius: 13; color: ink.mix(ink.bg,ink.accent,openFolder.hover?.078:.038); border.color: ink.line
                    Rectangle {
                        x: (parent.width-width)/2; y: parent.height*.315-23; width: 46; height: 46; radius: 23
                        color: ink.tint
                        Glyph { anchors.centerIn: parent; name: "open"; d: 23; tone: ink.accent }
                    }
                    Txt { width: parent.width; horizontalAlignment: Text.AlignHCenter; cy: parent.height*.623; text: qsTr("Ouvrir le dossier"); px: 16; weight: 600 }
                    Txt { x: 14; width: parent.width-28; horizontalAlignment: Text.AlignHCenter; cy: parent.height*.78; text: studio.library; elide: Text.ElideMiddle; px: 14; tone: ink.sub }
                    Hit { id: openFolder; tip: studio.library; onClicked: studio.reveal(studio.library) }
                }
            }
        }
    }
    ScrollThumb { view: list; x: list.width+9 }
    ScrollMemory { id: memory; view: list; shelf: collection.shelf }
    Item {
        visible: collection.shelf.count===0
        width: parent.width; height: 200; anchors.centerIn: parent
        Glyph { cx: parent.width/2; cy: 25; name: collection.shelf.summary.total?"search":collection.photos?"image":"clips"; d: 41; tone: ink.muted }
        Txt { width: parent.width; horizontalAlignment: Text.AlignHCenter; cy: 86; px: 25; weight: 700
              text: !collection.shelf.loaded?qsTr("Lecture du dossier…"):collection.photos?qsTr("Aucune capture"):qsTr("Aucun clip trouvé") }
        Txt { width: parent.width; horizontalAlignment: Text.AlignHCenter; cy: 129; tone: ink.sub; px: 16
              text: collection.shelf.summary.total?qsTr("Essayez un autre titre ou le nom du jeu."):studio.library }
        Btn { x: (parent.width-width)/2; cy: 190; variant: 2; width: 234
              text: collection.shelf.summary.total?qsTr("Effacer les filtres"):qsTr("Choisir le dossier"); icon: collection.shelf.summary.total?"x":"folder"
              onClicked: collection.shelf.summary.total?collection.shelf.resetFilters():ui.go(6,4) }
    }
}
