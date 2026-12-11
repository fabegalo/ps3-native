import QtQuick
import QtQuick.Layouts
import NativeLauncher
import NativeLauncher.Backend

ScrollPage {
    id: page
    command: "trophies"
    readonly property var sets: result.sets || []

    PageHeader {
        Layout.fillWidth: true
        title: qsTr("Trophies")
        subtitle: qsTr("Local, offline trophy sets kept per user. Nothing is synchronized with any online service.")
        AppButton { text: qsTr("Refresh"); iconName: "refresh"; variant: "ghost"; onClicked: page.refresh() }
    }
    CliState { Layout.fillWidth: true; query: page.queryState }

    EmptyState {
        Layout.fillWidth: true
        visible: page.queryState.done === true && page.queryState.code === 0 && page.sets.length === 0
        compact: true
        iconName: "trophy"
        title: qsTr("No trophy sets yet")
        message: qsTr("A game's trophy set appears here after a native session registers it.")
    }

    Repeater {
        model: page.sets
        delegate: Rectangle {
            id: setRow
            required property var modelData
            readonly property real fraction: modelData.total > 0 ? modelData.unlocked / modelData.total : 0
            Layout.fillWidth: true
            implicitHeight: 76
            radius: Theme.radius
            color: Theme.surface
            border.color: Theme.border
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 10
                spacing: 14
                Icon { name: "trophy"; size: 24; color: Theme.highlight }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 5
                    Text { Layout.fillWidth: true; text: modelData.title || modelData.np_comm_id; color: Theme.text; font.pixelSize: Theme.bodySize; font.weight: Font.DemiBold; elide: Text.ElideRight }
                    ProgressLine { Layout.fillWidth: true; value: setRow.fraction }
                    Text {
                        Layout.fillWidth: true
                        text: qsTr("%1 of %2 unlocked").arg(modelData.unlocked || 0).arg(modelData.total || 0) + "   ·   " + (modelData.np_comm_id || "") + "   ·   " + qsTr("User %1").arg(modelData.user || "")
                        color: Theme.textFaint
                        font.pixelSize: Theme.captionSize
                        elide: Text.ElideRight
                    }
                }
                IconButton { iconName: "folder"; size: 30; tooltip: qsTr("Show folder"); onClicked: Launcher.openFolder(modelData.path || "") }
            }
        }
    }
}
