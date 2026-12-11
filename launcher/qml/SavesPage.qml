import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import NativeLauncher
import NativeLauncher.Backend

ScrollPage {
    id: page
    command: "saves"
    readonly property var users: result.users || []
    // The session's selected user (settings user), stored by the CLI.
    readonly property var settingsState: Launcher.cli["settings"] || ({})
    readonly property string currentUser: (settingsState.data || {}).user || ""
    readonly property var saves: (result.saves || []).filter(s => s.user === currentUser)
    property var exporting: ({})
    onVisibleChanged: if (visible) Launcher.query("settings")

    Popup {
        id: userDialog
        modal: true
        focus: true
        anchors.centerIn: Overlay.overlay
        width: 420
        padding: 24
        onOpened: { nameField.text = ""; nameField.forceActiveFocus() }
        Overlay.modal: Rectangle { color: Theme.alpha("#000000", 0.6) }
        background: Rectangle { radius: Theme.radiusLarge; color: Theme.surfaceHigh; border.color: Theme.borderStrong }
        contentItem: ColumnLayout {
            spacing: 14
            Text { Layout.fillWidth: true; text: qsTr("Create local user"); color: Theme.text; font.pixelSize: Theme.titleSize; font.weight: Font.Bold }
            Text {
                Layout.fillWidth: true
                text: qsTr("An offline user on this PC's virtual console storage. Sessions keep saves and trophies per user.")
                color: Theme.textMuted
                font.pixelSize: Theme.bodySize - 1
                wrapMode: Text.WordWrap
            }
            TextField {
                id: nameField
                Layout.fillWidth: true
                placeholderText: qsTr("User name")
                maximumLength: 63
                color: Theme.text
                selectByMouse: true
                background: Rectangle { radius: Theme.radius; color: Theme.surface; border.color: Theme.alpha(Theme.highlight, 0.5) }
                onAccepted: createButton.clicked()
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: 10
                AppButton { text: qsTr("Cancel"); variant: "ghost"; onClicked: userDialog.close() }
                AppButton {
                    id: createButton
                    text: qsTr("Create")
                    variant: "primary"
                    available: nameField.text.trim().length > 0
                    onClicked: {
                        Launcher.runAction(["user", "create", nameField.text.trim()], ["saves", "settings"], "Local user created")
                        userDialog.close()
                    }
                }
            }
        }
    }

    FileDialog {
        id: exportDialog
        title: qsTr("Export save")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("ZIP archive (*.zip)")]
        defaultSuffix: "zip"
        onAccepted: Launcher.runAction(["saves", "export", page.exporting.user, page.exporting.directory, Launcher.localPath(selectedFile)],
                                       ["saves"], "Save exported")
    }
    FileDialog {
        id: importDialog
        title: qsTr("Import save")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("ZIP archive (*.zip)")]
        onAccepted: Launcher.runAction(["saves", "import", page.currentUser, Launcher.localPath(selectedFile)], ["saves"], "Save imported")
    }

    PageHeader {
        Layout.fillWidth: true
        title: qsTr("Saves")
        subtitle: qsTr("Save data the native sessions wrote, per local user. Importing keeps the replaced save as a backup.")
        AppButton { text: qsTr("Refresh"); iconName: "refresh"; variant: "ghost"; onClicked: { page.refresh(); Launcher.query("settings") } }
        AppButton { text: qsTr("Create local user"); iconName: "plus"; onClicked: userDialog.open() }
        AppButton {
            text: qsTr("Import…")
            iconName: "upload"
            variant: "primary"
            available: page.currentUser.length > 0 && !Launcher.jobRunning
            reason: Launcher.jobRunning ? qsTr("Close the running session first") : qsTr("Create or select a local user first")
            onClicked: importDialog.open()
        }
    }
    CliState { Layout.fillWidth: true; query: page.queryState }

    SettingRow {
        Layout.fillWidth: true
        visible: page.queryState.done === true && page.queryState.code === 0
        title: qsTr("Session user")
        description: page.users.length === 0 ? qsTr("No local user yet. Create one so sessions can keep saves and trophies.")
                   : page.currentUser.length === 0 ? qsTr("No user is selected for sessions.")
                   : qsTr("Sessions start as this user. Saves below belong to them.")
        iconName: "eye"
        AppComboBox {
            visible: page.users.length > 0
            textRole: "label"
            valueRole: "id"
            model: page.users.map(u => ({ id: u.id, label: u.name + "  ·  " + u.id }))
            currentIndex: page.users.findIndex(u => u.id === page.currentUser)
            displayText: currentIndex < 0 ? qsTr("Choose a user") : currentText
            onActivated: Launcher.runAction(["settings", "set", "user", currentValue], ["settings", "saves"], "Session user selected")
        }
    }

    EmptyState {
        Layout.fillWidth: true
        visible: page.queryState.done === true && page.queryState.code === 0 && page.saves.length === 0
        compact: true
        iconName: "save"
        title: qsTr("No saves yet")
        message: qsTr("Games write their saves during a native session.")
    }

    Repeater {
        model: page.saves
        delegate: Rectangle {
            required property var modelData
            Layout.fillWidth: true
            implicitHeight: saveRow.implicitHeight + 24
            radius: Theme.radius
            color: Theme.surface
            border.color: Theme.border
            RowLayout {
                id: saveRow
                anchors.fill: parent
                anchors.margins: 12
                spacing: 14
                Icon { name: "save"; size: 22; color: Theme.highlight; Layout.alignment: Qt.AlignTop }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3
                    Text { Layout.fillWidth: true; text: modelData.title || modelData.directory; color: Theme.text; font.pixelSize: Theme.bodySize; font.weight: Font.DemiBold; elide: Text.ElideRight }
                    Text { Layout.fillWidth: true; visible: text.length > 0; text: modelData.subtitle || ""; color: Theme.textMuted; font.pixelSize: Theme.captionSize + 1; elide: Text.ElideRight }
                    Text { Layout.fillWidth: true; visible: text.length > 0; text: modelData.detail || ""; color: Theme.textFaint; font.pixelSize: Theme.captionSize; wrapMode: Text.WordWrap; maximumLineCount: 2; elide: Text.ElideRight }
                    Text {
                        Layout.fillWidth: true
                        text: [modelData.directory, Launcher.formatSize(modelData.bytes || 0), Theme.when(modelData.modified)].filter(t => t && t.length > 0).join("   ·   ")
                        color: Theme.textFaint
                        font.family: Launcher.monoFamily
                        font.pixelSize: Theme.captionSize
                        elide: Text.ElideMiddle
                    }
                }
                AppButton {
                    compact: true
                    text: qsTr("Export…")
                    iconName: "download"
                    onClicked: { page.exporting = modelData; exportDialog.open() }
                }
                IconButton { iconName: "folder"; size: 30; tooltip: qsTr("Show folder"); onClicked: Launcher.openFolder(modelData.path || "") }
            }
        }
    }
}
