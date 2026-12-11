import QtQuick
import QtQuick.Layouts
import NativeLauncher
import NativeLauncher.Backend

ScrollPage {
    id: page
    command: "doctor"
    readonly property var d3d12: (result.checks || []).find(c => c.id === "d3d12") || ({})

    PageHeader {
        Layout.fillWidth: true
        title: qsTr("Graphics")
        subtitle: qsTr("How native sessions present the game's RSX output on this PC.")
    }

    Card {
        Layout.fillWidth: true
        ColumnLayout {
            anchors.fill: parent
            spacing: 16
            SectionTitle { text: qsTr("Renderer"); iconName: "monitor"; Layout.fillWidth: true }
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                Icon {
                    name: page.d3d12.ok === true ? "check-circle" : page.d3d12.ok === false ? "x-circle" : "clock"
                    size: 20
                    stroke: 2
                    color: page.d3d12.ok === true ? Theme.success : page.d3d12.ok === false ? Theme.danger : Theme.textMuted
                }
                Column {
                    Layout.fillWidth: true
                    spacing: 2
                    Text { text: "Direct3D 12"; color: Theme.text; font.pixelSize: Theme.bodySize; font.weight: Font.DemiBold }
                    Text {
                        width: parent.width
                        text: page.d3d12.detail !== undefined ? Theme.tr(page.d3d12.detail)
                            : page.queryState.busy ? qsTr("Reading from the CLI…") : qsTr("Not reported by the CLI's diagnostics")
                        color: Theme.textMuted
                        font.pixelSize: Theme.captionSize + 1
                        wrapMode: Text.WordWrap
                    }
                }
            }
            CliState { Layout.fillWidth: true; query: page.queryState; visible: busy || (failed && !page.result.checks) }
            Text {
                Layout.fillWidth: true
                text: qsTr("The game's RSX command stream is rendered by the pinned upstream Direct3D 12 backend.")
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
            spacing: 16
            SectionTitle { text: qsTr("Session options"); iconName: "settings"; Layout.fillWidth: true }
            SettingRow {
                Layout.fillWidth: true
                title: qsTr("VSync")
                description: qsTr("Synchronizes presentation with the display's refresh. Passed to the next session as --vsync.")
                iconName: "monitor"
                AppSwitch { checked: Launcher.vsync; onToggled: Launcher.vsync = checked }
            }
            SettingRow {
                Layout.fillWidth: true
                title: qsTr("Multisampling (MSAA)")
                description: qsTr("Automatic in the normal profile: multisampled surfaces the game itself requests are rendered natively. There is nothing to switch on or off.")
                iconName: "layers"
                Badge { text: qsTr("Automatic"); tone: Theme.textMuted }
            }
            Text {
                Layout.fillWidth: true
                text: qsTr("Resolution scaling and other PC enhancements are not implemented yet.")
                color: Theme.textFaint
                font.pixelSize: Theme.captionSize + 1
                wrapMode: Text.WordWrap
            }
        }
    }
}
