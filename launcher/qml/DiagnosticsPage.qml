import QtQuick
import QtQuick.Layouts
import NativeLauncher
import NativeLauncher.Backend

ScrollPage {
    id: page
    command: "doctor"
    readonly property var checks: result.checks || []
    readonly property var tools: Launcher.toolchain

    function checkName(id) {
        switch (id) {
        case "python": return "Python"
        case "cmake": return "CMake"
        case "ninja": return "Ninja"
        case "clang": return "Clang"
        case "msvc": return qsTr("MSVC and Windows SDK")
        case "d3d12": return "Direct3D 12"
        case "ps3recomp": return qsTr("ps3recomp pin")
        case "patches": return qsTr("Locked patches")
        case "disk": return qsTr("Free disk space")
        case "architecture": return qsTr("Host architecture")
        case "host": return qsTr("Host adapter")
        }
        return id
    }

    PageHeader {
        Layout.fillWidth: true
        title: qsTr("Diagnostics")
        subtitle: qsTr("Check the tools required for preparation and native sessions.")
        AppButton {
            visible: page.tools.canSetup === true || page.tools.installing === true
            text: page.tools.installing ? qsTr("Setting up tools…") : qsTr("Install build tools")
            iconName: "wrench"
            busy: page.tools.installing === true
            onClicked: Launcher.setupTools("")
        }
        AppButton {
            text: qsTr("Check again")
            iconName: "refresh"
            busy: page.queryState.busy === true || Launcher.toolchainChecking
            onClicked: { Launcher.checkToolchain(); page.refresh() }
        }
    }
    CliState { Layout.fillWidth: true; query: page.queryState; visible: busy || (failed && page.checks.length === 0) }

    Card {
        Layout.fillWidth: true
        visible: page.checks.length > 0
        ColumnLayout {
            anchors.fill: parent
            spacing: 10
            SectionTitle {
                text: qsTr("CLI checks")
                iconName: "pulse"
                hint: page.result.ok === true ? qsTr("All required checks pass") : qsTr("Some required checks fail")
                Layout.fillWidth: true
            }
            Repeater {
                model: page.checks
                delegate: Rectangle {
                    required property var modelData
                    Layout.fillWidth: true
                    implicitHeight: Math.max(52, checkColumn.implicitHeight + 18)
                    radius: Theme.radius
                    color: Theme.surfaceSunken
                    border.color: Theme.border
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 14
                        anchors.rightMargin: 14
                        spacing: 12
                        Icon {
                            name: modelData.ok ? "check-circle" : modelData.required ? "x-circle" : "alert"
                            size: 18
                            stroke: 2
                            color: modelData.ok ? Theme.success : modelData.required ? Theme.danger : Theme.warning
                        }
                        ColumnLayout {
                            id: checkColumn
                            Layout.fillWidth: true
                            spacing: 2
                            Text { text: page.checkName(modelData.id) + (modelData.required ? "" : "  ·  " + qsTr("optional")); color: Theme.text; font.pixelSize: Theme.bodySize - 1; font.weight: Font.DemiBold }
                            Text {
                                Layout.fillWidth: true
                                text: Theme.tr(modelData.detail || "")
                                color: Theme.textFaint
                                font.family: Launcher.monoFamily
                                font.pixelSize: Theme.captionSize
                                wrapMode: Text.WrapAnywhere
                            }
                        }
                    }
                }
            }
        }
    }

    Card {
        Layout.fillWidth: true
        ColumnLayout {
            anchors.fill: parent
            spacing: 10
            SectionTitle { text: qsTr("Tools the launcher found"); iconName: "wrench"; hint: qsTr("Detected, never installed"); Layout.fillWidth: true }
            Repeater {
                model: page.tools.tools || []
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 12
                    Icon { name: modelData.found ? "check-circle" : "x-circle"; size: 16; stroke: 2; color: modelData.found ? Theme.success : Theme.danger }
                    Text { Layout.preferredWidth: 90; text: modelData.name; color: Theme.text; font.pixelSize: Theme.bodySize - 1; font.weight: Font.DemiBold }
                    Text {
                        Layout.fillWidth: true
                        text: modelData.found ? modelData.version + "   " + modelData.path : qsTr("Not found")
                        color: modelData.found ? Theme.textFaint : Theme.danger
                        font.pixelSize: Theme.captionSize
                        elide: Text.ElideMiddle
                    }
                }
            }
            Text {
                Layout.fillWidth: true
                visible: (page.tools.environment || "").length > 0
                text: page.tools.environment === "inherited" ? qsTr("Environment: inherited from the launcher's process")
                                                            : qsTr("Environment: Visual Studio developer shell (%1)").arg(page.tools.environment)
                color: Theme.textFaint
                font.pixelSize: Theme.captionSize
                wrapMode: Text.WrapAnywhere
            }
            Text {
                Layout.fillWidth: true
                visible: !Launcher.hostSupported
                text: qsTr("Native sessions currently require Windows x64 with Direct3D 12; this host's adapter is not implemented.")
                color: Theme.warning
                font.pixelSize: Theme.captionSize + 1
                wrapMode: Text.WordWrap
            }
        }
    }
}
