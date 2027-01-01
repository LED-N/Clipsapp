import QtQuick

// Freeze only the outgoing page, once, between pointer down and click.
// Never keep a second page, player or texture running after the transition.
Loader {
    id: snapshot
    required property Item pageItem
    property int destination: -1
    property bool frozen: false
    property bool fading: false
    active: false
    enabled: false
    opacity: fading ? Math.max(0,1-pageItem.opacity) : .005
    readonly property real startOpacity: fading ? .065 : ink.reduced ? .83 : .62
    function prepare(dest) {
        release()
        if (!ink.animate || studio.software || !studio.visible || !pageItem.visible || ui.modal || ui.fullscreen) return
        destination=dest
        active=true
        cleanup.restart()
    }
    function fade(dest) {
        if (!active || !frozen || fading || dest!==destination || !ink.animate) { release(); return }
        fading=true
        cleanup.restart()
    }
    function cancel() { if (active && !fading) release() }
    function release() {
        cleanup.stop()
        active=false
        destination=-1
        frozen=false
        fading=false
    }
    Timer { id: cleanup; interval: 800; onTriggered: snapshot.release() }
    sourceComponent: ShaderEffectSource {
        sourceItem: snapshot.pageItem
        live: false
        smooth: true
        // At most a single 8 MiB GPU image, also on high DPI monitors.
        readonly property real ratio: Math.min(screenDpr,1920/Math.max(1,width),1080/Math.max(1,height))
        readonly property real screenDpr: Screen.devicePixelRatio
        textureSize: Qt.size(Math.max(1,Math.round(width*ratio)),Math.max(1,Math.round(height*ratio)))
        Component.onCompleted: scheduleUpdate()
        onScheduledUpdateCompleted: if (snapshot.item===this && snapshot.active) snapshot.frozen=true
    }
}
