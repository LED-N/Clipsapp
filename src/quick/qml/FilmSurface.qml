import QtQuick
import Clipsapp 1.0

Rectangle {
    id: film
    property var media: null
    property bool match: !!media && deck.path===media.path
    property bool visiblePicture: match && deck.hasFrame
    color: "#090c0e"; radius: 13
    Preview { anchors.fill: parent; media: film.media; radius: film.radius; visible: !film.visiblePicture }
    FrameItem {
        id: video
        anchors.fill: parent
        player: visible?deck:null
        radius: studio.software?film.radius:0
        visible: film.visiblePicture
        layer.enabled: visible && film.radius>0 && !studio.software
        layer.effect: ShaderEffect {
            property vector2d dimensions: Qt.vector2d(film.width,film.height)
            property real corner: film.radius
            property vector2d fit: Qt.vector2d(1,1)
            fragmentShader: "qrc:/Studio/round.frag.qsb"
        }
    }
    Rectangle {
        anchors.fill: parent; visible: film.match && !!deck.error; radius: film.radius; color: "#c7101218"
        Txt { anchors.centerIn: parent; text: qsTr("Lecture indisponible"); weight: 600; tone: ink.text }
        Hit { tip: ink.tip(qsTr("Lecture indisponible"),"warn","",deck.error) }
    }
}
