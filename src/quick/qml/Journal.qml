import QtQuick

Item {
    id: journal
    objectName: "journal"
    readonly property var versions: studio.versions
    readonly property int installed: Math.max(0,versions.indexOf(studio.version))
    property int current: installed
    readonly property var release: studio.release(current)
    readonly property var sections: release.groups||[]
    property int section: preferred()
    readonly property var group: sections[section]||{}
    readonly property var rows: group.rows||[]
    readonly property bool fixes: (group.kind||group.name||"").startsWith("Correction")
    readonly property string rowLabel: fixes?qsTr("Correction"):(group.kind||group.name||"").startsWith("Amélioration")?qsTr("Amélioration"):
                                      (group.kind||group.name||"").startsWith("Nouveauté")?qsTr("Nouveauté"):"Note"
    // Paginate the actual text after layout. Resizing keeps the first visible
    // entry on screen even when lines wrap differently on the new display.
    property int anchorRow: 0
    property var starts: [0]
    readonly property int pages: starts.length
    readonly property int part: Math.max(0,starts.filter(i=>i<=anchorRow).length-1)
    readonly property int startRow: starts[part]||0
    readonly property int endRow: starts[part+1]??rows.length
    readonly property int budget: Math.max(70,height-body.y-8-detail.y-notes.y-38)
    onBudgetChanged: Qt.callLater(paginate)
    function paginate() {
        let start=[0], used=0
        for (let i=0; i<entries.count; ++i) {
            const row=entries.itemAt(i)
            if (!row) return
            if (used && used+row.height>budget) {
                start.push(i)
                used=0
            }
            used+=row.height
        }
        starts=start
    }
    readonly property bool highlights: release.version==="1.0.0"
    readonly property var news: [
        ["flag",qsTr("Signets nommés"),qsTr("Donnez un nom aux moments à retrouver dans le montage."),3,5,qsTr("Ouvrir les signets")],
        ["pad",qsTr("Raccourcis manette"),qsTr("Un bouton ou un combo pour vos clips et vos captures."),8,0,qsTr("Configurer la manette")],
        ["palette",qsTr("Vos couleurs"),qsTr("Créez un thème, enregistrez-le et partagez-le par code."),9,0,qsTr("Voir les thèmes")]]
    function preferred() {
        if (highlights) return 0
        const i=sections.findIndex(g=>(g.kind||g.name).startsWith("Amélioration"))
        return Math.max(0,i)
    }
    function select(i) {
        if (i===current) return
        current=i; section=preferred(); anchorRow=0; body.contentY=0
        story.restart()
    }
    function change(i,page=0) {
        anchorRow=i===section?(starts[page]||0):0
        section=i
        // Only the notes change. Keep the header and the scroll position stable.
        paginate()
    }
    function action(dest,sub=0) {
        if (dest===3) {
            if (!clips.single && clips.at(0)) clips.select(clips.at(0).path)
            if (!clips.single) {
                ui.go(0)
                studio.notice(qsTr("Ouvrir le montage"),qsTr("Double-cliquez sur un clip de la bibliothèque."),"editclip")
            } else ui.go(3,sub)
        } else if (dest>=6 && dest<=10) ui.go(6,dest-6)
        else ui.go(dest)
    }
    Rectangle {
        width: 263; height: parent.height; color: ink.soft
        Hairline { x: 262; height: parent.height }
        Txt { x: 29; cy: 62; px: 25; weight: 700; text: "Versions" }
        Txt { x: 29; cy: 129; small: true; text: qsTr("Sur ce PC") }
        Hairline { x: 29; y: 226; width: 205 }
        Txt { x: 29; cy: 256; small: true; text: qsTr("Précédentes") }
        Flickable {
            id: versionsList
            x: 7; y: 281; width: 249; height: parent.height-y-122
            contentHeight: 66*Math.max(0,journal.versions.length-1)
            clip: true; boundsBehavior: Flickable.StopAtBounds
            SlidingFill { x: 8; width: 233; height: 50; radius: 12; target: journal.current===journal.installed?-1:8+66*(journal.current-(journal.current>journal.installed?1:0)) }
            Repeater {
                model: journal.versions
                delegate: Btn {
                    required property int index
                    required property string modelData
                    objectName: "release-"+modelData
                    visible: index!==journal.installed
                    x: 8; width: 233; height: 50; cy: 33+66*(index-(index>journal.installed?1:0))
                    alignLeft: true; inset: 19; icon: "history"; glyphSize: 18; px: 17; text: "v"+modelData
                    variant: 3; radius: 12; tone: index===journal.current?ink.accent:ink.text
                    onClicked: journal.select(index)
                    Glyph { visible: parent.index===journal.current; name: "next"; cx: parent.width-29; cy: 25; d: 17; tone: ink.accent }
                }
            }
        }
        ScrollThumb { view: versionsList }
        Btn {
            x: 15; width: 233; height: 50; cy: 178; radius: 12
            objectName: "activeRelease"
            text: "v"+studio.version; icon: "ok"; glyphSize: 18; px: 17; alignLeft: true; inset: 19
            variant: journal.installed===journal.current?2:3
            onClicked: journal.select(journal.installed)
            Badge { x: 120; cy: 25; text: qsTr("Installée"); tone: ink.live; color: ink.mix(ink.bg,ink.live,.1) }
        }
        Btn { x: 24; width: 211; height: 44; cy: parent.height-61; text: qsTr("Retour aux clips"); icon: "back"; onClicked: ui.go(0) }
    }
    Item {
        x: 305; width: parent.width-x-41; height: parent.height
        Txt { cy: 61; text: qsTr("Journal des versions"); px: 34; weight: 700 }
        Badge { x: 351; cy: 61; text: "v"+(journal.release.version||studio.version) }
        Txt { x: 466; cy: 61; width: parent.width-555; px: 15; tone: ink.accent; visible: !!studio.updatedFrom && journal.current===journal.installed
            text: qsTr("Mise à jour installée depuis la version ")+studio.updatedFrom }
        Btn { x: parent.width-44; cy: 61; height: 36; icon: "x"; tip: ink.tip(qsTr("Fermer le journal"),"x",qsTr("Échap")); onClicked: ui.go(-1) }
        Flickable {
            id: body
            x: -1; y: 112; width: parent.width+22; height: parent.height-y-12
            clip: true; boundsBehavior: Flickable.StopAtBounds; contentHeight: detail.y+detail.height+26
            flickableDirection: Flickable.VerticalFlick
            Item {
                id: storyContent
                x: 1; y: 8; width: parent.width-21; height: body.contentHeight
                JournalHero {
                    width: parent.width; height: 268
                    release: journal.release
                    onAction: journal.action(journal.release.target)
                }
                Repeater {
                    model: journal.highlights?journal.news.length:0
                    delegate: Panel {
                        id: feature
                        objectName: "news-"+index
                        required property int index
                        readonly property var item: journal.news[index]
                        y: 288; x: index*(width+18); width: (storyContent.width-36)/3; height: 110; radius: 14
                        border.color: press.hover?ink.mix(ink.soft,ink.accent,.49):ink.line
                        fill: press.hover?ink.mix(ink.soft,ink.accent,.04):ink.soft
                        scale: press.pressed?1-ink.travel(.023):1
                        Behavior on scale { NumberAnimation { duration: ink.ms(121) } }
                        Glyph { cx: 34; cy: 35; d: 20; name: feature.item[0]; tone: ink.accent }
                        Txt { x: 58; cy: 34; weight: 600; px: 18; text: feature.item[1] }
                        Glyph { cx: parent.width-30; cy: 33; name: "arrow"; d: 16; tone: press.hover?ink.accent:ink.muted }
                        Txt { x: 23; cy: 77; width: parent.width-42; text: feature.item[2]; px: 14; tone: ink.sub; wrapMode: Text.Wrap }
                        Hit { id: press; accessible: feature.item[1]; tip: feature.item[5]; onClicked: journal.action(feature.item[3],feature.item[4]) }
                    }
                }
                Item {
                    id: detail
                    y: journal.highlights?428:302; width: parent.width; height: notes.y+notes.height
                    Row {
                        spacing: 12
                        Repeater {
                            model: journal.sections.length
                            delegate: Btn {
                                required property int index
                                objectName: "section-"+index
                                readonly property var group: journal.sections[index]
                                text: group.name+"   "+group.rows.length; px: 16; inset: 19; cy: 20
                                variant: index===journal.section?2:3
                                onClicked: journal.change(index)
                            }
                        }
                    }
                    Txt { x: parent.width-width-128; cy: 20; px: 14; mono: true; tone: ink.muted; text: (journal.part+1)+" / "+journal.pages; visible: journal.pages>1 }
                    Btn { objectName: "previousNotes"; x: parent.width-96; cy: 20; icon: "prev"; height: 36; glyphSize: 17; tip: qsTr("Page précédente"); visible: journal.pages>1
                        available: journal.part>0; onClicked: journal.change(journal.section,journal.part-1) }
                    Btn { objectName: "nextNotes"; x: parent.width-39; cy: 20; icon: "next"; height: 36; glyphSize: 17; tip: qsTr("Page suivante"); visible: journal.pages>1
                        available: journal.part+1<journal.pages; onClicked: journal.change(journal.section,journal.part+1) }
                    Column {
                        id: notes
                        y: 56; width: parent.width
                        Repeater {
                            id: entries
                            model: journal.rows
                            onItemAdded: Qt.callLater(journal.paginate)
                            onCountChanged: Qt.callLater(journal.paginate)
                            delegate: Item {
                                id: note
                                required property var modelData
                                required property int index
                                objectName: "note-"+index
                                visible: index>=journal.startRow && index<journal.endRow
                                width: notes.width
                                height: Math.max(67,Math.max(subject.lineCount,content.lineCount)*22+26)
                                onHeightChanged: Qt.callLater(journal.paginate)
                                Hairline { width: parent.width }
                                Txt { id: subject; x: 15; cy: parent.height/2; width: 217; px: 16; weight: 600; text: note.modelData.head; wrapMode: Text.Wrap; lineHeight: 1.14 }
                                Glyph { name: journal.fixes?"check":"plus"; cx: 27; cy: parent.height/2; d: 18; visible: !note.modelData.head; tone: journal.fixes?ink.live:ink.accent }
                                Txt { x: 52; cy: parent.height/2; text: journal.rowLabel; tone: ink.sub; weight: 600; visible: !note.modelData.head }
                                Txt { id: content; x: 255; cy: parent.height/2; width: parent.width-x-26; tone: ink.sub; text: note.modelData.body; wrapMode: Text.Wrap; lineHeight: 1.12 }
                            }
                        }
                        Hairline { width: parent.width }
                    }
                }
            }
        }
        ScrollThumb { view: body }
        ParallelAnimation {
            id: story
            NumberAnimation { target: storyContent; property: "opacity"; from: ink.animate?.135:1; to: 1; duration: ink.ms(205); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
            NumberAnimation { target: storyContent; property: "y"; from: 8+ink.travel(10); to: 8; duration: ink.ms(205); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.curve }
        }
    }
}
