import QtQuick

QtObject {
    id: paletteSource
    // Share the two stops across the primary actions of this window.
    readonly property Gradient buttonRamp: Gradient {
        orientation: Gradient.Horizontal
        GradientStop { position: 0; color: paletteSource.accent }
        GradientStop { position: 1; color: paletteSource.duo }
    }
    readonly property var palette: studio.palette
    readonly property int style: palette.style
    readonly property color bg: palette.background
    readonly property color accent: palette.accent
    readonly property color text: palette.text
    readonly property color end: palette.end
    readonly property color duo: palette.duo
    readonly property int angle: palette.angle
    readonly property bool buttons: palette.buttons
    readonly property bool landscape: palette.landscape
    readonly property color soft: mix(mix(bg,accent,[.007,.054,.035][style]),text,[.04,.035,.025][style])
    readonly property color pan: mix(soft,text,.039)
    readonly property color hover: mix(soft,text,.075)
    readonly property color line: mix(soft,text,[.08,.109,.063][style])
    readonly property color border: mix(bg,text,.223)
    readonly property color sub: mix(bg,text,.755)
    readonly property color muted: mix(bg,text,.625)
    readonly property color quiet: mix(bg,text,.48)
    readonly property color tint: mix(bg,accent,.17)
    readonly property color live: "#61e3ba"
    readonly property color red: "#ff8d8e"
    readonly property color gold: "#f0c46c"
    readonly property color on: accent.r*.299 + accent.g*.587 + accent.b*.114 > .5725 ? "#101016" : "white"
    readonly property int panel: [16,22,12][style]
    readonly property int radius: [10,14,8][style]
    readonly property var tracks: ["#69e1bc","#8fb7ff","#c99bf4","#f1b878","#f38aa9","#78dceb"]
    readonly property var curve: [0.2,0.82,0.22,1,1,1]
    readonly property var spring: [0.18,0.84,0.26,1.1,1,1]
    readonly property int motion: studio.motion
    readonly property bool reduced: motion === 2
    readonly property bool animate: motion !== 3
    function ms(t) { return !animate ? 0 : reduced ? Math.min(115,Math.round(t*.48)) : t }
    function travel(t) { return animate && !reduced ? t : 0 }
    function alpha(c: color, opacity: real): color { return Qt.rgba(c.r,c.g,c.b,opacity) }
    function mix(a: color,b: color,t: real): color {
        return Qt.rgba(a.r+(b.r-a.r)*t,a.g+(b.g-a.g)*t,a.b+(b.b-a.b)*t,1)
    }
    function track(i) { return tracks[(i+tracks.length)%tracks.length] }
    function hex(c: color): string { return c.toString().slice(-6) }
    function land(p) {
        return "image://art/land/"+p.style+"/"+hex(p.background)+"/"+hex(p.accent)+"/"+hex(p.end)+"/"+hex(p.duo)+"/"+p.angle
    }
    function clock(ms, precise) {
        ms = Math.max(0,Math.floor(ms||0))
        const two = n => ("0"+Math.floor(n)).slice(-2)
        return (ms>=3600000?two(ms/3600000)+":":"")+two(ms/60000%60)+":"+two(ms/1000%60)+(precise?"."+two(ms/10%100):"")
    }
    function duration(ms) { return ms >= 60000 ? clock(ms,false) : (Math.round(ms/100)/10).toString().replace(".",i18n.english?".":",")+" s" }
    function bytes(n) {
        if (n<1000) return Math.round(n)+qsTr(" o")
        const d=n>=1e9?1e9:n>=1e6?1e6:1000
        return (Math.round(n/d*10)/10).toString().replace(".",i18n.english?".":",")+(d===1e9?qsTr(" Go"):d===1e6?qsTr(" Mo"):qsTr(" Ko"))
    }
    function shortcut(value) { return (value||"").replace("Print",qsTr("Impr. écran")).replace(/\+(?=.)/g," + ") }
    function captureTip(index,title,icon,key,detail="") {
        const blocked=key && prefs.keyConflicts[index]===key
        if (blocked) return tip(title,icon,"",qsTr("Le raccourci %1 est indisponible. Ce bouton reste utilisable.").arg(shortcut(key)))
        return tip(title,icon,shortcut(key),detail)
    }
    function tip(title, icon="", key="", detail="", lines=[]) {
        return { title:title, icon:icon, key:key, detail:detail, lines:lines }
    }
}
