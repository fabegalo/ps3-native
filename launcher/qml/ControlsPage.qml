import QtQuick
import QtQuick.Layouts
import NativeLauncher
import NativeLauncher.Backend

ScrollPage {
    id: page
    command: "settings"
    readonly property bool ready: queryState.done === true && queryState.code === 0

    // A null value means the CLI has no explicit choice stored.
    function set(key, value) { Launcher.runAction(["settings", "set", key, value], ["settings"], "Setting saved") }
    function onOff(key) { return result[key] === "on" ? 1 : result[key] === "off" ? 2 : 0 }

    PageHeader {
        Layout.fillWidth: true
        title: qsTr("Controls")
        subtitle: qsTr("XInput controllers are used automatically. These choices apply to the next session.")
    }
    CliState { Layout.fillWidth: true; query: page.queryState }

    Card {
        Layout.fillWidth: true
        ColumnLayout {
            anchors.fill: parent
            spacing: 16
            SectionTitle { text: qsTr("Controller"); iconName: "gamepad"; Layout.fillWidth: true }
            SettingRow {
                Layout.fillWidth: true
                title: qsTr("Enter button")
                description: qsTr("Which button confirms in system dialogs: Cross or Circle. Passed to the next session as --enter-button.")
                iconName: "check-circle"
                AppComboBox {
                    textRole: "label"
                    valueRole: "key"
                    model: [{ key: "", label: qsTr("Session default") }, { key: "cross", label: qsTr("Cross") }, { key: "circle", label: qsTr("Circle") }]
                    currentIndex: Math.max(0, ["", "cross", "circle"].indexOf(Launcher.enterButton))
                    onActivated: Launcher.enterButton = currentValue
                }
            }
            SettingRow {
                Layout.fillWidth: true
                title: qsTr("Vibration")
                description: qsTr("The system's controller vibration setting.")
                iconName: "bolt"
                available: page.ready
                AppComboBox {
                    enabled: page.ready
                    textRole: "label"
                    valueRole: "key"
                    model: [{ key: "", label: qsTr("Not set") }, { key: "on", label: qsTr("On") }, { key: "off", label: qsTr("Off") }]
                    currentIndex: page.onOff("pad_rumble")
                    onActivated: if (currentValue.length > 0) page.set("pad_rumble", currentValue)
                }
            }
            SettingRow {
                Layout.fillWidth: true
                title: qsTr("Magnetometer")
                description: qsTr("The system's magnetometer setting, as stored by the CLI.")
                iconName: "globe"
                available: page.ready
                AppComboBox {
                    enabled: page.ready
                    textRole: "label"
                    valueRole: "key"
                    model: [{ key: "", label: qsTr("Not set") }, { key: "on", label: qsTr("On") }, { key: "off", label: qsTr("Off") }]
                    currentIndex: page.onOff("magnetometer")
                    onActivated: if (currentValue.length > 0) page.set("magnetometer", currentValue)
                }
            }
        }
    }

    Card {
        Layout.fillWidth: true
        ColumnLayout {
            anchors.fill: parent
            spacing: 12
            SectionTitle { text: qsTr("Connecting a controller"); iconName: "gamepad"; Layout.fillWidth: true }
            Text {
                Layout.fillWidth: true
                text: qsTr("Prepared games read an XInput controller connected over USB, identified by its USB vendor, product and port. The keyboard is not a controller. Connect it before starting the session; physical controllers were not revalidated for this release.")
                color: Theme.textMuted
                font.pixelSize: Theme.captionSize + 1
                wrapMode: Text.WordWrap
            }
        }
    }
}
