pragma Singleton
import QtQuick
import NativeLauncher.Backend

// Design tokens: green-black surfaces lit by the project's lime, as in its banner and icon.
// Lime areas carry dark text (accentText).
QtObject {
    readonly property color bg: "#040704"
    readonly property color bgRaised: "#080d08"
    readonly property color sidebar: "#060a06"
    readonly property color surface: "#0d140d"
    readonly property color surfaceHigh: "#141d13"
    readonly property color surfaceHover: "#1b271a"
    readonly property color surfaceSunken: "#090f09"
    readonly property color border: "#1f2c1d"
    readonly property color borderStrong: "#334730"
    readonly property color accent: "#7cc610"
    readonly property color accentMid: "#9be01c"
    readonly property color accentBright: "#aeee35"
    readonly property color accentAlt: "#c8ff4f"
    readonly property color accentDeep: "#4f8a06"
    readonly property color highlight: "#b9f53c"
    readonly property color text: "#f3f8ef"
    readonly property color textMuted: "#a7b5a1"
    readonly property color textFaint: "#6d7d68"
    readonly property color success: "#45d483"
    readonly property color warning: "#f5a524"
    readonly property color danger: "#ff5f6d"
    readonly property color info: "#7fd0c4"
    readonly property color accentText: "#0b1503"
    readonly property color backdropA: "#7cc610"
    readonly property color backdropB: "#1f8f3a"

    readonly property real coverAspect: 1.41  // DVD case height / width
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
        case "unsupported": return qsTr("Not supported yet")
        case "invalid": return qsTr("Not recognized")
        case "missing": return qsTr("File missing")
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
    function reasonText(code, arg) {
        switch (code) {
        case "module": return qsTr("%1 belongs to an extracted game. Add that folder's default.xbe instead; its other executables are prepared with it.").arg(arg)
        case "suffix": return qsTr("Preparation accepts disc images named .iso. Rename %1 or make a copy with that extension.").arg(arg)
        }
        return ""
    }
    function statusDescription(entry) {
        if (!entry || !entry.status) return ""
        switch (entry.status) {
        case "pending": return qsTr("The project's importer is reading the file header.")
        case "ready": return qsTr("Identified by the CLI. Prepare translates it offline; Play starts a native session. Being identified or prepared does not mean that it is playable.")
        case "unsupported": return reasonText(entry.reasonCode, entry.reasonArg)
        case "invalid": return tr(entry.error) || qsTr("The importer did not accept this file.")
        case "missing": return qsTr("The registered file is not accessible. Reconnect its drive or remove the entry.")
        }
        return ""
    }
    function resultLabel(result) {
        switch (result) {
        case "ok": return qsTr("Last run finished normally")
        case "aot-miss": return qsTr("Last session stopped at unprepared code")
        case "failed": return qsTr("Last run failed")
        case "stopped": return qsTr("Last run was stopped")
        }
        return ""
    }
    // Region codes joined by "+", from the executable's region mask.
    function regionName(region) {
        if (!region) return ""
        const names = { "ALL": qsTr("All regions"), "NA": qsTr("North America"), "JP": qsTr("Japan"), "EU": qsTr("Europe / Australia") }
        return region.split("+").map(r => names[r] || r).join(" · ")
    }
    function regionShort(region) { return region === "ALL" ? "" : region.split("+").join(" ") }
    function systemName(system) { return system === "xbox" ? "Xbox" : system }
}
