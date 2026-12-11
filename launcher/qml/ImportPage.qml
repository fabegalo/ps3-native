import QtQuick
import QtQuick.Layouts
import NativeLauncher
import NativeLauncher.Backend

ScrollPage {
    id: page
    signal requestFiles()
    signal requestFolder()

    PageHeader {
        Layout.fillWidth: true
        title: qsTr("Import")
        subtitle: qsTr("The launcher only references paths. Game folders and firmware are never copied, moved or modified.")
        AppButton { text: qsTr("Rescan"); iconName: "refresh"; variant: "ghost"; onClicked: Launcher.rescan() }
        AppButton { text: qsTr("Add files"); iconName: "file"; onClicked: page.requestFiles() }
        AppButton { text: qsTr("Add folder"); iconName: "folder"; variant: "primary"; onClicked: page.requestFolder() }
    }

    Rectangle {
        Layout.fillWidth: true
        implicitHeight: 150
        radius: Theme.radiusLarge
        color: Theme.alpha(Theme.accent, 0.05)
        border.color: Theme.alpha(Theme.accentBright, 0.4)
        border.width: 1
        ColumnLayout {
            anchors.centerIn: parent
            width: parent.width - 48
            spacing: 8
            Icon { Layout.alignment: Qt.AlignHCenter; name: "upload"; size: 34; color: Theme.highlight }
            Text {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Drop game folders or PS3UPDAT.PUP anywhere in this window")
                color: Theme.text
                font.pixelSize: Theme.subtitleSize
                font.weight: Font.DemiBold
                wrapMode: Text.WordWrap
            }
            Text {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: Launcher.probeCount > 0 ? qsTr("Identifying %1 item(s)…").arg(Launcher.probeCount)
                    : qsTr("%1 game(s) and %2 firmware file(s) in the library").arg(Launcher.gameCount).arg(Launcher.firmware.count)
                color: Theme.textMuted
                font.pixelSize: Theme.captionSize + 1
            }
        }
    }

    Card {
        Layout.fillWidth: true
        ColumnLayout {
            anchors.fill: parent
            spacing: 12
            SectionTitle { text: qsTr("What is recognized"); iconName: "search"; Layout.fillWidth: true }
            Repeater {
                model: [
                    { icon: "disc", title: qsTr("Disc folder"), detail: qsTr("A folder holding PS3_GAME/PARAM.SFO, or the PS3_GAME folder itself") },
                    { icon: "drive", title: qsTr("HDD game folder"), detail: qsTr("A game folder holding PARAM.SFO, such as one under game/ on the console's drive") },
                    { icon: "chip", title: qsTr("System update"), detail: qsTr("PS3UPDAT.PUP: identified by version and SHA-256, never executed") },
                    { icon: "folder", title: qsTr("A folder of these"), detail: qsTr("Searched a few levels deep; a game's own folder is not searched further") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 12
                    Icon { name: modelData.icon; size: 18; color: Theme.textMuted; Layout.alignment: Qt.AlignTop }
                    Column {
                        Layout.fillWidth: true
                        spacing: 2
                        Text { text: modelData.title; color: Theme.text; font.pixelSize: Theme.bodySize - 1; font.weight: Font.DemiBold }
                        Text { width: parent.width; text: modelData.detail; color: Theme.textFaint; font.pixelSize: Theme.captionSize + 1; wrapMode: Text.WordWrap }
                    }
                }
            }
            Text {
                Layout.fillWidth: true
                text: qsTr("Identification runs the project's CLI (identify), which reads PARAM.SFO and hashes the original. A title can be prepared only when its revision has a verified profile.")
                color: Theme.textFaint
                font.pixelSize: Theme.captionSize + 1
                wrapMode: Text.WordWrap
            }
        }
    }

    Card {
        Layout.fillWidth: true
        ColumnLayout {
            anchors.fill: parent
            spacing: 10
            SectionTitle {
                text: qsTr("Library folders")
                iconName: "folder"
                hint: qsTr("Scanned for new content")
                Layout.fillWidth: true
            }
            Repeater {
                model: Launcher.folders
                delegate: Rectangle {
                    required property string modelData
                    Layout.fillWidth: true
                    implicitHeight: 46
                    radius: Theme.radius
                    color: Theme.surfaceSunken
                    border.color: Theme.border
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 14
                        anchors.rightMargin: 6
                        spacing: 10
                        Icon { name: "folder"; size: 16; color: Theme.textMuted }
                        Text {
                            Layout.fillWidth: true
                            text: modelData
                            color: Theme.text
                            font.family: Launcher.monoFamily
                            font.pixelSize: Theme.captionSize + 1
                            elide: Text.ElideMiddle
                        }
                        IconButton { iconName: "external"; size: 30; tooltip: qsTr("Open"); onClicked: Launcher.openFolder(modelData) }
                        IconButton { iconName: "x"; size: 30; tooltip: qsTr("Stop scanning this folder"); onClicked: Launcher.removeFolder(modelData) }
                    }
                }
            }
            Text {
                visible: Launcher.folders.length === 0
                text: qsTr("No folders. Content added individually is still kept.")
                color: Theme.textFaint
                font.pixelSize: Theme.captionSize + 1
            }
        }
    }
}
