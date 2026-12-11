import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import NativeLauncher
import NativeLauncher.Backend

Rectangle {
    id: sidebar
    property int currentIndex: 0
    property bool collapsed: false
    signal navigate(int index)

    // Same order as Main.pageNames.
    readonly property var pages: [
        { label: qsTr("Home"), icon: "home" },
        { label: qsTr("Library"), icon: "library" },
        { label: qsTr("Import"), icon: "plus" },
        { label: qsTr("Firmware"), icon: "chip" },
        { label: qsTr("Graphics"), icon: "monitor" },
        { label: qsTr("Audio"), icon: "speaker" },
        { label: qsTr("Controls"), icon: "gamepad" },
        { label: qsTr("Saves"), icon: "save" },
        { label: qsTr("Trophies"), icon: "trophy" },
        { label: qsTr("AOT preparation"), icon: "bolt" },
        { label: qsTr("Storage"), icon: "drive" },
        { label: qsTr("Diagnostics"), icon: "pulse" },
        { label: qsTr("Settings"), icon: "settings" },
        { label: qsTr("About"), icon: "info" }
    ]
    readonly property var tools: Launcher.toolchain
    readonly property bool toolsReady: tools.buildReady === true
    readonly property bool systemReady: toolsReady && Launcher.firmwareReady && Launcher.hostSupported

    implicitWidth: collapsed ? 76 : 248
    color: Theme.sidebar
    Behavior on implicitWidth { NumberAnimation { duration: Theme.normal; easing.type: Easing.OutCubic } }

    Rectangle {
        anchors.right: parent.right
        width: 1
        height: parent.height
        gradient: Gradient {
            GradientStop { position: 0; color: Theme.alpha(Theme.accent, 0.4) }
            GradientStop { position: 0.45; color: Theme.border }
            GradientStop { position: 1; color: Theme.border }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: sidebar.collapsed ? 12 : 16
        anchors.topMargin: 22
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            Layout.bottomMargin: 14
            Layout.leftMargin: sidebar.collapsed ? 0 : 4
            spacing: 12
            BrandMark {
                size: 38
                Layout.alignment: sidebar.collapsed ? Qt.AlignHCenter : Qt.AlignLeft
                Layout.fillWidth: sidebar.collapsed
            }
            Column {
                visible: !sidebar.collapsed
                Layout.fillWidth: true
                spacing: 1
                Text {
                    text: Launcher.brand.name
                    color: Theme.text
                    font.pixelSize: 18
                    font.weight: Font.Bold
                }
                Text {
                    width: parent.width
                    text: qsTr("PC management launcher")
                    color: Theme.textFaint
                    font.pixelSize: Theme.captionSize
                    wrapMode: Text.WordWrap
                }
            }
        }

        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 2
            boundsBehavior: Flickable.StopAtBounds
            model: sidebar.pages
            ScrollBar.vertical: AppScrollBar {}
            delegate: NavItem {
                required property var modelData
                required property int index
                width: ListView.view.width
                label: modelData.label
                iconName: modelData.icon
                collapsed: sidebar.collapsed
                active: sidebar.currentIndex === index
                badge: index === 1 && Launcher.gameCount > 0 ? String(Launcher.gameCount)
                     : index === 3 && !Launcher.firmwareReady ? "!" : ""
                onClicked: sidebar.navigate(index)
            }
        }

        // Background work
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 40
            visible: Launcher.pendingTasks > 0
            radius: Theme.radius
            color: Theme.alpha(Theme.accent, 0.08)
            border.color: Theme.alpha(Theme.accent, 0.25)
            Row {
                anchors.verticalCenter: parent.verticalCenter
                anchors.left: parent.left
                anchors.leftMargin: sidebar.collapsed ? (parent.width - 16) / 2 : 12
                spacing: 10
                Spinner { size: 16; anchors.verticalCenter: parent.verticalCenter }
                Text {
                    visible: !sidebar.collapsed
                    width: sidebar.width - 80
                    text: Launcher.scanCount > 0 ? qsTr("Scanning folders…")
                        : Launcher.probeCount > 0 ? qsTr("Identifying %1 item(s)…").arg(Launcher.probeCount)
                        : Launcher.toolchainChecking ? qsTr("Checking tools…") : qsTr("Reading from the CLI…")
                    color: Theme.textMuted
                    elide: Text.ElideRight
                    font.pixelSize: Theme.captionSize
                    anchors.verticalCenter: parent.verticalCenter
                }
            }
        }

        // System readiness: host, tools and firmware.
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: sidebar.collapsed ? 52 : 64
            radius: Theme.radius
            color: readyMouse.containsMouse ? Theme.surfaceHover : Theme.surface
            border.color: Theme.border
            Rectangle {
                id: statusDot
                width: 8
                height: 8
                radius: 4
                color: sidebar.systemReady ? Theme.success : Theme.warning
                anchors.left: parent.left
                anchors.leftMargin: sidebar.collapsed ? (parent.width - 8) / 2 : 14
                anchors.verticalCenter: parent.verticalCenter
            }
            Column {
                visible: !sidebar.collapsed
                anchors.left: statusDot.right
                anchors.leftMargin: 10
                anchors.right: parent.right
                anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                spacing: 2
                Text {
                    width: parent.width
                    text: sidebar.systemReady ? qsTr("Ready to prepare")
                        : !Launcher.hostSupported ? qsTr("Library only on this host")
                        : !sidebar.tools.checked ? qsTr("Checking tools…")
                        : !sidebar.toolsReady ? qsTr("Build tools missing")
                        : qsTr("Firmware missing")
                    color: Theme.text
                    font.pixelSize: Theme.captionSize + 1
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                Text {
                    width: parent.width
                    text: Launcher.brand.cpu + " · " + qsTr("offline AOT")
                    color: Theme.textFaint
                    font.pixelSize: Theme.captionSize
                    elide: Text.ElideRight
                }
            }
            MouseArea {
                id: readyMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: sidebar.navigate(sidebar.toolsReady || !Launcher.hostSupported ? 3 : 11)
            }
            HintToolTip {
                visible: readyMouse.containsMouse && sidebar.collapsed
                text: sidebar.systemReady ? qsTr("Ready to prepare") : Theme.tr(sidebar.tools.problem)
            }
        }
        Text {
            visible: !sidebar.collapsed
            Layout.topMargin: 6
            Layout.leftMargin: 4
            text: qsTr("v%1 · experimental").arg(Launcher.version)
            color: Theme.textFaint
            font.pixelSize: 11
        }
    }
}
