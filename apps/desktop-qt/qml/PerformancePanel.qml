pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import LyraReader 1.0

ColumnLayout {
    id: panel
    objectName: "performancePanel"
    required property var app
    spacing: 0

    ReadingPerformance {
        id: monitor
        objectName: "performanceMonitor"
        window: panel.visible && panel.app.performancePanelVisible && !panel.app.focusReadingMode
                && !panel.app.retiring && panel.app.nativeWindow && panel.app.nativeWindow.visibility !== Window.Minimized
                ? panel.app.nativeWindow : null
    }
    readonly property var values: monitor.snapshot
    readonly property var payload: values.payload || ({})
    readonly property var reader: app.currentReader
    function number(value) {
        return typeof value === "number" && isFinite(value) ? String(value) : "—";
    }
    function ms(value) {
        return typeof value === "number" ? value.toFixed(2) + " ms" : "—";
    }
    function sizePair(used, limit, unit) {
        return typeof used === "number" && typeof limit === "number"
            ? (used/unit).toFixed(1) + " / " + (limit/unit).toFixed(0) + " MiB" : "—";
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.leftMargin: 16
        Layout.rightMargin: 12
        Layout.preferredHeight: 46
        spacing: 8
        Label {
            text: qsTr("Performance")
            font.pixelSize: 14
            font.weight: Font.DemiBold
            color: panel.app.colors.textPrimary
            Layout.fillWidth: true
        }
        LyraToolButton {
            objectName: "closePerformancePanel"
            symbol: "close"
            text: qsTr("Close performance panel (Ctrl+Alt+P)")
            onClicked: panel.app.hidePerformancePanel()
        }
    }
    Rectangle { Layout.fillWidth: true; height: 1; color: panel.app.colors.separator }

    component Heading: Label {
        Layout.topMargin: 10
        Layout.fillWidth: true
        color: panel.app.colors.accent
        font.pixelSize: 11
        font.weight: Font.DemiBold
    }
    component Metric: RowLayout {
        required property string title
        required property string value
        Layout.fillWidth: true
        spacing: 8
        Accessible.role: Accessible.StaticText
        Accessible.name: title + " " + value
        Label {
            text: parent.title
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            wrapMode: Text.Wrap
            color: panel.app.colors.textSecondary
            font.pixelSize: 12
            Accessible.ignored: true
        }
        Label {
            text: parent.value
            Layout.maximumWidth: panel.width * .55
            horizontalAlignment: Text.AlignRight
            wrapMode: Text.Wrap
            color: panel.app.colors.textPrimary
            font.pixelSize: 12
            font.weight: Font.Medium
            Accessible.ignored: true
        }
    }
    component Note: Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: panel.app.colors.textSecondary
        font.pixelSize: 11
    }
    Flickable {
        id: scroll
        objectName: "performanceScroll"
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        contentWidth: width
        contentHeight: stats.implicitHeight + 20
        boundsBehavior: Flickable.StopAtBounds
        activeFocusOnTab: true
        Accessible.name: qsTr("Performance readings")
        ScrollBar.vertical: ScrollBar { }
        PanelWheelHandler { viewport: scroll }
        Keys.onDownPressed: contentY = Math.min(Math.max(0, contentHeight - height), contentY + 36)
        Keys.onUpPressed: contentY = Math.max(0, contentY - 36)
        Keys.onPressed: function(event) {
            if (event.key === Qt.Key_Home || event.key === Qt.Key_End) {
                contentY = event.key === Qt.Key_Home ? 0 : Math.max(0, contentHeight - height);
                event.accepted = true;
            }
        }
        ColumnLayout {
            id: stats
            x: 16
            width: Math.max(0, scroll.width - 34)
            spacing: 7

            Heading { text: qsTr("WINDOW · FRAME QUEUE") }
            Metric { title: qsTr("Last interval"); value: panel.ms(panel.values.lastMs) }
            Metric { title: qsTr("p50 / p95"); value: panel.ms(panel.values.p50Ms) + " / " + panel.ms(panel.values.p95Ms) }
            Metric { title: qsTr("Intervals"); value: panel.number(panel.values.count) + " / 120" }
            Metric { title: qsTr("Frames queued"); value: panel.number(panel.values.frames) }
            Note { text: qsTr("Qt queue intervals include idle time and panel redraws across this window. They do not measure display refresh or GPU time.") }

            Heading { text: qsTr("CURRENT READER") }
            Metric { title: qsTr("Pending rasters"); value: panel.reader ? panel.number(panel.reader.pendingRasters) : "—" }
            Metric { title: qsTr("Completed / discarded"); value: panel.reader ? panel.number(panel.reader.completedRasters) + " / " + panel.number(panel.reader.discardedRasters) : "—" }
            Metric { title: qsTr("Zoom"); value: Math.round(panel.app.zoomPercent) + "%" }
            Metric { title: qsTr("Calibration"); value: panel.app.calibrationFactor.toFixed(3) + "×" }
            Metric { title: qsTr("Effective zoom"); value: Math.round(panel.app.zoom * 100) + "%" }

            Heading { text: qsTr("RASTER WORKERS · ALL WINDOWS") }
            Metric { title: qsTr("Running / queued"); value: panel.number(panel.values.running) + " / " + panel.number(panel.values.queued) }
            Metric { title: qsTr("Finished / cancelled"); value: panel.number(panel.values.completed) + " / " + panel.number(panel.values.cancelled) }
            Metric { title: qsTr("Last queue wait"); value: panel.ms(panel.values.waitMs) }
            Metric { title: qsTr("Last worker time"); value: panel.ms(panel.values.workMs) }

            Heading { text: qsTr("CACHE · ALL WINDOWS") }
            Metric { title: qsTr("Raster LRU"); value: panel.sizePair(panel.values.cacheKiB, panel.values.budgetMiB * 1024, 1024) }
            Metric { title: qsTr("Revisit images"); value: panel.sizePair(panel.values.backdropKiB, panel.values.backdropLimitKiB, 1024) }
            Metric { title: qsTr("Source payload"); value: panel.sizePair(panel.payload.residentBytes, panel.payload.residentLimitBytes, 1048576) }
            Metric { title: qsTr("Texture payload"); value: panel.sizePair(panel.payload.textureBytes, panel.payload.textureLimitBytes, 1048576) }
            Note { text: qsTr("Budgets overlap. They cover cached pixels and texture payloads only. A dash means no sample yet.") }
        }
    }
}
