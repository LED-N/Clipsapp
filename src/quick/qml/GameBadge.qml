import QtQuick

Item {
    id: badge
    property string name: ""
    property string logo: ""
    property real d: 24
    property real cx: width/2
    property real cy: height/2
    property int value: {
        let v=0
        for (let i=0;i<name.length;++i) v=(v*31+name.charCodeAt(i))%144
        return v
    }
    readonly property string monogram: {
        const parts=name.trim().split(/\s+/).filter(w=>w.length>0)
        if (!parts.length) return "?"
        const count=parts.length<3?parts.length:(d>=25?3:2)
        return parts.slice(0,count).map(w=>w.slice(0,1).toUpperCase()).join("")
    }
    readonly property string folderGlyph: (name==="Non classé" || name===qsTr("Non classé"))?"folder":(name==="Principal" || name==="Main")?"app":""
    width: d; height: d; x: cx-d/2; y: cy-d/2
    Rectangle {
        anchors.fill: parent; radius: badge.d*.235
        visible: !badge.logo || badgeImage.status===Image.Error
        color: badge.folderGlyph?ink.tint:Qt.hsla(((badge.value+41)%144)/144,.49,.28,1)
        Glyph { visible: !!badge.folderGlyph; anchors.centerIn: parent; d: Math.round(badge.d*.6); tone: ink.accent; name: badge.folderGlyph }
        Txt { anchors.centerIn: parent; px: Math.round(badge.d*(badge.monogram.length>2?.35:badge.monogram.length>1?.42:.51))
              tone: "white"; weight: 700; text: badge.folderGlyph?"":badge.monogram }
    }
    RoundedImage {
        id: badgeImage
        visible: !!badge.logo
        anchors.fill: parent
        source: badge.logo
        sourceSize: Qt.size(64,64)
        radius: badge.d*.235
    }
}
