import QtQuick

Item {
    id: imageBox
    property url source
    property alias status: image.status
    property alias cache: image.cache
    property alias sourceSize: image.sourceSize
    property alias asynchronous: image.asynchronous
    property alias retain: image.retainWhileLoading
    property real radius: 12
    property real zoom: 1
    property bool contain: false
    readonly property real ratio: image.implicitWidth/Math.max(1,image.implicitHeight)
    readonly property real boxRatio: width/Math.max(1,height)
    readonly property bool useShader: !studio.software && radius>0 && !contain
    readonly property bool mask: studio.software && radius>0 && !contain && width>0 && height>0
    clip: true
    Image {
        id: image
        visible: !imageBox.useShader
        anchors.fill: parent
        asynchronous: imageBox.source.toString().startsWith("file:")
        source: imageBox.mask ? studio.cornerSource(imageBox.source,imageBox.boxRatio,imageBox.radius/height,imageBox.zoom) : imageBox.source
        smooth: true
        autoTransform: true
        fillMode: imageBox.contain ? Image.PreserveAspectFit : imageBox.useShader || imageBox.mask ? Image.Stretch : Image.PreserveAspectCrop
    }
    ShaderEffect {
        anchors.fill: parent
        visible: imageBox.useShader && image.status===Image.Ready
        property variant source: image
        property vector2d dimensions: Qt.vector2d(width,height)
        property real corner: imageBox.radius
        property vector2d fit: Qt.vector2d(Math.min(1,imageBox.boxRatio/Math.max(.001,imageBox.ratio))/imageBox.zoom,
                                          Math.min(1,imageBox.ratio/Math.max(.001,imageBox.boxRatio))/imageBox.zoom)
        fragmentShader: "qrc:/Studio/round.frag.qsb"
    }
}
