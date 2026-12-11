import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import NativeLauncher
import NativeLauncher.Backend

// A scrolling page column. With a command, the page runs that CLI query whenever it is shown
// and exposes the answer as result (the JSON document) and queryState ({busy, done, code, error}).
Flickable {
    id: page
    default property alias content: column.data
    property int maxWidth: 980
    property string command: ""
    readonly property var queryState: command.length > 0 ? (Launcher.cli[command] || ({})) : ({})
    readonly property var result: queryState.data || ({})

    function refresh() { if (command.length > 0) Launcher.query(command) }

    contentHeight: column.implicitHeight + Theme.pagePadding * 2
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: AppScrollBar {}
    onVisibleChanged: if (visible) refresh()

    ColumnLayout {
        id: column
        x: Theme.pagePadding
        y: Theme.pagePadding
        width: Math.min(page.width - Theme.pagePadding * 2, page.maxWidth)
        spacing: 22
    }
}
