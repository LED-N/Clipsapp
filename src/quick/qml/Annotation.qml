import QtQuick
import Clipsapp 1.0

Item {
    id: page
    objectName: "annotation"
    // A global screenshot shortcut can change the gallery selection while
    // drawing. Keep the original file and its identity for the whole edit.
    property string originalPath
    property string originalKey
    property string originalName
    property bool protectedShot: false
    property bool written: false
    Component.onCompleted: {
        const original=shots.single
        if (!original) { Qt.callLater(()=>ui.go(2,0,true)); return }
        originalName=original.details.name
        protectedShot=original.details.locked
        originalKey=original.fileKey
        originalPath=original.path
    }
    property int mode: 0
    property int tool: 1
    property int shade: 0
    property int thickness: 1
    property int ratio: 0
    property real zoom: 1
    readonly property var colors: ["#ffc735","#ec6462","#6ed699","#6a97ff","#ffffff"]
    readonly property var ratios: [0,16/9,9/16,1,4/3,21/9]
    readonly property var formats: [qsTr("Libre"),"16:9","9:16",qsTr("Carré"),"4:3","21:9"]
    readonly property bool canLeave: (written || !pen.changedImage) && !pen.saving
    function requestLeave(dest,detail) {
        if (pen.saving) { studio.notice(qsTr("Enregistrement en cours")); return false }
        if (canLeave) return true
        ui.confirm(qsTr("Quitter l’annotation ?"),qsTr("Les modifications non enregistrées seront perdues."),qsTr("Quitter", "leave"),()=>ui.go(dest,detail,true),true)
        return false
    }
    function write(copy) {
        if (originalPath && !pen.saving && source.status===Image.Ready)
            studio.saveAnnotation(pen,originalPath,originalKey,copy)
    }
    Btn { x: 29; cy: 75; height: 36; icon: "back"; tip: ink.tip(qsTr("Retour aux captures"),"",qsTr("Échap")); onClicked: ui.go(2) }
    Txt { x: 92; cy: 75; width: parent.width-482; px: 34; weight: 700; text: page.originalName||qsTr("Capture") }
    Btn { x: parent.width-362; cy: 75; width: 127; text: qsTr("Copier"); icon: "copy"; available: !pen.saving && source.status===Image.Ready; onClicked: page.write(true) }
    Btn { objectName: "save-annotation"; x: parent.width-219; cy: 75; width: 181; variant: 1; text: pen.saving?qsTr("Enregistrement…"):qsTr("Enregistrer"); icon: "save"
          available: !pen.saving && !studio.filesBusy && !page.protectedShot && pen.changedImage && source.status===Image.Ready
          tip: page.protectedShot?qsTr("Capture protégée"):ink.tip(qsTr("Enregistrer"),"save","Ctrl + S",page.explanation)
          onClicked: page.write(false) }
    readonly property string explanation: protectedShot?qsTr("Capture protégée"):
        ui.permanentDelete?qsTr("Vous avez 5 s pour restaurer l’original."):qsTr("L’original ira dans la corbeille.")
    Panel {
        id: tools
        enabled: !pen.saving
        x: 29; y: 142; width: 302; height: page.height-284
        readonly property real sy: Math.min(1,(height-102)/525)
        Txt { x: 23; cy: 39; text: "Annotation"; px: 22; weight: 700 }
        Segment {
            x: 23; cy: 103*tools.sy; width: 256
            labels: [qsTr("Dessiner"),qsTr("Cadrer"),qsTr("Résultat")]; current: page.mode
            onPicked: i=>page.mode=i
        }
        Repeater {
            model: ["edit","arrow","rect","circle"]
            Btn {
                required property int index
                required property string modelData
                x: 27+index*70; cy: 169*tools.sy
                icon: modelData; glyphSize: 20; height: 38
                variant: page.tool===index && page.mode===0?1:0
                tip: [qsTr("Crayon"),qsTr("Flèche"),"Rectangle","Ellipse"][index]
                onClicked: { page.tool=index; page.mode=0 }
            }
        }
        Txt { x: 23; cy: 231*tools.sy; text: qsTr("Couleur"); small: true }
        Repeater {
            model: page.colors
            Rectangle {
                id: swatch
                required property int index
                required property color modelData
                x: 25+index*55; y: 275*tools.sy-14; width: 28; height: 28; radius: 14
                color: modelData; border.color: ink.text; border.width: page.shade===index?2:0
                scale: tap.hover?1+ink.travel(.12):1
                Behavior on scale { NumberAnimation { duration: ink.ms(124) } }
                Hit { id: tap; tip: [qsTr("Jaune"),qsTr("Rouge"),qsTr("Vert"),qsTr("Bleu"),qsTr("Blanc")][swatch.index]; onClicked: { page.mode=0; page.shade=swatch.index } }
            }
        }
        Txt { x: 23; cy: 335*tools.sy; text: qsTr("Épaisseur"); small: true }
        Segment { x: 23; cy: 378*tools.sy; width: 256; labels: [qsTr("Fin", "stroke"),qsTr("Moyen"),qsTr("Épais")]; current: page.thickness; onPicked: i=>{ page.mode=0; page.thickness=i } }
        Txt { x: 23; cy: 446*tools.sy; text: qsTr("Format de cadrage"); small: true }
        Btn {
            id: format; x: 23; cy: 489*tools.sy; width: 256; text: page.formats[page.ratio]; alignLeft: true; caret: true
            onClicked: ui.menu(format,page.formats.map((s,i)=>({text:s,checked:i===page.ratio})),i=>{
                page.mode=1; page.ratio=i; frame.aspect(page.ratios[i])
            },256)
        }
        Btn {
            x: 23; cy: parent.height-51; width: 256
            text: page.mode===1?qsTr("Rétablir le cadrage"):qsTr("Effacer les marques"); icon: "undo"
            onClicked: { if (page.mode===1) { page.ratio=0; frame.reset() } else pen.clear() }
        }
    }
    Flickable {
        id: viewport
        x: 360; y: 142; width: page.width-395; height: tools.height
        clip: true; interactive: page.mode===2 && page.zoom>1
        boundsBehavior: Flickable.StopAtBounds
        property int fw: Math.max(1,source.sourceSize.width)
        property int fh: Math.max(1,source.sourceSize.height)
        property bool result: page.mode===2 && pen.crop.width>0
        property real fit: Math.min(width/(result?pen.crop.width:fw),height/(result?pen.crop.height:fh))*page.zoom
        contentWidth: Math.max(width,(result?pen.crop.width:fw)*fit)
        contentHeight: Math.max(height,(result?pen.crop.height:fh)*fit)
        onFitChanged: { contentX=Math.max(0,(contentWidth-width)/2); contentY=Math.max(0,(contentHeight-height)/2) }
        Item {
            id: cropped
            width: (viewport.result?pen.crop.width:viewport.fw)*viewport.fit
            height: (viewport.result?pen.crop.height:viewport.fh)*viewport.fit
            x: (viewport.contentWidth-width)/2; y: (viewport.contentHeight-height)/2
            clip: true
            Item {
                id: surface
                x: viewport.result?-pen.crop.x*viewport.fit:0; y: viewport.result?-pen.crop.y*viewport.fit:0
                width: viewport.fw*viewport.fit; height: viewport.fh*viewport.fit
                RoundedImage { id: source; anchors.fill: parent; radius: studio.software?0:10; source: page.originalPath?studio.url(page.originalPath):""; cache: false }
                PenLayer {
                    id: pen
                    objectName: "annotations"
                    anchors.fill: parent
                    original: source.sourceSize
                    onSaved: { page.written=true; ui.go(2,0,true) }
                }
                MouseArea {
                    anchors.fill: parent; enabled: page.mode===0 && source.status===Image.Ready && !pen.saving
                    cursorShape: Qt.CrossCursor
                    onPressed: mouse=>pen.start(Qt.point(mouse.x,mouse.y),page.tool,page.colors[page.shade],[2,4,8][page.thickness])
                    onPositionChanged: mouse=>{ if (pressed) pen.draw(Qt.point(mouse.x,mouse.y)) }
                    onReleased: mouse=>pen.draw(Qt.point(mouse.x,mouse.y))
                }
                CropBox {
                    id: frame
                    enabled: !pen.saving
                    anchors.fill: parent; visible: page.mode===1
                    sourceWidth: viewport.fw; sourceHeight: viewport.fh
                    bounds: pen.crop
                    onApplied: value=>pen.setCrop(value)
                }
            }
        }
        WheelHandler {
            onWheel: event=>page.zoom=Math.max(1,Math.min(3,page.zoom+(event.angleDelta.y>0?.2:-.2)))
        }
    }
    Item {
        x: 360; width: viewport.width; y: viewport.y+viewport.height+30; height: 46
        Btn { x: 1; cy: 23; icon: "undo"; variant: 3; available: !pen.saving && pen.canUndo; tip: ink.tip(qsTr("Annuler", "undo"),"","Ctrl + Z"); onClicked: pen.undo() }
        Btn { x: 51; cy: 23; icon: "redo"; variant: 3; available: !pen.saving && pen.canRedo; tip: ink.tip(qsTr("Rétablir", "redo"),"","Ctrl + Y"); onClicked: pen.redo() }
        Txt { x: 122; cy: 23; width: Math.max(0,dimensions.x-x-16); text: page.explanation; tone: ink.sub; px: 14 }
        Txt { id: dimensions; x: parent.width-width-175; cy: 23; mono: true; tone: ink.muted; text: pen.crop.width+" × "+pen.crop.height+" px" }
        Btn { x: parent.width-139; cy: 23; width: 139; icon: "search"; text: Math.round(page.zoom*100)+qsTr(" %"); onClicked: page.zoom=page.zoom===1?1.5:1 }
    }
    Shortcut { sequence: "Ctrl+Z"; enabled: !ui.modal && !pen.saving; onActivated: pen.undo() }
    Shortcut { sequence: "Ctrl+Y"; enabled: !ui.modal && !pen.saving; onActivated: pen.redo() }
    Shortcut { sequence: "Ctrl+C"; enabled: !ui.modal && !pen.saving; onActivated: page.write(true) }
    Shortcut { sequence: "Ctrl+S"; enabled: !ui.modal && !pen.saving; onActivated: page.write(false) }
}
