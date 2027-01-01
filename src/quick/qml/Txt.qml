import QtQuick

Text {
    property int px: 15
    property int weight: 400
    property bool mono: false
    property bool small: false
    property real cy: height/2
    property color tone: small ? ink.muted : ink.text
    y: cy - height/2
    // Align the optical centre of Segoe UI to the reference's baselines.
    topPadding: mono?0:-Math.round(font.pixelSize*.068)
    bottomPadding: -topPadding
    color: tone
    font.family: mono ? "Consolas" : "Segoe UI"
    font.pixelSize: small ? 12 : px
    readonly property bool semibold: !mono && !small && weight>=600 && weight<700 && px>=15
    font.weight: small || semibold ? 700 : weight
    font.capitalization: small ? Font.AllUppercase : Font.MixedCase
    font.letterSpacing: small ? 1.35 : px>26 ? -.85 : semibold ? -.27 : 0
    textFormat: Text.PlainText
    elide: Text.ElideRight
    verticalAlignment: Text.AlignVCenter
    renderType: Text.QtRendering
    font.hintingPreference: Font.PreferNoHinting
}
