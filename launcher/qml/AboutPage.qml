import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import NativeLauncher
import NativeLauncher.Backend

Flickable {
    id: page
    contentHeight: column.implicitHeight + Theme.pagePadding * 2
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: AppScrollBar {}

    ColumnLayout {
        id: column
        x: Theme.pagePadding
        y: Theme.pagePadding
        width: Math.min(page.width - Theme.pagePadding * 2, 980)
        spacing: 22

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(140, Math.min(240, width / Launcher.brand.bannerAspect))
            radius: Theme.radiusLarge
            color: Theme.surfaceSunken
            clip: true
            border.color: Theme.border
            Image {
                anchors.fill: parent
                anchors.margins: 1
                source: "qrc:/assets/banner.png"
                fillMode: Image.PreserveAspectCrop
                verticalAlignment: Image.AlignTop
                asynchronous: true
                mipmap: true
                sourceSize.width: Math.ceil(width * Screen.devicePixelRatio)
            }
        }
        Text {
            Layout.fillWidth: true
            text: qsTr("Project banner from the README, not a runtime screenshot.")
            color: Theme.textFaint
            font.pixelSize: Theme.captionSize
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 16
            BrandMark { size: 56 }
            Column {
                Layout.fillWidth: true
                spacing: 4
                Text { text: Launcher.brand.name; color: Theme.text; font.pixelSize: Theme.headlineSize; font.weight: Font.Bold }
                Text {
                    text: qsTr("Version %1 · %2").arg(Launcher.version).arg(Launcher.platformName)
                    color: Theme.textMuted
                    font.pixelSize: Theme.bodySize
                }
            }
            AppButton { text: qsTr("Source code"); iconName: "external"; onClicked: Launcher.openUrl(Launcher.brand.repository) }
        }

        Card {
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 14
                readonly property var info: Launcher.updateInfo
                SectionTitle {
                    text: qsTr("Updates")
                    iconName: "refresh"
                    hint: qsTr("GitHub Releases; nothing is downloaded")
                    Layout.fillWidth: true
                    AppButton { text: qsTr("Check for updates"); iconName: "refresh"; compact: true; busy: Launcher.updateChecking; onClicked: Launcher.checkUpdates() }
                }
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Channel: %1 (change it in Settings).").arg(Launcher.updateChannel)
                    color: Theme.textFaint
                    font.pixelSize: Theme.captionSize + 1
                }
                Text {
                    Layout.fillWidth: true
                    visible: parent.info.checkedAt !== undefined || parent.info.error !== undefined
                    text: parent.info.error !== undefined ? qsTr("Update check failed: %1").arg(parent.info.error)
                        : parent.info.update_available ? qsTr("Version %1 is available. Download it from the release page and replace this folder; your library, users, saves, settings and preparations stay in %2.").arg(parent.info.latest.version).arg(Launcher.cliDataDir)
                        : parent.info.latest ? qsTr("You have the newest %1 version (latest: %2).").arg(parent.info.channel).arg(parent.info.latest.version)
                        : qsTr("No %1 release is published yet.").arg(parent.info.channel)
                    color: parent.info.update_available ? Theme.success : Theme.textMuted
                    font.pixelSize: Theme.bodySize - 1
                    wrapMode: Text.WordWrap
                }
                AppButton {
                    visible: parent.info.update_available === true
                    text: qsTr("Open the release page")
                    iconName: "external"
                    compact: true
                    onClicked: Launcher.openUrl(parent.info.latest.url || parent.info.releases_url)
                }
            }
        }

        Card {
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 12
                SectionTitle { text: qsTr("What this launcher does"); iconName: "sparkles"; Layout.fillWidth: true }
                Repeater {
                    model: [
                        qsTr("It is a PC management tool: it keeps a library of your own game folders and system update, referenced where they are. Originals are only read."),
                        qsTr("It identifies, prepares and starts titles through the project's CLI, the same code used from a terminal."),
                        qsTr("Prepare runs the offline AOT pipeline: PPU and SPU code is translated to C++ and compiled into a native module."),
                        qsTr("Play starts that native module in its own window. It never interprets or recompiles guest code at run time."),
                        qsTr("Booting the original VSH/XMB is incomplete; it remains a project goal, and this launcher does not imitate it. It claims no compatibility it has not measured.")
                    ]
                    delegate: RowLayout {
                        required property string modelData
                        Layout.fillWidth: true
                        spacing: 12
                        Rectangle { Layout.alignment: Qt.AlignTop; Layout.topMargin: 6; width: 6; height: 6; radius: 3; color: Theme.highlight }
                        Text { Layout.fillWidth: true; text: modelData; color: Theme.textMuted; font.pixelSize: Theme.bodySize - 1; wrapMode: Text.WordWrap; lineHeight: 1.2 }
                    }
                }
            }
        }

        Card {
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 12
                SectionTitle { text: qsTr("Status"); iconName: "alert"; Layout.fillWidth: true }
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Experimental preview. Imported, prepared and playable are separate states; a verified profile is not a gameplay certification. Native sessions currently run on Windows x64 with Direct3D 12 only.")
                    color: Theme.textMuted
                    font.pixelSize: Theme.bodySize - 1
                    wrapMode: Text.WordWrap
                    lineHeight: 1.2
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: 10
                    AppButton { text: "README"; iconName: "book"; compact: true; onClicked: Launcher.openProjectFile(Launcher.language === "pt-BR" ? "README.pt-BR.md" : "README.md") }
                    AppButton { text: qsTr("Third-party notices"); iconName: "file"; compact: true; onClicked: Launcher.openProjectFile("THIRD_PARTY_NOTICES.md") }
                    AppButton { text: qsTr("License"); iconName: "shield"; compact: true; onClicked: Launcher.openProjectFile("LICENSE") }
                }
            }
        }

        Card {
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 10
                SectionTitle { text: qsTr("Credits and licenses"); iconName: "shield"; Layout.fillWidth: true }
                Repeater {
                    model: [
                        qsTr("ps3-native code, this launcher and its artwork: BSD-3-Clause."),
                        qsTr("ps3recomp by Ned Heller (sp00nznet): the PPU/SPU recompiler, runtime, HLE and RSX base, under the MIT license, with additional third-party licenses."),
                        qsTr("ps3recomp's default ATRAC decoder is licensed under the LGPL-2.1."),
                        qsTr("The interface uses Qt 6 (Core, Gui, Qml, Quick, Quick Controls, Svg) under the LGPL-3.0, linked dynamically; the Qt libraries can be replaced."),
                        qsTr("No game, firmware, key or proprietary code is distributed.")
                    ]
                    delegate: Text {
                        required property string modelData
                        Layout.fillWidth: true
                        text: modelData
                        color: Theme.textMuted
                        font.pixelSize: Theme.bodySize - 1
                        wrapMode: Text.WordWrap
                        lineHeight: 1.2
                    }
                }
                Text {
                    Layout.fillWidth: true
                    text: qsTr("No affiliation with the console manufacturer or with the reference projects.")
                    color: Theme.textFaint
                    font.pixelSize: Theme.captionSize + 1
                    wrapMode: Text.WordWrap
                }
            }
        }
    }
}
