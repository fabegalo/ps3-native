import QtQuick
import QtQuick.Layouts
import NativeLauncher
import NativeLauncher.Backend

// The state of one CLI query: reading, or the CLI's own explanation when it did not answer
// with data (blocked or failed). CLI texts are English; known ones are translated.
Rectangle {
    id: box
    property var query: ({})
    readonly property bool busy: query.busy === true
    readonly property bool failed: query.done === true && query.code !== 0
    visible: busy || failed
    implicitHeight: row.implicitHeight + 24
    radius: Theme.radius
    color: failed ? Theme.alpha(query.code === 3 ? Theme.warning : Theme.danger, 0.06) : Theme.surfaceSunken
    border.color: failed ? Theme.alpha(query.code === 3 ? Theme.warning : Theme.danger, 0.35) : Theme.border

    RowLayout {
        id: row
        anchors.fill: parent
        anchors.margins: 12
        spacing: 12
        Spinner { visible: box.busy; size: 16 }
        Icon { visible: !box.busy; name: box.query.code === 3 ? "alert" : "x-circle"; size: 18; color: box.query.code === 3 ? Theme.warning : Theme.danger }
        Text {
            Layout.fillWidth: true
            text: box.busy ? qsTr("Reading from the CLI…") : Theme.tr(box.query.error || "")
            color: box.busy ? Theme.textMuted : Theme.text
            font.pixelSize: Theme.captionSize + 1
            wrapMode: Text.WordWrap
        }
    }
}
