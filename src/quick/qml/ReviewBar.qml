import QtQuick

Item {
    id: bar
    signal action(string command)
    signal more(var button)
    property var media
    readonly property var info: media ? media.details : ({})
    readonly property bool locked: !!info.locked
    readonly property real imageWidth: Math.max(246,Math.min((height-59)*16/9,Math.max(260,width-855)+(height-273)*16/9))
    readonly property real maximum: Math.max(273,Math.min(parent.height*.57,Math.floor((width-664)*.5625+59)))
    readonly property real work: imageWidth+63
    property alias picture: picture
    height: Math.min(maximum,Math.max(215,ui.reviewHeight))
    objectName: "review"
    onMediaChanged: if (visible && media && ink.travel(1)) change.restart()
    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: ink.mix(ink.bg,ink.accent,.107) }
            GradientStop { position: 1; color: ink.soft }
        }
        Hairline { width: parent.width }
    }
    FilmSurface {
        id: picture
        objectName: "preview"
        media: bar.media; x: 33; y: (bar.height-height)/2
        width: bar.imageWidth; height: Math.round(width*.5625)
        NumberAnimation { id: change; target: picture; property: "scale"; from: 1.018; to: 1; duration: ink.ms(165); easing.type: Easing.OutCubic }
        Skim { id: scan; pointerArea: tap; info: bar.info; corner: picture.radius; review: true; visible: !tap.overPlay }
        Hit {
            id: tap
            readonly property bool overPlay: hover && Math.hypot(mouseX-width/2,mouseY-height/2)<=24
            tip: ink.tip(deck.playing?"Pause":qsTr("Lire le clip"),"",qsTr("Espace"))
            onOverPlayChanged: if (overPlay) ui.nearPlay()
            onPressed: deck.prepareResume()
            onClicked: deck.toggle(false)
            onDoubleClicked: bar.action("full")
        }
        Rectangle {
            anchors.centerIn: parent; width: 48; height: 48; radius: 24; color: "#f7ffffff"
            opacity: deck.playing?(tap.hover?.86:0):(scan.item?.frame?.length ? .34 : 1)
            Behavior on opacity { NumberAnimation { duration: ink.ms(138) } }
            Glyph { anchors.centerIn: parent; name: deck.playing?"pause":"play"; d: 21; tone: "#101016" }
        }
        Btn { x: parent.width-44; cy: 26; width: 36; height: 36; radius: 9; variant: 3; base: "#aa121216"; tone: "white"; icon: "expand"; glyphSize: 16
              tip: ink.tip(qsTr("Lire en plein écran"),"expand","F11"); onClicked: bar.action("full") }
    }
    Item {
        id: controls
        objectName: "review-controls"
        // A shorter preview reduces the vertical gaps. Only the space left
        // beside the picture can scale the controls and their hit targets.
        readonly property real available: Math.max(1,bar.width-x-38)
        readonly property real compact: 273-height
        readonly property real topRow: 47-compact*.22
        readonly property real bottomRow: 219-compact*.70
        x: bar.work; width: Math.max(670,available); height: Math.min(273,bar.height/scale)
        transformOrigin: Item.TopLeft
        scale: available/width
        y: (bar.height-height*scale)/2
        Txt { id: title; text: bar.info.name||""; cy: controls.topRow-3; width: Math.min(implicitWidth,Math.max(100,parent.width-491)); px: 23; weight: 700
              Hit { tip: title.truncated?title.text:qsTr("Renommer"); onDoubleClicked: bar.action("rename") } }
        Btn {
            id: compress; x: parent.width-480; cy: controls.topRow; width: 177; variant: 3; icon: "compress"; text: qsTr("Compresser")
            tip: ink.tip(qsTr("Compresser la sélection"),"","","",[[qsTr("Sur ce PC"),qsTr("Réduire le poids des fichiers locaux.")],[qsTr("Pour le partage"),qsTr("Préparer une copie limitée en taille.")]])
            onClicked: bar.action("compress")
        }
        Btn {
            objectName: "reviewFavorite"; x: parent.width-291; cy: controls.topRow; height: 36
            icon: bar.info.favorite?"starfill":"star"; variant: bar.info.favorite?2:0
            tone: bar.info.favorite?ink.gold:ink.sub
            tip: ink.tip(bar.info.favorite?qsTr("Retirer des favoris"):qsTr("Ajouter aux favoris"),"star","F")
            onClicked: bar.action("favorite")
        }
        Btn {
            x: parent.width-244; cy: controls.topRow; height: 36; variant: bar.locked?2:0; icon: bar.locked?"lock":"unlocked"; tone: bar.locked?ink.accent:ink.sub
            tip: ink.tip(bar.locked?qsTr("Retirer la protection"):qsTr("Protéger le clip"),"lock","",qsTr("La protection empêche le remplacement et la suppression."))
            onClicked: bar.action("protect")
        }
        Btn {
            objectName: "reviewTrash"; x: parent.width-195; cy: controls.topRow; width: 156; height: 44; text: ui.deleteLabel; icon: "trash"; variant: 4; available: !bar.locked
            tip: bar.locked?ink.tip(qsTr("Clip protégé"),"lock","",qsTr("Retirez la protection pour pouvoir supprimer ce clip.")):
                             ui.deleteTip
            onClicked: bar.action("trash")
        }
        Btn { id: moreButton; x: parent.width-32; cy: controls.topRow; height: 36; icon: "more"; tip: qsTr("Plus d’actions"); onClicked: bar.more(moreButton) }
        GameBadge { name: bar.info.game||""; logo: bar.info.logo||""; d: 22; cx: 11; cy: controls.topRow+39 }
        Txt { id: size; objectName: "reviewSize"; x: parent.width-width-3; cy: controls.topRow+39; px: 14; weight: 600; tone: ink.sub; text: bar.info.size||"" }
        Txt { x: 32; width: size.x-47; cy: controls.topRow+39; px: 14; tone: ink.sub
              text: !bar.media?"":bar.info.game+"    ·    "+bar.info.date+qsTr(" à ")+bar.info.time+(bar.info.height>0?"    ·    "+bar.info.height+"p    ·    "+bar.info.fps+qsTr(" i/s    ·    ")+bar.info.tracks+qsTr(" piste")+(bar.info.tracks===1?"":"s"):"") }
        RangeBar { x: 11; width: parent.width-26; y: 108-controls.compact*.33; trimmable: false }
        Txt { x: 2; cy: controls.bottomRow; text: ink.clock(deck.position,false)+" / "+ink.clock(deck.duration,false); mono: true; tone: ink.accent; weight: 600; px: deck.duration>3599999?12:15 }
        Item {
            id: actions
            x: Math.max(144,parent.width-624); width: parent.width-x; height: 40; y: controls.bottomRow-21
            readonly property real shrink: width/624
            Btn { x: 0; width: 140*actions.shrink; text: qsTr("Signets"); icon: "flag"; variant: 2
                  tip: ink.tip(qsTr("Signets du clip"),"flag","B",qsTr("Consulter ou nommer un signet dans le montage.")); onClicked: bar.action("marks") }
            Btn { x: 152*actions.shrink; width: 121*actions.shrink; text: qsTr("Classer"); icon: "tag"; variant: 3; onClicked: bar.action("classify") }
            Btn { x: 284*actions.shrink; width: 149*actions.shrink; text: qsTr("Partager"); icon: "share"; tip: qsTr("Préparer une copie locale ou envoyer le clip en ligne."); onClicked: bar.action("publish") }
            Btn { x: 447*actions.shrink; width: 177*actions.shrink; text: qsTr("Montage"); icon: "editclip"; variant: 1; tip: ink.tip(qsTr("Ouvrir le montage"),"editclip",qsTr("Entrée")); onClicked: bar.action("open") }
        }
    }
    Hit {
        id: resize
        objectName: "resizeReview"
        anchors.fill: undefined
        x: 5; y: -5; width: parent.width-10; height: 14
        property real origin
        property real startHeight
        cursorShape: Qt.SizeVerCursor
        keyboard: false
        tip: ink.tip(qsTr("Redimensionner l’aperçu"),"","",qsTr("Faites glisser la bordure. Un double-clic rétablit la hauteur d’origine."))
        onPressed: mouse=>{ origin=mapToItem(ui,mouse.x,mouse.y).y; startHeight=bar.height }
        onPositionChanged: mouse=>{
            if (pressed) ui.reviewHeight=Math.min(bar.maximum,Math.max(215,startHeight+origin-mapToItem(ui,mouse.x,mouse.y).y))
        }
        onDoubleClicked: ui.reviewHeight=273
        Rectangle {
            x: (parent.width-width)/2; y: 4; width: 78; height: 4; radius: 2; color: ink.accent
            opacity: resize.pressed?1:resize.hover?.64:0
            Behavior on opacity { NumberAnimation { duration: ink.ms(135) } }
        }
    }
}
