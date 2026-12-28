import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import NativeLauncher
import NativeLauncher.Backend

Rectangle {
    id: panel
    property string entryId: ""
    signal closeRequested()

    readonly property var entry: Launcher.revision >= 0 && entryId.length > 0 ? Launcher.entry(entryId) : ({})
    readonly property var actions: Launcher.revision >= 0 && entryId.length > 0 ? Launcher.actions(entryId) : ({})
    readonly property string modules: Launcher.revision >= 0 && entryId.length > 0 ? Launcher.modulesDir(entryId) : ""
    readonly property var profile: entry.profile || ({})
    readonly property bool thisJob: Launcher.jobVisible && Launcher.jobEntryId === entryId
    readonly property bool running: thisJob && Launcher.jobRunning
    property bool editing: false

    // Profile texts may be one string or a list of strings.
    function lines(value) { return value === undefined || value === null ? [] : Array.isArray(value) ? value : [String(value)] }

    radius: Theme.radiusLarge
    color: Theme.surface
    border.color: Theme.border
    onEntryIdChanged: editing = false

    ConfirmDialog {
        id: removeDialog
        title: qsTr("Remove “%1” from the library?").arg(panel.entry.title || "")
        message: qsTr("Only the library entry is removed. The game folder, its saves and prepared caches stay on disk.")
        confirmText: qsTr("Remove")
        destructive: true
        onConfirmed: Launcher.removeEntry(panel.entryId)
    }
    ConfirmDialog {
        id: setupDialog
        title: qsTr("Set up preparation tools?")
        message: qsTr("The Microsoft installer will open with Clang, MSVC and the Windows SDK selected. Confirm the license and administrator prompt. Preparation resumes after verification.")
        confirmText: qsTr("Set up and continue")
        onConfirmed: Launcher.setupTools(panel.entryId)
    }
    FolderDialog {
        id: modulesDialog
        title: qsTr("Choose the decrypted modules folder")
        onAccepted: Launcher.setModulesDir(panel.entryId, selectedFolder)
    }

    Flickable {
        anchors.fill: parent
        anchors.margins: 1
        contentHeight: body.implicitHeight + 40
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: AppScrollBar {}

        ColumnLayout {
            id: body
            x: 20
            y: 18
            width: parent.width - 40
            spacing: 16

            RowLayout {
                Layout.fillWidth: true
                Text {
                    Layout.fillWidth: true
                    text: Theme.categoryName(panel.entry.category || "").toUpperCase()
                    color: Theme.highlight
                    font.pixelSize: 11
                    font.weight: Font.Bold
                    font.letterSpacing: 1.4
                }
                IconButton { iconName: "x"; size: 30; tooltip: qsTr("Close"); onClicked: panel.closeRequested() }
            }

            CoverArt {
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredWidth: Math.min(body.width, 220)
                Layout.preferredHeight: Math.round(Math.min(body.width, 220) * aspect)
                cover: panel.entry.cover || ""
                title: panel.entry.title || ""
                region: panel.entry.titleId || ""
                caption: Theme.categoryName(panel.entry.category || "")
                dimmed: panel.entry.status !== "ready" && panel.entry.status !== "pending"
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text {
                    visible: !panel.editing
                    Layout.fillWidth: true
                    text: panel.entry.title || ""
                    color: Theme.text
                    font.pixelSize: Theme.titleSize + 2
                    font.weight: Font.Bold
                    wrapMode: Text.WordWrap
                }
                TextField {
                    id: titleField
                    visible: panel.editing
                    Layout.fillWidth: true
                    text: panel.entry.title || ""
                    color: Theme.text
                    font.pixelSize: Theme.subtitleSize
                    selectByMouse: true
                    background: Rectangle { radius: Theme.radius; color: Theme.surfaceHigh; border.color: Theme.alpha(Theme.highlight, 0.6) }
                    onAccepted: { Launcher.renameEntry(panel.entryId, text); panel.editing = false }
                    Keys.onEscapePressed: panel.editing = false
                }
                IconButton {
                    iconName: panel.editing ? "check" : "pencil"
                    size: 30
                    tooltip: panel.editing ? qsTr("Save title") : qsTr("Rename")
                    onClicked: {
                        if (panel.editing) Launcher.renameEntry(panel.entryId, titleField.text)
                        else { titleField.text = panel.entry.title; titleField.forceActiveFocus() }
                        panel.editing = !panel.editing
                    }
                }
            }
            Flow {
                Layout.fillWidth: true
                spacing: 6
                StatusBadge { status: panel.entry.status || "pending" }
                Badge { visible: (panel.entry.titleId || "").length > 0; text: panel.entry.titleId || ""; iconName: "disc"; tone: Theme.textMuted }
                Badge { visible: (panel.entry.appVersion || "").length > 0; text: qsTr("Version %1").arg(panel.entry.appVersion || ""); tone: Theme.textMuted }
            }
            Text {
                Layout.fillWidth: true
                visible: text.length > 0
                text: Theme.statusDescription(panel.entry)
                color: panel.entry.status === "ready" ? Theme.textMuted : Theme.statusColor(panel.entry.status)
                font.pixelSize: Theme.captionSize + 1
                wrapMode: Text.WordWrap
                lineHeight: 1.2
            }

            // Actions
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 10
                AppButton {
                    Layout.fillWidth: true
                    text: panel.running && Launcher.jobMode === "play" ? qsTr("Running") : qsTr("Play")
                    iconName: "play"
                    variant: "primary"
                    busy: panel.running && Launcher.jobMode === "play"
                    available: panel.actions.canPlay === true
                    reason: Theme.tr(panel.actions.playReason || "")
                    tooltip: qsTr("Starts the prepared native module in its own window")
                    onClicked: Launcher.play(panel.entryId)
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    AppButton {
                        Layout.fillWidth: true
                        visible: !(panel.running && Launcher.jobMode === "prepare")
                        text: Launcher.toolchain.installing ? qsTr("Setting up tools…") : qsTr("Prepare")
                        iconName: "bolt"
                        available: panel.actions.canPrepare === true || panel.actions.canSetup === true
                        reason: Theme.tr(panel.actions.reason || "")
                        tooltip: qsTr("Verifies the original and compiles a native module offline, without starting it")
                        onClicked: panel.actions.canSetup ? setupDialog.open() : Launcher.prepare(panel.entryId)
                    }
                    AppButton {
                        Layout.fillWidth: true
                        visible: panel.running
                        text: Launcher.jobMode === "play" ? qsTr("Close session") : qsTr("Cancel")
                        iconName: "stop"
                        variant: "danger"
                        onClicked: Launcher.stopJob()
                    }
                    IconButton {
                        iconName: "star"
                        checked: panel.entry.favorite === true
                        tooltip: panel.entry.favorite ? qsTr("Remove from favorites") : qsTr("Add to favorites")
                        onClicked: Launcher.setFavorite(panel.entryId, !panel.entry.favorite)
                    }
                    IconButton { iconName: "folder"; tooltip: qsTr("Show folder"); onClicked: Launcher.openFolder(panel.entry.path) }
                    IconButton { iconName: "refresh"; tooltip: qsTr("Identify again"); available: !panel.running; onClicked: Launcher.reidentify(panel.entryId) }
                    IconButton { iconName: "trash"; tooltip: qsTr("Remove from library"); available: !panel.running; tint: Theme.danger; onClicked: removeDialog.open() }
                }
            }

            // Live job for this entry
            Rectangle {
                Layout.fillWidth: true
                visible: panel.thisJob
                implicitHeight: jobColumn.implicitHeight + 24
                radius: Theme.radius
                color: Theme.surfaceSunken
                border.color: Theme.alpha(Theme.accentBright, 0.35)
                ColumnLayout {
                    id: jobColumn
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 8
                    RowLayout {
                        Layout.fillWidth: true
                        Spinner { visible: Launcher.jobRunning; size: 14 }
                        Text {
                            Layout.fillWidth: true
                            text: Launcher.jobRunning ? Theme.tr(Launcher.jobStage) : Theme.tr(Launcher.jobMessage)
                            color: Theme.text
                            font.pixelSize: Theme.captionSize + 1
                            font.weight: Font.DemiBold
                            wrapMode: Text.WordWrap
                        }
                    }
                    ProgressLine { Layout.fillWidth: true; visible: Launcher.jobRunning; value: Launcher.jobProgress }
                }
            }

            // Decrypted original modules: chosen per game, passed to prepare-title as --modules.
            SectionTitle { text: qsTr("Original modules"); iconName: "layers"; Layout.fillWidth: true; Layout.topMargin: 6 }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 8
                InfoRow { Layout.fillWidth: true; label: qsTr("Folder"); value: panel.modules.length > 0 ? panel.modules : qsTr("Not chosen"); mono: panel.modules.length > 0 }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    AppButton { Layout.fillWidth: true; compact: true; text: qsTr("Choose folder…"); iconName: "folder"; available: !panel.running; onClicked: modulesDialog.open() }
                    AppButton { visible: panel.modules.length > 0; compact: true; variant: "ghost"; text: qsTr("Clear"); available: !panel.running; onClicked: Launcher.setModulesDir(panel.entryId, "") }
                }
                Text {
                    Layout.fillWidth: true
                    text: qsTr("When preparation needs them, supply original modules you dumped yourself in a supported decrypted format. ps3-native never decrypts content or bypasses DRM; it only reads the files you provide.")
                    color: Theme.textFaint
                    font.pixelSize: Theme.captionSize
                    wrapMode: Text.WordWrap
                }
                Rectangle {
                    Layout.fillWidth: true
                    visible: (panel.entry.blocker || "").length > 0 || (panel.entry.missing || []).length > 0
                    implicitHeight: missingColumn.implicitHeight + 24
                    radius: Theme.radius
                    color: Theme.alpha(Theme.warning, 0.06)
                    border.color: Theme.alpha(Theme.warning, 0.35)
                    ColumnLayout {
                        id: missingColumn
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 8
                        Text {
                            Layout.fillWidth: true
                            text: qsTr("Preparation is waiting for these modules")
                            color: Theme.warning
                            font.pixelSize: Theme.captionSize + 1
                            font.weight: Font.DemiBold
                            wrapMode: Text.WordWrap
                        }
                        Text {
                            Layout.fillWidth: true
                            visible: text.length > 0
                            text: Theme.tr(panel.entry.blocker || "")
                            color: Theme.textMuted
                            font.pixelSize: Theme.captionSize
                            wrapMode: Text.WordWrap
                        }
                        Repeater {
                            model: panel.entry.missing || []
                            ColumnLayout {
                                required property var modelData
                                Layout.fillWidth: true
                                spacing: 2
                                Text {
                                    Layout.fillWidth: true
                                    text: (modelData.name || "") + (modelData.kind ? "  ·  " + Theme.tr(modelData.kind) : "")
                                    color: Theme.text
                                    font.family: Launcher.monoFamily
                                    font.pixelSize: Theme.captionSize + 1
                                    wrapMode: Text.WrapAnywhere
                                }
                                Text {
                                    Layout.fillWidth: true
                                    visible: (modelData.sha256 || "").length > 0
                                    text: "SHA-256 " + (modelData.sha256 || "")
                                    color: Theme.textFaint
                                    font.family: Launcher.monoFamily
                                    font.pixelSize: Theme.captionSize
                                    wrapMode: Text.WrapAnywhere
                                }
                                Text {
                                    Layout.fillWidth: true
                                    visible: text.length > 0
                                    text: Theme.tr(modelData.hint || "")
                                    color: Theme.textMuted
                                    font.pixelSize: Theme.captionSize
                                    wrapMode: Text.WordWrap
                                }
                            }
                        }
                    }
                }
            }

            SectionTitle { text: qsTr("Preparation profile"); iconName: "shield"; Layout.fillWidth: true; Layout.topMargin: 6; visible: panel.entry.kind === "game" }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 8
                visible: panel.entry.kind === "game"
                Text {
                    Layout.fillWidth: true
                    visible: panel.profile.id === undefined
                    text: qsTr("No verified profile for this title revision. A profile records the evidence behind a preparation; without one, the CLI does not prepare the title.")
                    color: Theme.textFaint
                    font.pixelSize: Theme.captionSize
                    wrapMode: Text.WordWrap
                }
                InfoRow { Layout.fillWidth: true; label: qsTr("Profile"); value: Theme.tr(panel.profile.title || "") }
                InfoRow { Layout.fillWidth: true; label: qsTr("Identifier"); value: panel.profile.id || ""; mono: true }
                InfoRow { Layout.fillWidth: true; label: qsTr("Evidence"); value: panel.lines(panel.profile.evidence).map(t => Theme.tr(t)).join("\n") }
                InfoRow { Layout.fillWidth: true; label: qsTr("Limitations"); value: panel.lines(panel.profile.limitations).map(t => Theme.tr(t)).join("\n"); valueColor: Theme.warning }
            }

            SectionTitle { text: qsTr("History"); iconName: "clock"; Layout.fillWidth: true; Layout.topMargin: 6 }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 8
                InfoRow { Layout.fillWidth: true; label: qsTr("Added"); value: Launcher.formatDate(panel.entry.added || 0) }
                InfoRow { Layout.fillWidth: true; label: qsTr("Last played"); value: panel.entry.lastPlayed > 0 ? Launcher.formatDate(panel.entry.lastPlayed) : qsTr("Never") }
                InfoRow { Layout.fillWidth: true; label: qsTr("Sessions"); value: String(panel.entry.playCount || 0) }
                InfoRow { Layout.fillWidth: true; label: qsTr("Last prepared"); value: panel.entry.preparedAt > 0 ? Launcher.formatDate(panel.entry.preparedAt) : qsTr("Not yet") }
                InfoRow { Layout.fillWidth: true; label: qsTr("Last result"); value: Theme.resultLabel(panel.entry.lastResult || "") }
            }

            SectionTitle { text: qsTr("Game"); iconName: "disc"; Layout.fillWidth: true; Layout.topMargin: 6 }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 8
                InfoRow { Layout.fillWidth: true; label: qsTr("Title ID"); value: panel.entry.titleId || ""; mono: true }
                InfoRow { Layout.fillWidth: true; label: qsTr("App version"); value: panel.entry.appVersion || "" }
                InfoRow { Layout.fillWidth: true; label: qsTr("Category"); value: panel.entry.category ? panel.entry.category + " · " + Theme.categoryName(panel.entry.category) : "" }
                InfoRow { Layout.fillWidth: true; label: qsTr("System version"); value: panel.entry.firmwareVersion || "" }
                InfoRow { Layout.fillWidth: true; label: qsTr("SHA-256"); value: panel.entry.sha256 || ""; mono: true; copyable: true }
                InfoRow { Layout.fillWidth: true; label: qsTr("Location"); value: panel.entry.path || ""; mono: true; copyable: true }
            }
            Text {
                Layout.fillWidth: true
                Layout.topMargin: 4
                text: qsTr("The original folder is only read. Prepared modules, saves and diagnostics stay in the CLI's data folder.")
                color: Theme.textFaint
                font.pixelSize: Theme.captionSize
                wrapMode: Text.WordWrap
            }
        }
    }
}
