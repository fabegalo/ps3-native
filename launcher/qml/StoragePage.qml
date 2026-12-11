import QtQuick
import QtQuick.Layouts
import NativeLauncher
import NativeLauncher.Backend

ScrollPage {
    id: page
    command: "storage"
    readonly property var areas: result.areas || []

    function areaName(id) {
        switch (id) {
        case "preparations": return qsTr("Preparations and builds")
        case "logs": return qsTr("Session logs")
        case "library": return qsTr("Catalog")
        case "console": return qsTr("Virtual console storage (users, saves, trophies)")
        }
        return id
    }

    ConfirmDialog {
        id: clearDialog
        property string area: ""
        title: qsTr("Clear “%1”?").arg(page.areaName(area))
        message: qsTr("Only regenerable data is deleted; this cannot be undone. Saves, users and your originals are not touched. Prepared titles must be prepared again.")
        confirmText: qsTr("Clear")
        destructive: true
        onConfirmed: Launcher.runAction(["storage", "clear", area], ["storage", "prepared"], "Storage area cleared")
    }

    PageHeader {
        Layout.fillWidth: true
        title: qsTr("Storage")
        subtitle: qsTr("What the CLI keeps in its data folder: %1").arg(result.root || Launcher.cliDataDir)
        AppButton { text: qsTr("Refresh"); iconName: "refresh"; variant: "ghost"; onClicked: page.refresh() }
        AppButton { text: qsTr("Open data folder"); iconName: "folder"; onClicked: Launcher.openFolder(Launcher.cliDataDir) }
    }
    CliState { Layout.fillWidth: true; query: page.queryState }

    Repeater {
        model: page.areas
        delegate: Rectangle {
            id: areaRow
            required property var modelData
            Layout.fillWidth: true
            implicitHeight: 72
            radius: Theme.radius
            color: Theme.surface
            border.color: Theme.border
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 12
                spacing: 14
                Icon { name: areaRow.modelData.clearable ? "layers" : "lock"; size: 22; color: Theme.textMuted }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3
                    Text { Layout.fillWidth: true; text: page.areaName(areaRow.modelData.id); color: Theme.text; font.pixelSize: Theme.bodySize; font.weight: Font.DemiBold; elide: Text.ElideRight }
                    Text {
                        Layout.fillWidth: true
                        text: areaRow.modelData.clearable ? qsTr("Regenerable: can be cleared") : qsTr("Kept: not clearable from the launcher")
                        color: Theme.textFaint
                        font.pixelSize: Theme.captionSize
                    }
                }
                Text {
                    text: Launcher.formatSize(areaRow.modelData.bytes || 0)
                    color: Theme.text
                    font.family: Launcher.monoFamily
                    font.pixelSize: Theme.bodySize - 1
                }
                AppButton {
                    visible: areaRow.modelData.clearable === true
                    compact: true
                    variant: "danger"
                    iconName: "trash"
                    text: qsTr("Clear…")
                    available: !Launcher.jobRunning && (areaRow.modelData.bytes || 0) > 0
                    reason: Launcher.jobRunning ? qsTr("Wait for the running job to finish") : qsTr("Already empty")
                    onClicked: { clearDialog.area = areaRow.modelData.id; clearDialog.open() }
                }
            }
        }
    }
}
