import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LyraReader 1.0

Dialog {
    id: panel
    objectName: "fileReductionDialog"
    required property var app
    property var owner: null
    property var generation
    property int choice: 1
    property var request: null
    property var saving: null
    property var preview: null
    property var measurements: ({})
    property string failure: ""
    readonly property bool current: !!owner && owner === app.currentReader && !owner.loading
                                    && generation === owner.documentGeneration
    readonly property bool dirty: current && owner.hasUnsavedChanges
    readonly property bool smaller: !!preview && preview.reduced < preview.original
    readonly property var presets: [
        {key:"lossless", name:qsTr("Lossless"), detail:qsTr("Remove duplicate images without reducing image quality.")},
        {key:"high", name:qsTr("High"), detail:qsTr("Up to 300 ppi for printing and detailed figures.")},
        {key:"medium", name:qsTr("Medium"), detail:qsTr("Up to 150 ppi for everyday reading and sharing.")},
        {key:"low", name:qsTr("Low"), detail:qsTr("Up to 72 ppi for smaller files. Fine details may blur.")}
    ]
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    focus: true
    title: qsTr("Reduce File Size")
    width: Math.min(478, parent.width - 32)
    height: Math.min(implicitHeight, parent.height - 32)
    closePolicy: saving || picker.visible ? Popup.NoAutoClose : Popup.CloseOnEscape

    function begin(reader) {
        owner = reader
        generation = reader.documentGeneration
        choice = 1
        measurements = {}
        failure = ""
        open()
        schedule()
    }
    function schedule() {
        delay.stop()
        preview = null
        request = null
        failure = ""
        if (current && !dirty) delay.restart()
    }
    function choose(index) {
        if (!current || dirty || saving || picker.visible || index === choice) return
        choice = index
        schedule()
    }
    function writeCopy(url) {
        if (!current || dirty || !smaller || saving) return
        const path = app.session.localPath(url)
        if (!path.length) {
            failure = qsTr("Choose a local PDF file.")
            return
        }
        failure = ""
        saving = owner.submit("save_reduced_copy", {ticket:preview.ticket, destination:path})
    }
    onCurrentChanged: if (visible && !current && !saving) close()
    onDirtyChanged: if (visible && !saving) schedule()
    onAboutToHide: {
        delay.stop()
        picker.close()
        if (owner && owner.documentGeneration === generation && !saving)
            owner.submit("reduction_cancel")
        request = null
        preview = null
        owner = null
        saving = null
    }
    Timer {
        id: delay
        interval: 100
        onTriggered: if (panel.current && !panel.dirty && panel.visible)
            panel.request = panel.owner.submit("reduction_preview", {quality:panel.presets[panel.choice].key})
    }
    Connections {
        target: panel.owner
        function onCommandFinished(id, op, result, error) {
            if (op === "save_reduced_copy" && id === panel.saving) {
                panel.saving = null
                if (!error.length) {
                    if (panel.current) panel.app.operationStatus = qsTr("Saved reduced copy · %1").arg(result.destination)
                    panel.close()
                } else if (!panel.current) panel.close()
                else panel.failure = error
            } else if (op === "reduction_preview" && id === panel.request && panel.current) {
                panel.request = null
                if (error.length) { panel.failure = error; return }
                panel.preview = result
                const sizes = Object.assign({}, panel.measurements)
                sizes[panel.choice] = result
                panel.measurements = sizes
            }
        }
    }
    function formatBytes(bytes) {
        return Qt.locale().formattedDataSize(bytes, 2, Locale.DataSizeSIFormat)
    }
    FileDialogNavigation { id: navigation }
    FileDialog {
        id: picker
        title: qsTr("Save Reduced Copy")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("PDF files (*.pdf)")]
        defaultSuffix: "pdf"
        onAccepted: panel.writeCopy(selectedFile)
    }
    contentItem: ScrollView {
        clip: true
        contentWidth: availableWidth
        ColumnLayout {
            width: parent.width
            spacing: 8
            Label {
                Layout.fillWidth: true
                text: panel.dirty ? qsTr("Save the document changes before reducing its size.")
                    : panel.preview ? qsTr("Original size · %1").arg(panel.formatBytes(panel.preview.original))
                    : qsTr("Choose an image quality for the copy.")
                color: panel.app.colors.textSecondary
                wrapMode: Text.Wrap
            }
            Repeater {
                id: options
                model: panel.presets
                delegate: Button {
                    id: row
                    required property var modelData
                    required property int index
                    objectName: "reductionOption_" + modelData.key
                    readonly property var measured: panel.measurements[index]
                    readonly property bool chosen: index === panel.choice
                    Layout.fillWidth: true
                    padding: 10
                    enabled: !panel.dirty && !panel.saving
                    highlighted: chosen
                    Accessible.name: modelData.name + ". " + modelData.detail + " " + sizeLabel.text
                    Accessible.selected: chosen
                    onClicked: panel.choose(index)
                    Keys.onDownPressed: if (index < options.count - 1) {
                        options.itemAt(index + 1).forceActiveFocus()
                        panel.choose(index + 1)
                    }
                    Keys.onUpPressed: if (index > 0) {
                        options.itemAt(index - 1).forceActiveFocus()
                        panel.choose(index - 1)
                    }
                    background: Rectangle {
                        radius: 6
                        color: row.chosen ? panel.app.colors.selectedBg : row.down ? panel.app.colors.pressedBg
                             : row.hovered ? panel.app.colors.hoverBg : panel.app.colors.panelBg
                        border.width: row.visualFocus ? 2 : 1
                        border.color: row.visualFocus ? panel.app.colors.focusRing : row.chosen
                                      ? panel.app.colors.accentBorder : panel.app.colors.border
                    }
                    contentItem: ColumnLayout {
                        spacing: 3
                        RowLayout {
                            Label {
                                text: (row.chosen ? "✓  " : "") + row.modelData.name
                                font.weight: Font.DemiBold
                                Layout.fillWidth: true
                                color: row.chosen ? panel.app.colors.selectedFg : panel.app.colors.textPrimary
                            }
                            Label {
                                id: sizeLabel
                                text: row.chosen && (panel.request || delay.running) ? qsTr("Calculating…")
                                    : !row.measured ? "" : row.measured.reduced >= row.measured.original
                                    ? qsTr("No reduction") : panel.formatBytes(row.measured.reduced)
                                color: row.chosen ? panel.app.colors.selectedFg : panel.app.colors.textSecondary
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            text: row.modelData.detail
                            color: row.chosen ? panel.app.colors.selectedFg : panel.app.colors.textSecondary
                            wrapMode: Text.Wrap
                            font.pixelSize: 12
                        }
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: panel.app.colors.textPrimary
                text: panel.failure || (panel.smaller
                      ? qsTr("Space saved · %1").arg(panel.formatBytes(panel.preview.original - panel.preview.reduced))
                      : qsTr("The original PDF stays unchanged."))
            }
        }
    }
    footer: DialogButtonBox {
        Button { text: qsTr("Cancel"); enabled: !panel.saving; onClicked: panel.close() }
        Button {
            objectName: "saveReducedCopy"
            text: panel.saving ? qsTr("Saving…") : qsTr("Save a Copy…")
            enabled: panel.current && !panel.dirty && panel.smaller && !panel.saving
            highlighted: true
            onClicked: {
                const path = panel.app.session.localPath(panel.owner.fileUrl)
                const initial = panel.app.session.urlForLocalPath(path.replace(/\.pdf$/i,"") + qsTr(" (reduced).pdf"))
                picker.selectedFile = initial
                picker.open()
                navigation.setSaveName(picker, panel.app.nativeWindow, initial, true)
            }
        }
    }
}
