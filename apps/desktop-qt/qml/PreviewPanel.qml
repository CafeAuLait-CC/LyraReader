import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import LyraReader 1.0

Popup {
    id: panel
    objectName: "referencePreviewPanel"
    required property var app
    required property var controller
    readonly property var preview: controller ? controller.model : ({})
    readonly property bool textPreview: preview.kind === "reference" || preview.kind === "section"
    property real preferredWidth: 520
    property real preferredHeight: 420
    property bool adjusted: false
    property bool manuallySized: false
    property string contentKey: ""
    property string frameKey: ""
    function rememberFrame() {
        if (frameKey && app.session && visible && adjusted)
            app.session.setPreference(frameKey, {x:x, y:y, width:width, height:height});
    }
    function restoreFrame() {
        const frame = frameKey && app.session ? app.session.preference(frameKey, null) : null;
        if (!frame || ![frame.x, frame.y, frame.width, frame.height].every(Number.isFinite)
                || frame.width <= 0 || frame.height <= 0) return false;
        manuallySized = true;
        preferredWidth = Math.max(320, frame.width);
        preferredHeight = Math.max(120, frame.height);
        x = Math.max(12, Math.min(app.width - width - 12, frame.x));
        y = Math.max(12, Math.min(app.height - height - 12, frame.y));
        return true;
    }
    // Layout rounds its assigned width to logical pixels. Keep the source's fractional width
    // while still reserving the card insets and any visible scroll indicator.
    readonly property real liveImageWidth: Math.max(40, availableWidth - 44 - Math.max(0, scroll.width - scroll.availableWidth))
    property real rasterWidth: 496
    readonly property real naturalHeight: previewBody.implicitHeight + titlebar.height + 20 + 8
    // The source already owns these crop dimensions. Fit before opening without
    // creating image items or admitting a raster while the popup is closed.
    readonly property var imageSegments: !textPreview && controller && controller.visible && preview.page !== undefined
        ? controller.imageSegments(rasterWidth, Screen.devicePixelRatio, "original") : []
    readonly property real imageAspect: {
        let total = 0;
        for (let index = 0; index < imageSegments.length; ++index) total += imageSegments[index].aspect;
        return total;
    }
    readonly property real fittedImageHeight: 80 + Math.min(600, Math.max(120,
        imageSegments.length ? width * imageAspect : 320))
    function updateRasterWidth() {
        if (Number.isFinite(liveImageWidth) && liveImageWidth > 0 && Math.abs(liveImageWidth-rasterWidth) > 1)
            rasterWidth = liveImageWidth;
    }
    onLiveImageWidthChanged: updateRasterWidth()
    parent: Overlay.overlay
    width: Math.min(preferredWidth, app.width * .8, app.width - 24)
    height: Math.min(Math.max(120, manuallySized ? preferredHeight : textPreview ? Math.max(preview.kind === "section" ? 160 : 120, naturalHeight) : fittedImageHeight), app.height * .8, app.height - 36)
    padding: 0
    modal: false
    dim: false
    closePolicy: Popup.NoAutoClose
    background: Rectangle {
        color: app.colors.raisedBg
        border.color: app.colors.border
        radius: 12
    }
    function positionNearAnchor() {
        if (!controller)
            return;
        const anchor = controller.anchor;
        x = Math.max(12, Math.min(app.width - width - 12, anchor.x));
        const below = anchor.y + anchor.height + 8;
        y = Math.max(12, Math.min(app.height - height - 12, below + height < app.height - 12 ? below : anchor.y - height - 8));
    }
    Connections {
        target: panel.controller
        function onChanged() {
            if (!controller.visible) {
                panel.frameKey = "";
                panel.close();
                return;
            }
            const key = JSON.stringify(controller.model);
            if (!panel.visible || key !== panel.contentKey) {
                panel.contentKey = key;
                panel.frameKey = typeof controller.figureFrameKey === "function" ? controller.figureFrameKey() : "";
                panel.adjusted = false;
                panel.manuallySized = false;
                panel.preferredWidth = panel.textPreview ? 520 : 560;
                if (!panel.restoreFrame()) panel.positionNearAnchor();
            }
            if (!panel.visible) panel.open();
        }
    }
    onWidthChanged: if (visible)
        x = Math.max(12, Math.min(x, app.width - width - 12))
    onHeightChanged: if (visible)
        y = Math.max(12, Math.min(y, app.height - height - 12))
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 10
        spacing: 8
        Item {
            id: titlebar
            objectName: "previewControls"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.preferredHeight: header.implicitHeight
            activeFocusOnTab: true
            Accessible.role: Accessible.Pane
            Accessible.name: qsTr("Preview controls")
            Accessible.description: qsTr("Press Shift+F10 for additional preview actions.")
            Keys.onPressed: function(event) {
                if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && event.modifiers & Qt.ShiftModifier)) {
                    previewActions.openBelow(titlebar);
                    event.accepted = true;
                }
            }
            DragHandler {
                target: null
                property real startX: 0
                property real startY: 0
                onActiveChanged: if (active) {
                    startX = panel.x;
                    startY = panel.y;
                    panel.adjusted = true;
                } else panel.rememberFrame()
                onActiveTranslationChanged: if (active) {
                    panel.x = Math.max(12, Math.min(app.width - panel.width - 12, startX + activeTranslation.x));
                    panel.y = Math.max(12, Math.min(app.height - panel.height - 12, startY + activeTranslation.y));
                }
            }
            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: previewActions.openBelow(titlebar)
            }
            ColumnLayout {
                id: header
                anchors.left: parent.left
                anchors.right: parent.right
                spacing: 4
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    GridLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        columns: width >= previewTitle.implicitWidth + pageDetails.implicitWidth + 12 ? 2 : 1
                        columnSpacing: 12
                        rowSpacing: 1
                        Label {
                            id: previewTitle
                            objectName: "previewTitle"
                            textFormat: Text.PlainText
                            text: panel.preview.title || ""
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            elide: Text.ElideRight
                            color: app.colors.textPrimary
                            font.pixelSize: 14
                            font.weight: Font.DemiBold
                        }
                        RowLayout {
                            id: pageDetails
                            spacing: 5
                            readonly property int sourcePage: Number.isInteger(panel.preview.from_page) ? panel.preview.from_page : panel.preview.page || 0
                            readonly property bool distinctPages: sourcePage !== panel.preview.page
                            Label {
                                visible: pageDetails.distinctPages
                                text: qsTr("From")
                                textFormat: Text.PlainText
                                font.pixelSize: 11
                                color: app.colors.textSecondary
                            }
                            PreviewPageLink {
                                objectName: "previewSourcePageLink"
                                app: panel.app
                                page: pageDetails.sourcePage
                                visible: pageDetails.distinctPages
                                helpText: qsTr("Back")
                                onActivated: controller.navigatePage(page)
                            }
                            Label {
                                visible: pageDetails.distinctPages
                                text: "·"
                                font.pixelSize: 11
                                color: app.colors.textSecondary
                            }
                            PreviewPageLink {
                                objectName: "previewPageLink"
                                app: panel.app
                                page: panel.preview.page || 0
                                helpText: qsTr("Go to page")
                                onActivated: controller.navigatePage(page)
                            }
                        }
                    }
                    LyraToolButton {
                        objectName: "previewClose"
                        theme: app.colors
                        symbol: "close"
                        text: qsTr("Close preview (Esc)")
                        implicitWidth: 26
                        implicitHeight: 26
                        onClicked: controller.close()
                    }
                }
                Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: app.colors.separator }

            }
        }
        ScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            ColumnLayout {
                id: previewBody
                width: scroll.availableWidth
                spacing: 12
                ColumnLayout {
                    visible: panel.preview.kind === "section"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    spacing: 8
                    TextArea {
                        objectName: "previewSectionHeading"
                        visible: !!panel.preview.section_title
                        text: panel.preview.section_title || ""
                        textFormat: TextEdit.PlainText
                        Layout.fillWidth: true
                        readOnly: true; selectByMouse: true; selectByKeyboard: true
                        wrapMode: TextEdit.Wrap
                        color: app.colors.textPrimary
                        selectionColor: app.colors.selectedBg; selectedTextColor: app.colors.selectedFg
                        font.pixelSize: 18; font.weight: Font.DemiBold
                        padding: 0; leftPadding: 0; rightPadding: 0; topPadding: 0; bottomPadding: 0
                        background: null
                        Accessible.name: qsTr("Section title")
                        Accessible.editable: false
                        Accessible.readOnly: true
                        Keys.onEscapePressed: function(event) {
                            if (app.documentKeysEnabled) app.cancelReadingInteraction();
                            else event.accepted = false;
                        }
                    }
                    TextArea {
                        objectName: "previewSectionReference"
                        visible: !!panel.preview.section_reference
                        text: panel.preview.section_reference || ""
                        textFormat: TextEdit.PlainText
                        Layout.fillWidth: true
                        readOnly: true; selectByMouse: true; selectByKeyboard: true
                        wrapMode: TextEdit.Wrap
                        color: app.colors.textPrimary
                        selectionColor: app.colors.selectedBg; selectedTextColor: app.colors.selectedFg
                        font.pixelSize: 12; font.weight: Font.DemiBold
                        padding: 0; leftPadding: 0; rightPadding: 0; topPadding: 0; bottomPadding: 0
                        background: null
                        Accessible.name: qsTr("Printed section reference")
                        Accessible.editable: false
                        Accessible.readOnly: true
                        Keys.onEscapePressed: function(event) {
                            if (app.documentKeysEnabled) app.cancelReadingInteraction();
                            else event.accepted = false;
                        }
                    }
                    Label {
                        objectName: "previewSectionExplanation"
                        visible: !panel.preview.section_title
                        text: panel.preview.section_reference
                            ? qsTr("No outline entry names this page, so the reference above is the title.")
                            : qsTr("The section title could not be determined.")
                        textFormat: Text.PlainText
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        color: app.colors.textSecondary; font.pixelSize: 11
                    }
                }
                Label {
                    textFormat: Text.PlainText
                    visible: panel.preview.kind === "reference" && !!panel.preview.ambiguous
                    text: panel.preview.resolution_reason || ""
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    wrapMode: Text.Wrap
                    font.pixelSize: 11
                    color: app.colors.textSecondary
                }
                Repeater {
                    model: panel.preview.kind === "reference" ? panel.preview.entries || [] : []
                    RowLayout {
                        id: referenceEntry
                        required property var modelData
                        required property int index
                        readonly property bool hasPage: Number.isInteger(modelData.page) && modelData.page >= 0
                        Layout.fillWidth: true
                        spacing: 6
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 4
                            Button {
                                Layout.fillWidth: true
                                padding: 0
                                text: referenceEntry.modelData.heading || qsTr("Reference")
                                enabled: referenceEntry.hasPage
                                contentItem: Label {
                                    objectName: "referenceEntryHeading" + referenceEntry.index
                                    textFormat: Text.PlainText
                                    text: parent.text
                                    color: referenceEntry.hasPage ? app.colors.accent : app.colors.textPrimary
                                    wrapMode: Text.Wrap
                                    font.pixelSize: 14
                                    font.weight: Font.DemiBold
                                }
                                background: Rectangle {
                                    radius: 3
                                    color: parent.down ? app.colors.pressedBg : parent.hovered ? app.colors.hoverBg : "transparent"
                                    border.width: parent.visualFocus ? 2 : 0
                                    border.color: app.colors.focusRing
                                }
                                onClicked: controller.showEntry(referenceEntry.index)
                            }
                            TextArea {
                                objectName: "referenceEntryText" + referenceEntry.index
                                textFormat: TextEdit.PlainText
                                text: referenceEntry.modelData.text || ""
                                Layout.fillWidth: true
                                readOnly: true
                                Accessible.editable: false
                                Accessible.readOnly: true
                                Keys.onEscapePressed: function(event) {
                                    if (app.documentKeysEnabled) app.cancelReadingInteraction();
                                    else event.accepted = false;
                                }
                                selectByMouse: true
                                selectByKeyboard: true
                                wrapMode: Text.Wrap
                                color: app.colors.textSecondary
                                background: null
                                font.pixelSize: 12
                                font.weight: Font.Normal
                                padding: 0
                                leftPadding: 0
                                rightPadding: 0
                                topPadding: 0
                                bottomPadding: 0
                                Accessible.name: qsTr("Reference %1").arg(referenceEntry.modelData.label)
                            }
                        }
                        LyraToolButton {
                            id: entryCopy
                            objectName: "referenceEntryCopy" + referenceEntry.index
                            property bool confirmed: false
                            Layout.alignment: Qt.AlignTop
                            Layout.preferredWidth: 46
                            Layout.preferredHeight: 22
                            theme: app.colors
                            symbol: confirmed ? "" : "copy"
                            display: confirmed ? AbstractButton.TextOnly : AbstractButton.IconOnly
                            implicitWidth: 46; implicitHeight: 22
                            icon.width: 13; icon.height: 13; icon.color: app.colors.accent
                            font.pixelSize: 11; font.weight: Font.Medium
                            palette.buttonText: app.colors.accent
                            padding: 0
                            text: confirmed ? qsTr("Copied") : qsTr("Copy citation entry")
                            onClicked: {
                                if (!app.session || !controller.visible || !referenceEntry.modelData.text) return;
                                app.session.copyText(referenceEntry.modelData.text);
                                confirmed = true; copyConfirmation.restart();
                            }
                            Timer { id: copyConfirmation; interval: 2000; onTriggered: entryCopy.confirmed = false }
                            Connections {
                                target: referenceEntry
                                function onModelDataChanged() { copyConfirmation.stop(); entryCopy.confirmed = false; }
                            }
                        }
                    }
                }

                Repeater {
                    // Read the model explicitly: an invokable cannot expose its
                    // private C++ model reads to the QML dependency tracker.
                    model: panel.visible ? panel.imageSegments : []
                    ColumnLayout {
                        id: regionEntry
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true
                        Layout.leftMargin: 12
                        Layout.rightMargin: 12
                        Item {
                            Layout.fillWidth: true
                            Layout.preferredHeight: panel.liveImageWidth * modelData.aspect
                            PdfCrop {
                            id: crop
                            objectName: index === 0 ? "referencePreviewImage" : "referencePreviewImage" + index
                            width: panel.liveImageWidth
                            height: width * modelData.aspect
                            source: modelData.url
                            Accessible.role: Accessible.Graphic
                            Accessible.name: qsTr("Preview of page %1").arg(modelData.page + 1)
                            Accessible.description: panel.preview.caption || qsTr("Use Text to read reference information.")
                            resourceActive: panel.visible && regionEntry.y + crop.y + crop.height > scroll.contentItem.contentY && regionEntry.y + crop.y < scroll.contentItem.contentY + scroll.availableHeight
                            // Scientific regions follow the interface theme, while full pages
                            // retain the selected reading profile. Source URLs remain original.
                            paperAppearance: panel.preview.kind === "figure" ? (app.colors.dark ? "dark-figure" : "original") : app.paperAppearance
                            BusyIndicator {
                                anchors.centerIn: parent
                                running: crop.status === Image.Loading
                                visible: running
                            }
                            }
                        }
                        Label {
                            textFormat: Text.PlainText
                            visible: crop.status === Image.Error
                            text: qsTr("This preview could not be rendered.")
                            color: app.colors.errorFg
                            Layout.alignment: Qt.AlignHCenter
                        }
                    }
                }
                Item {
                    height: 8
                }
            }
        }
    }
    // Platform-specific capabilities remain available without occupying the Mac citation-card
    // header rows. The same menu is reachable by right-click and the standard keyboard key.
    LyraMenu {
        id: previewActions
        theme: app.colors
        objectName: "previewAdditionalActions"
        LyraMenuItem {
            text: controller && controller.pinned ? qsTr("Unpin preview") : qsTr("Pin preview")
            checkable: true
            checked: controller ? controller.pinned : false
            onTriggered: controller.togglePin()
        }
        LyraMenuItem {
            text: qsTr("Open in a new window")
            onTriggered: controller.openWindow()
        }
        LyraMenuItem {
            text: qsTr("Show full page")
            onTriggered: controller.showFullPage()
        }
        LyraMenuItem {
            text: qsTr("Return to reference text")
            enabled: !panel.textPreview
            onTriggered: controller.showText()
        }
    }

    Item {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        width: 16
        height: 16
        HoverHandler {
            cursorShape: Qt.SizeFDiagCursor
        }
        DragHandler {
            target: null
            property real startWidth: 0
            property real startHeight: 0
            onActiveChanged: if (active) {
                startWidth = panel.width;
                startHeight = panel.height;
                panel.preferredWidth = startWidth;
                panel.preferredHeight = startHeight;
                panel.adjusted = true;
                panel.manuallySized = true;
            } else panel.rememberFrame()
            onActiveTranslationChanged: if (active) {
                panel.preferredWidth = Math.max(320, Math.min(app.width - panel.x - 12, startWidth + activeTranslation.x));
                panel.preferredHeight = Math.max(120, Math.min(app.height * .8, app.height - panel.y - 12, startHeight + activeTranslation.y));
            }
        }
    }
}
