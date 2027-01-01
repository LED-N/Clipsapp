import QtQuick

DialogFrame {
    id: pane
    objectName: "quickCut"
    title: qsTr("Coupe rapide")
    subtitle: qsTr("Saisissez des secondes ou un temps au format 00:00,000.")
    panelWidth: 596; panelHeight: 470
    property string original
    property bool useBookmark: false
    property real playhead
    property int choice: -1
    readonly property real edge: deck.omit?50:0
    readonly property real start: parse(first.text)
    readonly property real end: parse(last.text)
    readonly property bool same: deck.path===original && deck.ready
    readonly property bool valid: same && start>=edge && end<=deck.duration-edge && end-start>=50
    readonly property var pin: deck.marks.reduce((best,p)=>!best || Math.abs(p.time-playhead)<Math.abs(best.time-playhead)?p:best,null)
    readonly property var spans: [6,12,20,30,60]
    function format(value) {
        return ink.clock(value,false)+(i18n.english?".":",")+("00"+(value%1000)).slice(-3)
    }
    function parse(value) {
        let v=value.trim().replace(",",".")
        if (!/^(?:\d{1,4}:)?(?:\d{1,2}:)?\d{1,8}(?:\.\d{1,3})?$/.test(v)) return -1
        const parts=v.split(":")
        let total=0
        for (let i=0;i<parts.length;i++) {
            const n=Number(parts[i])
            if (i && n>=60) return -1
            total=total*60+n
        }
        return Math.round(total*1000)
    }
    function around(i) {
        choice=i
        const duration=Math.min(deck.duration-2*edge,1000*spans[i])
        const centre=useBookmark && pin?pin.time:playhead
        const t=Math.max(edge,Math.min(deck.duration-duration-edge,Math.round(centre-duration/2)))
        first.text=format(t); last.text=format(t+duration)
    }
    function apply() {
        if (!valid) return
        deck.settle()
        deck.range(start,end)
        deck.settle()
        deck.seek(start)
        finish()
    }
    Component.onCompleted: {
        original=deck.path; playhead=deck.position
        first.text=format(deck.begin); last.text=format(deck.end)
        first.edit()
    }
    Txt { x: 33; cy: 125; weight: 600; text: qsTr("Début") }
    Txt { x: 310; cy: 125; weight: 600; text: qsTr("Fin") }
    Entry {
        id: first; objectName: "cutBegin"; x: 33; cy: 167; width: 252; height: 45; mono: true; px: 18; lengthLimit: 16
        invalid: pane.start<pane.edge || pane.start>=deck.duration-pane.edge
        onEdited: pane.choice=-1
        onAccepted: last.edit()
    }
    Entry {
        id: last; objectName: "cutEnd"; x: 310; cy: 167; width: 252; height: 45; mono: true; px: 18; lengthLimit: 16
        invalid: pane.end<pane.start+50 || pane.end>deck.duration-pane.edge
        onEdited: pane.choice=-1
        onAccepted: pane.apply()
    }
    Txt {
        x: 33; cy: 219; width: parent.width-66; tone: pane.valid?ink.accent:ink.red
        text: !pane.same?qsTr("Le clip a changé. Fermez ce panneau et vérifiez la sélection."):
              !pane.valid?qsTr("Prévoyez au moins 50 ms entre les deux bornes, dans la durée du clip."):
              (deck.omit?qsTr("Passage retiré   "):qsTr("Extrait   "))+pane.format(pane.end-pane.start)+"   /   "+pane.format(deck.duration)
    }
    Segment {
        x: 33; cy: 278; height: 39; width: parent.width-67; current: pane.useBookmark?1:0
        labels: [qsTr("Autour du curseur"),qsTr("Autour du signet")]
        tips: [qsTr("Position du lecteur au début de la coupe"),pane.pin?(pane.pin.label||qsTr("Signet le plus proche"))+"   ·   "+pane.pin.clock:qsTr("Aucun signet dans ce clip")]
        onPicked: i=>{
            if (i && !pane.pin) { studio.notice(qsTr("Ce clip n’a pas de signet"),qsTr("Ajoutez un signet dans le montage avec B."),"flag"); return }
            pane.useBookmark=!!i
            pane.around(pane.choice<0?1:pane.choice)
        }
    }
    Repeater {
        model: pane.spans
        Btn {
            required property int index
            required property int modelData
            x: 33+index*108; cy: 340; width: 97; height: 38
            text: modelData+" s"; variant: pane.choice===index?2:0
            tip: ink.tip(qsTr("Centrer l’extrait"),"cut","",qsTr("La durée est limitée à celle du clip."))
            onClicked: pane.around(index)
        }
    }
    Hairline { x: 32; y: 380; width: parent.width-64 }
    Btn { x: 32; cy: 424; width: 140; text: qsTr("Durée totale"); icon: "reset"; variant: 3; visible: !deck.omit
        onClicked: { first.text=pane.format(0); last.text=pane.format(deck.duration); pane.choice=-1 } }
    Btn { x: 264; cy: 424; width: 133; text: qsTr("Annuler"); onClicked: pane.dismiss() }
    Btn { x: 410; cy: 424; width: 152; text: qsTr("Appliquer"); icon: "check"; objectName: "cutApply"
          variant: 1; available: pane.valid; onClicked: pane.apply() }
}
