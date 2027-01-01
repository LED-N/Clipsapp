import QtQuick

Item {
    id: crop
    objectName: "cropBox"
    required property real sourceWidth
    required property real sourceHeight
    required property rect bounds
    property real ratio: 0
    property real sx: width/Math.max(1,sourceWidth)
    property real sy: height/Math.max(1,sourceHeight)
    property var preview: null
    readonly property rect area: preview || bounds
    readonly property real bx: area.x*sx
    readonly property real by: area.y*sy
    readonly property real bw: area.width*sx
    readonly property real bh: area.height*sy
    signal applied(rect value)
    function aspect(value) {
        ratio=value
        if (!value) return
        const w=Math.min(sourceWidth,sourceHeight*value)
        applied(Qt.rect((sourceWidth-w)*.5,(sourceHeight-w/value)*.5,w,w/value))
    }
    function reset() { ratio=0; applied(Qt.rect(0,0,sourceWidth,sourceHeight)) }
    function adjust(p,kind,old,origin) {
        const dx=(p.x-origin.x)/sx, dy=(p.y-origin.y)/sy, w=sourceWidth, h=sourceHeight
        if (kind===4)
            return Qt.rect(Math.max(0,Math.min(w-old.width,old.x+dx)),Math.max(0,Math.min(h-old.height,old.y+dy)),old.width,old.height)
        let l=old.x,t=old.y,r=l+old.width,b=t+old.height
        const col=kind%3,row=Math.floor(kind/3)
        if (kind===9) {
            l=Math.max(0,Math.min(w-6,Math.min(origin.x,p.x)/sx)); r=Math.max(l+6,Math.min(w,Math.max(origin.x,p.x)/sx))
            t=Math.max(0,Math.min(h-6,Math.min(origin.y,p.y)/sy)); b=Math.max(t+6,Math.min(h,Math.max(origin.y,p.y)/sy))
        } else {
            if (col===0) l=Math.max(0,Math.min(r-6,l+dx))
            if (col===2) r=Math.max(l+6,Math.min(w,r+dx))
            if (row===0) t=Math.max(0,Math.min(b-6,t+dy))
            if (row===2) b=Math.max(t+6,Math.min(h,b+dy))
        }
        if (ratio>0) {
            let nw=Math.min(col===1?(b-t)*ratio:(r-l),col===0?r:w-l,(row===0?b:h-t)*ratio)
            if (kind===9) nw=Math.min(nw,(b-t)*ratio)
            if (col===0 && kind!==9) l=r-nw
            else r=l+nw
            if (row===0) t=b-nw/ratio
            else b=t+nw/ratio
        }
        return Qt.rect(Math.round(l),Math.round(t),Math.round(r-l),Math.round(b-t))
    }
    Repeater {
        model: [[0,0,crop.width,crop.by],[0,crop.by,crop.bx,crop.bh],[crop.bx+crop.bw,crop.by,crop.width-crop.bx-crop.bw,crop.bh],
                [0,crop.by+crop.bh,crop.width,crop.height-crop.by-crop.bh]]
        Rectangle { required property var modelData; x: modelData[0]; y: modelData[1]; width: modelData[2]; height: modelData[3]; color: "#99060b10" }
    }
    Rectangle {
        x: crop.bx; y: crop.by; width: crop.bw; height: crop.bh; color: "transparent"; border.color: ink.accent; border.width: 2
        Repeater {
            model: 4
            Rectangle {
                required property int index
                x: index<2?parent.width*(index+1)/3:0; y: index<2?0:parent.height*(index-1)/3
                width: index<2?1:parent.width; height: index<2?parent.height:1; color: "#6dffffff"
            }
        }
        Repeater {
            model: 9
            Rectangle {
                required property int index
                visible: index!==4
                x: (parent.width-width)*(index%3)/2; y: (parent.height-height)*Math.floor(index/3)/2
                width: 10; height: 10; radius: 2; color: ink.text
            }
        }
    }
    MouseArea {
        id: drag
        anchors.fill: parent; hoverEnabled: true
        property int kind: -1
        property point origin
        property rect before
        function part(x,y) {
            if (x<crop.bx-8 || y<crop.by-8 || x>crop.bx+crop.bw+8 || y>crop.by+crop.bh+8) return 9
            const col=x<crop.bx+14?0:x>crop.bx+crop.bw-14?2:1, row=y<crop.by+14?0:y>crop.by+crop.bh-14?2:1
            if (col===1 && row===1 && crop.area.width===crop.sourceWidth && crop.area.height===crop.sourceHeight) return 9
            return col+row*3
        }
        cursorShape: [Qt.SizeFDiagCursor,Qt.SizeVerCursor,Qt.SizeBDiagCursor,Qt.SizeHorCursor,Qt.SizeAllCursor,
                      Qt.SizeHorCursor,Qt.SizeBDiagCursor,Qt.SizeVerCursor,Qt.SizeFDiagCursor,Qt.CrossCursor][pressed&&kind>=0?kind:part(mouseX,mouseY)]
        onPressed: mouse=>{ origin=Qt.point(mouse.x,mouse.y); before=crop.bounds; kind=part(mouse.x,mouse.y) }
        onPositionChanged: mouse=>{ if (pressed) crop.preview=crop.adjust(Qt.point(mouse.x,mouse.y),kind,before,origin) }
        onReleased: {
            if (crop.preview && crop.preview.width>=4 && crop.preview.height>=4) crop.applied(crop.preview)
            crop.preview=null; kind=-1
        }
        onCanceled: { crop.preview=null; kind=-1 }
    }
}
