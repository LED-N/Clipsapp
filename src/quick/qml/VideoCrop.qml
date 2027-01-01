import QtQuick

Item {
    id: screen
    objectName: "video-crop"
    property rect current: ed.crop
    property int shape: ed.aspect
    readonly property int fw: ed.source.width
    readonly property int fh: ed.source.height
    readonly property real ratio: shape<0?0:ed.aspects[shape]
    readonly property real room: Math.max(448,Math.min(height-283,(width-476)*.5625))
    function set(value) {
        const even=n=>Math.floor(n/2)*2
        let w=Math.max(2,Math.min(fw,even(value.width)))
        let h=Math.max(2,Math.min(fh,even(value.height)))
        let x=Math.max(0,Math.min(fw-w,even(value.x)))
        let y=Math.max(0,Math.min(fh-h,even(value.y)))
        current=Qt.rect(x,y,w,h)
    }
    function aspect(i) {
        shape=i
        if (!ratio) return
        const w=Math.min(fw,fh*ratio),h=w/ratio
        set(Qt.rect((fw-w)/2,(fh-h)/2,w,h))
    }
    function number(i,value) {
        let q=current
        let w=q.width,h=q.height,x=q.x,y=q.y
        if (i===0) { w=value; if (ratio) h=w/ratio }
        if (i===1) { h=value; if (ratio) w=h*ratio }
        if (i===2) x=value
        if (i===3) y=value
        set(Qt.rect(x,y,w,h))
    }
    function apply() { ed.adjust(current); ed.largeCrop=false }
    Btn { objectName: "discardFraming"; x: 30; cy: 75; icon: "back"; tip: qsTr("Revenir sans appliquer"); onClicked: ed.largeCrop=false }
    Txt { x: 91; cy: 75; text: qsTr("Cadrage vidéo"); px: 34; weight: 700 }
    Btn { objectName: "applyFraming"; x: parent.width-289; cy: 75; width: 249; height: 42; text: qsTr("Appliquer le cadrage"); icon: "check"; variant: 1; onClicked: screen.apply() }
    Panel {
        x: 30; y: 130; width: 374; height: screen.room
        Txt { x: 20; cy: 48; text: qsTr("Image de sortie"); px: 22; weight: 700 }
        Choice { objectName: "cropFormat"; x: 20; cy: 118; width: 334; options: [qsTr("Libre"),qsTr("Paysage   ·   16:9"),qsTr("Classique   ·   4:3"),qsTr("Carré   ·   1:1"),"Portrait   ·   9:16"]
                 current: screen.shape+1; onPicked: i=>screen.aspect(i-1) }
        Repeater {
            model: [qsTr("Largeur"),qsTr("Hauteur"),qsTr("Origine X"),qsTr("Origine Y")]
            Item {
                required property int index
                required property string modelData
                readonly property int value: [screen.current.width,screen.current.height,screen.current.x,screen.current.y][index]
                readonly property int limit: [screen.ratio?Math.min(screen.fw,screen.fh*screen.ratio):screen.fw,
                    screen.ratio?Math.min(screen.fh,screen.fw/screen.ratio):screen.fh,screen.fw-screen.current.width,screen.fh-screen.current.height][index]
                x: 23; y: 175+index*Math.min(66,(screen.room-277)/3); width: 331; height: 40
                Txt { cy: 20; text: parent.modelData; tone: ink.sub; px: 16 }
                Btn { x: 148; cy: 20; width: 183; text: parent.value+" px"; caret: true; alignLeft: true
                    onClicked: {
                        const row=parent.index
                        ui.openSheet("NumberPanel",{title:parent.modelData,number:parent.value,low:row<2?2:0,high:parent.limit,units:"px",callback:n=>screen.number(row,n)})
                    }
                }
            }
        }
        Btn { x: 20; cy: parent.height-52; width: 334; text: qsTr("Rétablir l’image"); icon: "refresh"; onClicked: { screen.shape=-1; screen.set(Qt.rect(0,0,screen.fw,screen.fh)) } }
    }
    FilmSurface {
        id: film
        x: 434; y: 130; width: screen.width-x-42; height: screen.room; media: ed.media; radius: 11
        Component.onCompleted: deck.fit(Math.round(width*ui.scale*Screen.devicePixelRatio),Math.round(height*ui.scale*Screen.devicePixelRatio))
        CropBox {
            anchors.centerIn: parent
            width: Math.min(film.width,film.height*screen.fw/Math.max(1,screen.fh))
            height: Math.min(film.height,film.width*screen.fh/Math.max(1,screen.fw))
            sourceWidth: Math.max(1,screen.fw); sourceHeight: Math.max(1,screen.fh)
            ratio: screen.ratio; bounds: screen.current; onApplied: r=>screen.set(r)
        }
    }
    RangeBar {
        x: 39; y: screen.room+166; width: parent.width-88; showTimes: true
        Txt { visible: deck.begin>deck.duration*.05; cy: 65; mono: true; tone: ink.sub; text: "00:00"; px: 13 }
        Txt { visible: deck.end<deck.duration*.95; x: parent.width-width; cy: 65; mono: true; tone: ink.sub; text: ink.clock(deck.duration,false); px: 13 }
    }
    Shortcut { sequence: "Return"; enabled: !ui.modal && !ui.menuOpen; onActivated: screen.apply() }
}
