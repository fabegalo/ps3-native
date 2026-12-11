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
            SectionTitle { text: qsTr("Keyboard fallback"); iconName: "terminal"; hint: qsTr("Fixed layout, read-only"); Layout.fillWidth: true }
            Text {
                Layout.fillWidth: true
                text: qsTr("Without a controller, the keyboard acts as controller 1:")
                color: Theme.textMuted
                font.pixelSize: Theme.captionSize + 1
                wrapMode: Text.WordWrap
            }
            GridLayout {
                Layout.fillWidth: true
                columns: page.width > 900 ? 4 : 2
                columnSpacing: 10
                rowSpacing: 8
                Repeater {
                    model: [
                        { key: qsTr("Arrow keys"), button: qsTr("D-pad") }, { key: "Z", button: qsTr("Cross") },
                        { key: "X", button: qsTr("Circle") }, { key: "A", button: qsTr("Square") },
                        { key: "S", button: qsTr("Triangle") }, { key: "Q", button: "L1" }, { key: "W", button: "R1" },
                        { key: "1", button: "L2" }, { key: "2", button: "R2" }, { key: "Enter", button: "Start" },
                        { key: "Tab", button: "Select" }
                    ]
                    delegate: Rectangle {
                        required property var modelData
                        Layout.fillWidth: true
                        implicitHeight: 38
                        radius: Theme.radius
                        color: Theme.surfaceSunken
                        border.color: Theme.border
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 12
                            anchors.rightMargin: 12
                            Text { text: modelData.key; color: Theme.highlight; font.family: Launcher.monoFamily; font.pixelSize: Theme.captionSize + 1; font.weight: Font.DemiBold }
                            Item { Layout.fillWidth: true }
                            Text { text: modelData.button; color: Theme.text; font.pixelSize: Theme.captionSize + 1 }
                        }
                    }
                }
            }
        }
    }
}
