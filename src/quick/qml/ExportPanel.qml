import QtQuick

DialogFrame {
    id: dialog
    objectName: "local-export"
    title: qsTr("Exporter en local")
    panelWidth: 703; panelHeight: 746; drawer: true
    property int kind: 0
    property int quality: 0
    readonly property int audioFormat: ui.audioExportFormat
    property int mix: deck.editing.separate?1:0
    property bool exact: true
    readonly property var calc: work.plan(kind,quality,exact,audioFormat)
    property string baseName: calc.name||""
    property string folder: calc.folder||""
    readonly property bool adjustment: kind===0 && quality!==2 && !!calc.extra
    readonly property real f: surface.height/746
    readonly property bool valid: !!name.text.trim() && folder && deck.ready && (kind!==2 || calc.sound>0) && (kind!==0 || quality!==1 || calc.light)
    function save() {
        if (!valid || (adjustment && !exact && calc.cuts)) return
        if (work.exportFile(folder,name.text,kind,quality,kind===0?mix:0,exact,audioFormat)) {
            ui.closeSheet()
            ui.openSheet("JobPanel")
        }
    }
    Hairline { x: 34; y: 112*dialog.f; width: parent.width-68 }
    Repeater {
        model: [qsTr("Nom du fichier"),"Format",dialog.kind===2?qsTr("Format audio"):qsTr("Qualité"),dialog.kind===2?qsTr("Sortie"):"Audio",qsTr("Dossier")]
        Txt {
            required property string modelData
            required property int index
            x: 34; cy: (169+index*81)*dialog.f; text: modelData; px: 16; weight: 600
        }
    }
    Entry {
        id: name; objectName: "export-name"
        x: 300; cy: 169*dialog.f; width: parent.width-x-38; height: 42; px: 15
        text: dialog.baseName; lengthLimit: 125; onAccepted: dialog.save()
        onEdited: value=>dialog.baseName=value
        input.width: width-73
        Txt { x: parent.width-width-15; cy: parent.height/2; text: dialog.calc.extension||""; tone: ink.sub; weight: 600 }
    }
    Choice {
        x: 300; cy: 250*dialog.f; width: parent.width-x-38; height: 42
        objectName: "export-kind"
        options: [qsTr("Clip vidéo   ·   MP4"),qsTr("Image animée   ·   GIF"),qsTr("Audio seul")]; current: dialog.kind
        onPicked: i=>dialog.kind=i
    }
    Choice {
        x: 300; cy: 331*dialog.f; width: parent.width-x-38; height: 42
        options: [qsTr("Poids d’origine"),{text:qsTr("Allégé"),disabled:!dialog.calc.light,tip:dialog.calc.light?"":qsTr("Pour la vidéo H.264 ou HEVC")},qsTr("Qualité élevée")]
        visible: dialog.kind!==2; current: dialog.kind===0?dialog.quality:-1; enabled: dialog.kind===0; empty: qsTr("480 px   ·   15 i/s")
        onPicked: i=>dialog.quality=i
    }
    AudioFormatChoice {
        objectName: "export-audio-format"; visible: dialog.kind===2
        x: 300; cy: 331*dialog.f; width: parent.width-x-38; height: 42
    }
    Txt {
        visible: dialog.kind===2; x: 300; cy: 412*dialog.f; width: parent.width-x-38
        text: dialog.calc.sound?qsTr("Mixage stéréo   ·   48 kHz"):qsTr("Aucune piste active"); tone: ink.sub; px: 15
    }
    Choice {
        visible: dialog.kind!==2
        x: 300; cy: 412*dialog.f; width: parent.width-x-38; height: 42
        options: [qsTr("Mixage unique"),{text:qsTr("Pistes séparées"),disabled:dialog.calc.sound<2},qsTr("Sans le son")]; current: dialog.kind===1 || !dialog.calc.sound?2:dialog.mix
        enabled: dialog.kind!==1 && !!dialog.calc.sound
        onPicked: i=>dialog.mix=i
    }
    Btn {
        x: 300; cy: 493*dialog.f; width: parent.width-x-38; height: 42; text: dialog.folder; tip: dialog.folder
        caret: true; alignLeft: true
        onClicked: {
            const path=work.folder(dialog.folder)
            if (path) dialog.folder=path
        }
    }
    Item {
        x: 34; y: 529*dialog.f; width: parent.width-72; height: 40; visible: dialog.adjustment
        Toggle { cx: 19; cy: 18; checked: dialog.exact; onFlipped: b=>dialog.exact=b }
        Txt { x: 58; cy: 18; text: qsTr("Coupe à l’image près"); weight: 600 }
        Txt { x: parent.width-width; cy: 18; text: dialog.exact?qsTr("Réencodage si nécessaire"):"+"+ink.duration(dialog.calc.extra)+qsTr(" pour la copie"); tone: dialog.exact?ink.sub:ink.gold }
    }
    Txt {
        x: 34; cy: 594*dialog.f; width: parent.width-72; px: 15; tone: dialog.valid?ink.sub:ink.gold; wrapMode: Text.Wrap
        text: dialog.kind===2 && !dialog.calc.sound?qsTr("Activez au moins une piste sonore."):!dialog.valid?qsTr("Vérifiez le nom du fichier et le format choisi."):
            dialog.adjustment && !dialog.exact && dialog.calc.cuts?qsTr("Une ou plusieurs coupes seraient ignorées. Activez la coupe à l’image près."):
            dialog.kind===2?qsTr("Le fichier audio reprend les coupes, les volumes et les pistes actives du montage. Le clip d’origine est conservé."):
            qsTr("L’export crée un nouveau fichier et garde le clip d’origine.")
    }
    Btn { x: 34; cy: 686*dialog.f; width: 198; height: 50; text: qsTr("Annuler"); onClicked: dialog.dismiss() }
    Btn { objectName: "export-create"; x: parent.width-339; cy: 686*dialog.f; width: 301; height: 50; icon: "check"; text: qsTr("Créer le fichier"); variant: 1; available: dialog.valid && !(dialog.adjustment && !dialog.exact && dialog.calc.cuts); onClicked: dialog.save() }
}
