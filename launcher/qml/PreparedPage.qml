import QtQuick
import QtQuick.Layouts
import NativeLauncher
import NativeLauncher.Backend

ScrollPage {
    id: page
    command: "prepared"
    signal showGame(string id)
    readonly property var titles: result.titles || []

    // The library entry of a prepared title: same game folder, else same title ID.
    function entryFor(item) {
        Launcher.revision
        for (let row = 0; row < Launcher.games.count; ++row) {
            const e = Launcher.entry(Launcher.games.idAt(row))
            const game = String(item.game || "").replace(/\\/g, "/").replace(/\/PS3_GAME$/i, "").toLowerCase()
            if (e.path.replace(/\\/g, "/").toLowerCase() === game) return e.id
        }
        for (let row = 0; row < Launcher.games.count; ++row) {
            const e = Launcher.entry(Launcher.games.idAt(row))
            if (e.titleId === item.title_id) return e.id
        }
        return ""
    }

    PageHeader {
        Layout.fillWidth: true
        title: qsTr("AOT preparation")
        subtitle: qsTr("Titles prepared ahead of time into native PC modules. A session never interprets or recompiles guest code.")
        AppButton { text: qsTr("Refresh"); iconName: "refresh"; variant: "ghost"; onClicked: page.refresh() }
    }

    Card {
        Layout.fillWidth: true
        ColumnLayout {
            anchors.fill: parent
            spacing: 10
            SectionTitle { text: qsTr("How a title is prepared"); iconName: "bolt"; Layout.fillWidth: true }
            Flow {
                Layout.fillWidth: true
                spacing: 8
                Repeater {
                    model: [qsTr("Verifying the original"), qsTr("Indexing the original modules"), qsTr("Translating PPU code"),
                            qsTr("Translating SPU code"), qsTr("Translating firmware modules"), qsTr("Configuring the native build"),
                            qsTr("Compiling the native module"), qsTr("Binding the prepared title")]
                    Badge { required property string modelData; required property int index; text: (index + 1) + ". " + modelData; tone: Theme.textMuted }
                }
            }
            Text {
                Layout.fillWidth: true
                text: qsTr("Each stage is published when it finishes, so cancelling and preparing again reuses the finished stages. Prepared is not playable: only an end-to-end session shows that.")
                color: Theme.textFaint
                font.pixelSize: Theme.captionSize + 1
                wrapMode: Text.WordWrap
            }
        }
    }

    CliState { Layout.fillWidth: true; query: page.queryState }
    EmptyState {
        Layout.fillWidth: true
        visible: page.queryState.done === true && page.queryState.code === 0 && page.titles.length === 0
        compact: true
        iconName: "bolt"
        title: qsTr("Nothing prepared yet")
        message: qsTr("Open a game in the library and choose Prepare.")
    }

    Repeater {
        model: page.titles
        delegate: Rectangle {
            id: titleRow
            required property var modelData
            readonly property string entryId: page.entryFor(modelData)
            Layout.fillWidth: true
            implicitHeight: titleColumn.implicitHeight + 24
            radius: Theme.radius
            color: Theme.surface
            border.color: modelData.valid ? Theme.border : Theme.alpha(Theme.warning, 0.4)
            RowLayout {
                anchors.fill: parent
                anchors.margins: 12
                spacing: 14
                Icon { name: titleRow.modelData.valid ? "check-circle" : "alert"; size: 22; stroke: 2; color: titleRow.modelData.valid ? Theme.success : Theme.warning }
                ColumnLayout {
                    id: titleColumn
                    Layout.fillWidth: true
                    spacing: 3
                    Text { Layout.fillWidth: true; text: titleRow.modelData.title || titleRow.modelData.title_id; color: Theme.text; font.pixelSize: Theme.bodySize; font.weight: Font.DemiBold; elide: Text.ElideRight }
                    Text {
                        Layout.fillWidth: true
                        text: [titleRow.modelData.title_id, Theme.when(titleRow.modelData.prepared_at), Launcher.formatSize(titleRow.modelData.bytes || 0),
                               titleRow.modelData.valid ? qsTr("Build complete") : titleRow.modelData.stale ? qsTr("Prepared by an earlier version: prepare again") : qsTr("Build incomplete: prepare again")].filter(t => t && t.length > 0).join("   ·   ")
                        color: titleRow.modelData.valid ? Theme.textFaint : Theme.warning
                        font.pixelSize: Theme.captionSize
                        elide: Text.ElideRight
                    }
                    Text { Layout.fillWidth: true; text: titleRow.modelData.build || ""; color: Theme.textFaint; font.family: Launcher.monoFamily; font.pixelSize: Theme.captionSize; elide: Text.ElideMiddle }
                }
                AppButton { visible: titleRow.entryId.length > 0; compact: true; variant: "ghost"; text: qsTr("Show in library"); iconName: "eye"; onClicked: page.showGame(titleRow.entryId) }
                IconButton { iconName: "folder"; size: 30; tooltip: qsTr("Show folder"); onClicked: Launcher.openFolder(titleRow.modelData.build || "") }
            }
        }
    }
}
