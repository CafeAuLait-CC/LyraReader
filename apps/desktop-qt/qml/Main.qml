import QtQuick
import QtQuick.Controls
import QtQuick.Window

ApplicationWindow {
    id: host
    objectName: "readerWindow"
    visible: true
    width: 1200
    height: 820
    minimumWidth: 640
    minimumHeight: 440
    readonly property var session: typeof workspace !== "undefined" ? workspace : null
    readonly property alias readerPane: primary
    property alias requestedPage: primary.requestedPage
    property alias requestedY: primary.requestedY
    property alias closeApproved: primary.closeApproved
    title: primary.title
    readonly property var colors: primary.colors
    color: primary.colors.windowBg
    palette: primary.palette
    menuBar: primary.mainMenuBar
    onClosing: function(event) { primary.prepareClose(event); }
    ReaderPane {
        id: primary
        anchors.fill: parent
        nativeWindow: host
        session: host.session
    }
}
