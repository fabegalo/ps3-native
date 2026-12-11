import QtQuick
import NativeLauncher
import NativeLauncher.Backend

// A generated game case: dark plastic, a band naming the content and a title panel
// derived from the title. The game's own ICON0.PNG, when identify reports one, is
// shown inside the panel. Original artwork only; it reproduces no retail packaging.
Item {
    id: art
    property string cover: ""
    property string title: ""
    property string region: ""    // short text on the band's right (title ID)
    property string caption: ""   // band text: the content category
    property bool dimmed: false
    property bool compact: false  // thumbnails: shapes only
    property real radius: Theme.radius
    readonly property real aspect: Theme.coverAspect
    readonly property bool hasImage: cover.length > 0 && image.status === Image.Ready

    readonly property var panelPalettes: [
        ["#2f7bff", "#08173f"], ["#7a3cff", "#1d0b47"], ["#06b6d4", "#032c38"], ["#18b47b", "#052e20"],
        ["#f59e0b", "#4a1d03"], ["#e3262e", "#3a0609"], ["#a855f7", "#2a0b47"], ["#64748b", "#111827"]
    ]
    function hash(text) {
        let h = 7
        for (let i = 0; i < text.length; ++i) h = (h * 31 + text.charCodeAt(i)) | 0
        return Math.abs(h)
    }
    readonly property var colors: panelPalettes[hash(title) % panelPalettes.length]

    Rectangle {
        id: shell
        anchors.fill: parent
        radius: art.radius
        gradient: Gradient {
            GradientStop { position: 0.0; color: "#1a1f2a" }
            GradientStop { position: 1.0; color: "#07090d" }
        }
        border.color: Theme.alpha("#ffffff", 0.12)

        Rectangle {
            id: bandRect
            x: 1
            y: 1
            width: parent.width - 2
            height: parent.height * 0.1
            radius: art.radius - 1
            color: Theme.accentDeep
            Rectangle { // square off the lower corners
                anchors.bottom: parent.bottom
                width: parent.width
                height: parent.radius
                color: parent.color
            }
            Text {
                anchors.left: parent.left
                anchors.leftMargin: shell.width * 0.07
                anchors.right: regionText.left
                anchors.verticalCenter: parent.verticalCenter
                visible: !art.compact
                text: art.caption.toUpperCase()
                color: "#ffffff"
                elide: Text.ElideRight
                font.pixelSize: Math.max(7, shell.width * 0.058)
                font.weight: Font.Bold
                font.letterSpacing: 1.1
            }
            Text {
                id: regionText
                anchors.right: parent.right
                anchors.rightMargin: shell.width * 0.07
                anchors.verticalCenter: parent.verticalCenter
                visible: !art.compact
                text: art.region
                color: Theme.alpha("#ffffff", 0.8)
                font.pixelSize: Math.max(7, shell.width * 0.052)
                font.weight: Font.Bold
            }
        }
        Rectangle {
            id: panel
            x: parent.width * 0.07
            y: bandRect.y + bandRect.height + parent.height * 0.04
            width: parent.width * 0.86
            height: parent.height * 0.78
            radius: Math.max(3, art.radius * 0.5)
            clip: true
            gradient: Gradient {
                GradientStop { position: 0.0; color: art.colors[0] }
                GradientStop { position: 1.0; color: art.colors[1] }
            }
            border.color: Theme.alpha("#000000", 0.35)

            Repeater {
                model: 4
                Rectangle {
                    required property int index
                    width: panel.width * 1.6
                    height: Math.max(1, panel.height * 0.012)
                    x: -panel.width * 0.2
                    y: panel.height * (0.62 + index * 0.06)
                    color: Theme.alpha("#ffffff", 0.14 - index * 0.03)
                }
            }
            Image {
                id: image
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.margins: art.compact ? 0 : panel.width * 0.06
                height: art.compact ? parent.height : parent.height * 0.5
                visible: art.cover.length > 0 && status === Image.Ready
                source: art.cover
                asynchronous: true
                fillMode: art.compact ? Image.PreserveAspectCrop : Image.PreserveAspectFit
                sourceSize.width: Math.ceil(width * Screen.devicePixelRatio)
                smooth: true
                mipmap: true
            }
            Text {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: panel.width * 0.08
                visible: !art.compact
                text: art.title
                color: "#ffffff"
                style: Text.Raised
                styleColor: Theme.alpha("#000000", 0.4)
                font.pixelSize: Math.max(10, panel.width * 0.1)
                font.weight: Font.Bold
                wrapMode: Text.WordWrap
                maximumLineCount: art.hasImage ? 2 : 4
                elide: Text.ElideRight
                lineHeight: 0.95
            }
        }
    }
    Rectangle {
        anchors.fill: parent
        radius: art.radius
        visible: art.dimmed
        color: Theme.alpha("#000000", 0.5)
    }
}
