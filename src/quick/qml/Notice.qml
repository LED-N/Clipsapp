import QtQuick

Panel {
    id: notice
    objectName: "notice"
    property string title
    property string body
    property string icon
    property string action
    property int token
    property bool shown: false
    color: ink.mix(ink.bg,ink.text,.09)
    border.color: ink.border
    visible: opacity>0
    opacity: shown?1:0
    width: Math.max(328,Math.min(620,Math.max(heading.implicitWidth,detail.implicitWidth)+121+(action?act.width+12:0)))
    height: body?Math.max(78,detail.contentHeight+54):58
    y: 10-(shown?0:ink.travel(14))
    Behavior on opacity { NumberAnimation { duration: ink.ms(165) } }
    Behavior on y { NumberAnimation { duration: ink.ms(295); easing.type: Easing.BezierSpline; easing.bezierCurve: ink.spring } }
    Connections {
        target: studio
        function onFilesChanged() {
            if (studio.pendingTrash && notice.icon==="undo") { timeout.stop(); notice.shown=false }
        }
        function onNotified(title,body,icon,action,id) {
            notice.title=title; notice.body=body; notice.icon=icon; notice.action=action; notice.token=id
            notice.shown=true; timeout.restart()
        }
    }
    Timer { id: timeout; interval: notice.action?5600:3350; onTriggered: notice.shown=false }
    HoverHandler { onHoveredChanged: if (hovered) timeout.stop(); else if (notice.shown) timeout.restart() }
    MouseArea { anchors.fill: parent }
    Glyph { cx: 31; cy: parent.height/2; name: notice.icon; tone: name==="warn"||name==="err"?ink.red:ink.accent; d: 23 }
    Txt { id: heading; x: 57; cy: notice.body?25:parent.height/2; width: detail.width; text: notice.title; px: 16; weight: 600 }
    Txt { id: detail; x: 57; y: 40; width: parent.width-111-(notice.action?act.width+12:0); text: notice.body; px: 14; tone: ink.sub; wrapMode: Text.Wrap; maximumLineCount: 6 }
    Btn { id: act; visible: !!notice.action; text: notice.action; x: parent.width-width-50; cy: parent.height/2; variant: 2; onClicked: { notice.shown=false; studio.acceptNotice(notice.token) } }
    Btn { x: parent.width-42; cy: parent.height/2; height: 36; variant: 3; icon: "x"; tip: qsTr("Fermer"); onClicked: notice.shown=false }
}
