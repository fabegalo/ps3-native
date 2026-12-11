import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import NativeLauncher
import NativeLauncher.Backend

ScrollPage {
    id: page

    PageHeader {
        Layout.fillWidth: true
        title: qsTr("Audio")
        subtitle: qsTr("How native sessions deliver the game's sound to this PC.")
    }

    Card {
        Layout.fillWidth: true
        ColumnLayout {
            anchors.fill: parent
            spacing: 16
            SectionTitle { text: qsTr("Host buffer"); iconName: "speaker"; Layout.fillWidth: true }
            SettingRow {
                Layout.fillWidth: true
                title: qsTr("Automatic latency")
                description: qsTr("Uses the CLI's own default buffer. Turn off to choose a latency between 10 and 500 ms.")
                iconName: "clock"
                AppSwitch {
                    checked: Launcher.audioBufferMs === 0
                    onToggled: Launcher.audioBufferMs = checked ? 0 : Math.round(slider.value)
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 16
                enabled: Launcher.audioBufferMs > 0
                opacity: enabled ? 1 : 0.45
                Slider {
                    id: slider
                    Layout.fillWidth: true
                    from: 10
                    to: 500
                    stepSize: 5
                    value: Launcher.audioBufferMs > 0 ? Launcher.audioBufferMs : 100
                    onMoved: Launcher.audioBufferMs = Math.round(value)
                    background: Rectangle {
                        x: slider.leftPadding
                        y: slider.topPadding + slider.availableHeight / 2 - height / 2
                        width: slider.availableWidth
                        height: 4
                        radius: 2
                        color: Theme.surfaceHigh
                        Rectangle { width: slider.visualPosition * parent.width; height: parent.height; radius: 2; color: Theme.accent }
                    }
                    handle: Rectangle {
                        x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
                        y: slider.topPadding + slider.availableHeight / 2 - height / 2
                        width: 18
                        height: 18
                        radius: 9
                        color: slider.pressed ? Theme.highlight : "#ffffff"
                        border.color: Theme.accent
                    }
                }
                Text {
                    Layout.preferredWidth: 70
                    horizontalAlignment: Text.AlignRight
                    text: qsTr("%1 ms").arg(Math.round(slider.value))
                    color: Theme.text
                    font.family: Launcher.monoFamily
                    font.pixelSize: Theme.bodySize
                }
            }
            Text {
                Layout.fillWidth: true
                text: qsTr("A larger buffer is more tolerant of host stalls; a smaller one reduces delay. Passed to the next session as --audio-buffer-ms.")
                color: Theme.textFaint
                font.pixelSize: Theme.captionSize + 1
                wrapMode: Text.WordWrap
            }
        }
    }

    Card {
        Layout.fillWidth: true
        RowLayout {
            anchors.fill: parent
            spacing: 14
            Icon { name: "layers"; size: 22; color: Theme.textMuted; Layout.alignment: Qt.AlignTop }
            Text {
                Layout.fillWidth: true
                text: qsTr("Multichannel output from the game is downmixed for the host's speakers following the original Type A downmix rule of the console's audio system. There is no separate mixing option.")
                color: Theme.textMuted
                font.pixelSize: Theme.captionSize + 1
                wrapMode: Text.WordWrap
                lineHeight: 1.2
            }
        }
    }
}
