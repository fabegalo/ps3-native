import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import NativeLauncher
import NativeLauncher.Backend

Flickable {
    id: page
    signal requestFolder()
    signal requestDiagnostics()

    contentHeight: column.implicitHeight + Theme.pagePadding * 2
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: AppScrollBar {}

    readonly property var tools: Launcher.toolchain
    readonly property var systemSettings: Launcher.cli["settings"] || ({})
    onVisibleChanged: if (visible) Launcher.query("settings")

    FileDialog {
        id: pythonDialog
        title: qsTr("Choose the Python interpreter")
        onAccepted: Launcher.setPythonPath(selectedFile)
    }
    ColumnLayout {
        id: column
        x: Theme.pagePadding
        y: Theme.pagePadding
        width: Math.min(page.width - Theme.pagePadding * 2, 980)
        spacing: 22

        PageHeader {
            Layout.fillWidth: true
            title: qsTr("Settings")
            subtitle: qsTr("Stored in %1").arg(Launcher.dataDir)
        }

        Card {
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 18
                SectionTitle { text: qsTr("General"); iconName: "sparkles"; Layout.fillWidth: true }
                SettingRow {
                    Layout.fillWidth: true
                    title: qsTr("Language")
                    description: qsTr("Automatic follows the system language.")
                    iconName: "globe"
                    AppComboBox {
                        textRole: "label"
                        valueRole: "key"
                        model: [
                            { key: "auto", label: qsTr("Automatic") },
                            { key: "en", label: "English" },
                            { key: "pt-BR", label: "Português (Brasil)" }
                        ]
                        currentIndex: Math.max(0, ["auto", "en", "pt-BR"].indexOf(Launcher.language))
                        onActivated: Launcher.language = currentValue
                    }
                }
                SettingRow {
                    Layout.fillWidth: true
                    title: qsTr("Library view")
                    iconName: "grid"
                    AppComboBox {
                        textRole: "label"
                        valueRole: "key"
                        model: [{ key: "grid", label: qsTr("Grid") }, { key: "list", label: qsTr("List") }]
                        currentIndex: Launcher.libraryView === "list" ? 1 : 0
                        onActivated: Launcher.libraryView = currentValue
                    }
                }
                SettingRow {
                    Layout.fillWidth: true
                    title: qsTr("Offline console profile")
                    description: qsTr("Use the CEX-BR-13-6 profile for games that require the original system interface. This does not sign in to PSN.")
                    iconName: "settings"
                    available: page.systemSettings.done === true && page.systemSettings.code === 0
                    AppSwitch {
                        enabled: page.systemSettings.done === true && page.systemSettings.code === 0 && !page.systemSettings.busy
                        Accessible.name: qsTr("Offline console profile")
                        checked: (page.systemSettings.data || {}).appliance_profile === "cex-br-13-6"
                        onToggled: Launcher.runAction(["settings", "set", "appliance_profile", checked ? "cex-br-13-6" : "off"],
                                                       ["settings"], "Setting saved")
                    }
                }
                SettingRow {
                    Layout.fillWidth: true
                    title: qsTr("Reduce motion")
                    description: qsTr("Disables hover lifts and animated transitions.")
                    iconName: "eye"
                    AppSwitch { checked: Launcher.reduceMotion; onToggled: Launcher.reduceMotion = checked }
                }
                SettingRow {
                    Layout.fillWidth: true
                    title: qsTr("Update channel")
                    description: qsTr("Which releases the update check on the About page looks for. Automatic follows this version (%1).").arg(Launcher.version)
                    iconName: "layers"
                    AppComboBox {
                        textRole: "label"
                        valueRole: "key"
                        model: [
                            { key: "auto", label: qsTr("Automatic") },
                            { key: "stable", label: qsTr("Stable") },
                            { key: "beta", label: qsTr("Beta") },
                            { key: "alpha", label: qsTr("Alpha") },
                            { key: "preview", label: qsTr("Preview") }
                        ]
                        currentIndex: Math.max(0, ["auto", "stable", "beta", "alpha", "preview"].indexOf(Launcher.updateChannel))
                        onActivated: Launcher.updateChannel = currentValue
                    }
                }
            }
        }

        Card {
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 14
                SectionTitle {
                    text: qsTr("Library folders")
                    iconName: "folder"
                    hint: qsTr("Scanned for new content")
                    Layout.fillWidth: true
                    AppButton { text: qsTr("Add folder"); iconName: "plus"; compact: true; onClicked: page.requestFolder() }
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
                SettingRow {
                    Layout.fillWidth: true
                    title: qsTr("Scan folders on start")
                    description: qsTr("New content is added and changed entries are identified again.")
                    iconName: "refresh"
                    AppSwitch { checked: Launcher.scanOnStart; onToggled: Launcher.scanOnStart = checked }
                }
            }
        }

        Card {
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 16
                SectionTitle {
                    text: qsTr("CLI and preparation tools")
                    iconName: "wrench"
                    hint: qsTr("Detected, never installed")
                    Layout.fillWidth: true
                    AppButton { text: qsTr("Diagnostics"); iconName: "pulse"; compact: true; variant: "ghost"; onClicked: page.requestDiagnostics() }
                }
                Text {
                    Layout.fillWidth: true
                    text: page.tools.pythonReady ? qsTr("Every action runs the project's CLI with %1.").arg(page.tools.tools[0].path + " (" + page.tools.tools[0].version + ")")
                                                 : Theme.tr(page.tools.problem)
                    color: page.tools.pythonReady ? Theme.textMuted : Theme.warning
                    font.pixelSize: Theme.captionSize + 1
                    wrapMode: Text.WrapAnywhere
                }
                SettingRow {
                    Layout.fillWidth: true
                    title: qsTr("Python interpreter")
                    description: Launcher.pythonPath.length > 0 ? Launcher.pythonPath : qsTr("Automatic: the package's own Python, else py -3, python or python3 from PATH (3.11 or newer)")
                    iconName: "code"
                    Row {
                        spacing: 8
                        AppButton { text: qsTr("Choose…"); compact: true; onClicked: pythonDialog.open() }
                        AppButton { visible: Launcher.pythonPath.length > 0; text: qsTr("Automatic"); compact: true; variant: "ghost"; onClicked: Launcher.clearPythonPath() }
                    }
                }
                SettingRow {
                    Layout.fillWidth: true
                    visible: Qt.platform.os === "windows"
                    title: qsTr("Visual Studio developer environment")
                    description: qsTr("When CMake, Ninja or clang-cl are not on PATH, use the newest Visual Studio C++ installation (VsDevCmd).")
                    iconName: "terminal"
                    AppSwitch {
                        checked: Launcher.devEnvironment !== "inherit"
                        onToggled: Launcher.devEnvironment = checked ? "auto" : "inherit"
                    }
                }
            }
        }

        Card {
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 12
                SectionTitle { text: qsTr("Storage"); iconName: "memory"; Layout.fillWidth: true }
                InfoRow { Layout.fillWidth: true; labelWidth: 170; label: Launcher.packaged ? qsTr("Installed package") : qsTr("Project checkout"); value: Launcher.root; mono: true; copyable: true }
                InfoRow { Layout.fillWidth: true; labelWidth: 170; label: qsTr("Library and settings"); value: Launcher.dataDir; mono: true; copyable: true }
                InfoRow { Layout.fillWidth: true; labelWidth: 170; label: qsTr("CLI data (PS3_NATIVE_DATA_DIR)"); value: Launcher.cliDataDir; mono: true; copyable: true }
                Text {
                    Layout.fillWidth: true
                    text: Launcher.packaged ? qsTr("The package folder is only read. Library, settings, prepared titles, users, saves and builds live in the data folder above, so replacing the package with a newer version keeps them.")
                                            : qsTr("Prepared titles, users, saves and diagnostics are written by the CLI under the checkout's ignored .local folder.")
                    color: Theme.textFaint
                    font.pixelSize: Theme.captionSize + 1
                    wrapMode: Text.WordWrap
                }
                RowLayout {
                    spacing: 10
                    AppButton { text: qsTr("Open data folder"); iconName: "folder"; compact: true; onClicked: Launcher.openFolder(Launcher.dataDir) }
                    AppButton { text: qsTr("Open preparations and saves"); iconName: "folder"; compact: true; variant: "ghost"; onClicked: Launcher.openFolder(Launcher.cliDataDir) }
                }
            }
        }
    }
}
