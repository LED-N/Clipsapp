import QtQuick

Btn {
    id: choice
    property var options: []
    property int current: -1
    property string empty: qsTr("Choisir…")
    property real menuWidth: width
    signal picked(int index)
    alignLeft: true
    caret: true
    text: current>=0 && current<options.length ? (typeof options[current]==="string"?options[current]:options[current].text||empty) : empty
    onClicked: {
        const items=[]
        for (let i=0;i<options.length;++i) {
            let item=options[i]
            const spec=typeof item==="string"?{text:item}:Object.assign({},item)
            spec.checked=i===current
            items.push(spec)
        }
        ui.menu(choice,items,i=>choice.picked(i),menuWidth)
    }
}
