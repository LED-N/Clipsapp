import QtQuick

Rectangle {
    id: frame
    property var media: null
    property var info: media ? media.details : ({})
    property real zoom: 1
    property bool icon: true
    radius: 12
    color: ink.mix(ink.bg,ink.text,.028)
    property var watched
    function watch() {
        const next=visible?media:null
        if (next===watched) return
        if (watched) watched.watch(false)
        watched=next
        if (next) next.watch(true)
    }
    function requireImage() { if (visible && media && !info.thumbnail && !info.failed) media.request() }
    onVisibleChanged: watch()
    onMediaChanged: watch()
    Component.onCompleted: watch()
    Component.onDestruction: if (watched) watched.watch(false)
    Connections {
        target: frame.media
        function onChanged() { frame.requireImage() }
    }
    Glyph { visible: frame.icon && cover.status!==Image.Ready; anchors.centerIn: parent; name: frame.info.failed?"warn":"film"; tone: ink.quiet; d: Math.min(24,frame.height*.52) }
    RoundedImage {
        id: cover; anchors.fill: parent; radius: frame.radius
        source: frame.info.thumbnail||""
        zoom: frame.zoom
        onStatusChanged: if (status===Image.Error && frame.media) frame.media.request(true)
    }
}
