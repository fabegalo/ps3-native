pragma Singleton
import QtQuick
import NativeLauncher.Backend

// Design tokens: blue-black surfaces with a cool blue accent and ice-blue highlights;
// colour is otherwise used sparingly. Family structure, ps3-native palette.
QtObject {
    readonly property color bg: "#06080c"
    readonly property color bgRaised: "#0a0d13"
    readonly property color sidebar: "#080b10"
    readonly property color surface: "#10141c"
    readonly property color surfaceHigh: "#161b25"
    readonly property color surfaceHover: "#1e2430"
    readonly property color surfaceSunken: "#0c1017"
    readonly property color border: "#222a38"
    readonly property color borderStrong: "#35405a"
    readonly property color accent: "#2f7bff"
    readonly property color accentMid: "#4b8fff"
    readonly property color accentBright: "#6aa5ff"
    readonly property color accentAlt: "#8ab8ff"
    readonly property color accentDeep: "#123b8a"
    readonly property color highlight: "#9fd3ff"
    readonly property color text: "#f2f5fa"
    readonly property color textMuted: "#a3acbe"
    readonly property color textFaint: "#667086"
    readonly property color success: "#3fcf8e"
    readonly property color warning: "#f5a524"
    readonly property color danger: "#ff5f6d"
    readonly property color info: "#7fb2ff"
    // Decoration only.
    readonly property var deco: ["#2f7bff", "#9fd3ff", "#9aa0ad", "#7a3cff"]
    readonly property color backdropA: "#2f7bff"
    readonly property color backdropB: "#7a3cff"

    readonly property real coverAspect: 1.16  // game case height / width
    readonly property int radiusSmall: 6
    readonly property int radius: 10
    readonly property int radiusLarge: 16
    readonly property int gap: 16
    readonly property int pagePadding: 32

    readonly property int captionSize: 12
    readonly property int bodySize: 14
    readonly property int subtitleSize: 16
    readonly property int titleSize: 20
    readonly property int headlineSize: 28

    readonly property bool reduceMotion: Launcher.reduceMotion
    readonly property int fast: reduceMotion ? 0 : 130
    readonly property int normal: reduceMotion ? 0 : 220

    function alpha(c: color, a: real): color { return Qt.rgba(c.r, c.g, c.b, a) }
    function hex(c) { return c.toString().slice(1, 7) }
    // Texts produced by the backend and the importer are English; the catalog translates them.
    function tr(text) { return text ? qsTranslate("Backend", text) : "" }

    function statusLabel(status) {
        switch (status) {
        case "pending": return qsTr("Identifying…")
        case "ready": return qsTr("Ready")
        case "unsupported": return qsTr("No verified profile")
        case "invalid": return qsTr("Not recognized")
        case "missing": return qsTr("Folder missing")
        }
        return status
    }
    function statusColor(status) {
        switch (status) {
        case "ready": return success
        case "unsupported": return warning
        case "invalid":
        case "missing": return danger
        }
        return textMuted
    }
    function statusIcon(status) {
        switch (status) {
        case "pending": return "clock"
        case "ready": return "check-circle"
        case "unsupported": return "layers"
        case "invalid": return "alert"
        case "missing": return "x-circle"
        }
        return "info"
    }
    function statusDescription(entry) {
        if (!entry || !entry.status) return ""
        switch (entry.status) {
        case "pending": return qsTr("The project's CLI is reading PARAM.SFO.")
        case "ready": return entry.kind === "firmware"
                      ? qsTr("Identified by the CLI. The update is read during preparation; it is never executed.")
                      : qsTr("This title revision has a verified preparation profile. Prepare compiles it offline into a native module; Play starts it. A profile is not a gameplay certification.")
        case "unsupported": return tr(entry.error) || qsTr("This title revision has no verified preparation profile yet.")
        case "invalid": return tr(entry.error) || qsTr("The importer did not accept this file.")
        case "missing": return qsTr("The registered folder is not accessible. Reconnect its drive or remove the entry.")
        }
        return ""
    }
    function resultLabel(result) {
        switch (result) {
        case "ok": return qsTr("Last run finished normally")
        case "blocked": return qsTr("Last run stopped at a reported blocker")
        case "failed": return qsTr("Last run failed")
        case "stopped": return qsTr("Last run was stopped")
        }
        return ""
    }
    // PARAM.SFO CATEGORY codes the launcher names; others are shown as they are.
    function categoryName(category) {
        switch (category) {
        case "DG": return qsTr("Disc game")
        case "HG": return qsTr("HDD game")
        case "GD": return qsTr("Game data")
        }
        return category
    }
    // A CLI timestamp: milliseconds or seconds since the epoch, or an ISO date text.
    function when(value) {
        if (value === undefined || value === null || value === "") return ""
        if (typeof value === "number") return Launcher.formatDate(value < 1e11 ? value * 1000 : value)
        const ms = Date.parse(value)
        return isNaN(ms) ? String(value) : Launcher.formatDate(ms)
    }
}
