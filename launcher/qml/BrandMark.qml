import QtQuick
import NativeLauncher

// The launcher's mark (assets/app-icon.svg): a processor die with one wide core and a
// ring of small cores on a dark tile. Original artwork; no console manufacturer mark.
Item {
    id: mark
    property real size: 38
    width: size
    height: size

    Rectangle {
        anchors.fill: parent
        radius: mark.size * 0.26
        gradient: Gradient {
            GradientStop { position: 0; color: "#1c2230" }
            GradientStop { position: 1; color: "#07090e" }
        }
        border.color: Theme.alpha(Theme.accent, 0.7)
        border.width: Math.max(1, mark.size / 38)
    }
    Rectangle {
        x: mark.size * 0.227; y: x
        width: mark.size * 0.547; height: width
        radius: mark.size * 0.1
        color: "transparent"
        border.color: Theme.alpha(Theme.highlight, 0.35)
        border.width: Math.max(1, mark.size / 50)
    }
    Rectangle {
        x: mark.size * 0.383; y: mark.size * 0.328
        width: mark.size * 0.234; height: mark.size * 0.344
        radius: mark.size * 0.047
        gradient: Gradient {
            GradientStop { position: 0; color: Theme.accentBright }
            GradientStop { position: 1; color: Theme.accent }
        }
    }
    Repeater {
        model: [[0.305, 0.336], [0.305, 0.5], [0.305, 0.664], [0.695, 0.336], [0.695, 0.5], [0.695, 0.664]]
        Rectangle {
            required property var modelData
            width: mark.size * 0.07; height: width; radius: width / 2
            x: mark.size * modelData[0] - width / 2
            y: mark.size * modelData[1] - height / 2
            color: Theme.highlight
        }
    }
}
