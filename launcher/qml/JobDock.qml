import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import NativeLauncher
import NativeLauncher.Backend

// The current preparation or session: real CLI stages, progress and output.
Rectangle {
    id: dock
    property bool expanded: false
    readonly property bool running: Launcher.jobRunning
    readonly property string state_: Launcher.jobState
    readonly property color tone: running ? Theme.accentBright
                                : state_ === "succeeded" ? Theme.success
                                : state_ === "failed" ? Theme.danger : Theme.warning
    property double now: Date.now()
    signal showEntry(string id)

    visible: Launcher.jobVisible
    implicitHeight: visible ? (expanded ? 340 : 68) : 0
    Behavior on implicitHeight { NumberAnimation { duration: Theme.normal; easing.type: Easing.OutCubic } }
    color: Theme.bgRaised
    clip: true

    Timer {
        interval: 1000
        repeat: true
        running: dock.running && dock.visible
        onTriggered: dock.now = Date.now()
    }
    Connections {
        target: Launcher
        function onJobChanged() { dock.now = Date.now() }
    }

    Rectangle { anchors.top: parent.top; width: parent.width; height: 1; color: Theme.border }
    ProgressLine {
        anchors.top: parent.top
        width: parent.width
        height: 2
        radius: 0
        visible: dock.running
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 68
            Layout.leftMargin: 20
            Layout.rightMargin: 16
            spacing: 14

            Rectangle {
                Layout.preferredWidth: 36
                Layout.preferredHeight: 36
                radius: 18
                color: Theme.alpha(dock.tone, 0.14)
                border.color: Theme.alpha(dock.tone, 0.4)
                Spinner { visible: dock.running; anchors.centerIn: parent; size: 18; color: dock.tone }
                Icon {
                    visible: !dock.running
                    anchors.centerIn: parent
                    size: 18
                    color: dock.tone
                    name: dock.state_ === "succeeded" ? "check" : dock.state_ === "failed" ? "x" : "alert"
                    stroke: 2.2
                }
            }
            Column {
                Layout.fillWidth: true
                spacing: 3
                Text {
                    width: parent.width
                    text: (Launcher.jobMode === "play" ? qsTr("Session") : qsTr("Preparation")) + "  ·  " + Launcher.jobTitle
                    color: Theme.text
                    font.pixelSize: Theme.bodySize
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                Text {
                    width: parent.width
                    text: dock.running
                          ? Theme.tr(Launcher.jobStage) + (Launcher.jobModule > 1 ? "  ·  " + qsTr("executable %1 of this title").arg(Launcher.jobModule) : "")
                          : Theme.tr(Launcher.jobMessage)
                    color: dock.running ? Theme.textMuted : dock.tone
                    font.pixelSize: Theme.captionSize + 1
                    elide: Text.ElideRight
                }
            }
            Text {
                text: Launcher.formatDuration((Launcher.jobFinishedAt > 0 ? Launcher.jobFinishedAt : dock.now) - Launcher.jobStartedAt)
                color: Theme.textFaint
                font.family: Launcher.monoFamily
                font.pixelSize: Theme.captionSize + 1
            }
            AppButton {
                visible: !dock.running && dock.state_ === "aot-miss"
                compact: true
                variant: "primary"
                iconName: "bolt"
                text: qsTr("Prepare again")
                available: Launcher.actions(Launcher.jobEntryId).canPrepare === true
                reason: Theme.tr(Launcher.actions(Launcher.jobEntryId).reason)
                onClicked: Launcher.prepare(Launcher.jobEntryId)
            }
            Icon { visible: Launcher.jobHasDrive; name: "disc"; size: 18; color: Theme.textMuted }
            AppComboBox {
                visible: Launcher.jobHasDrive
                enabled: !Launcher.jobDriveBusy
                implicitWidth: 230
                textRole: "label"
                valueRole: "key"
                model: [{ key: "", label: Launcher.trayDiscs.length > 0 ? qsTr("Insert a disc") : qsTr("No prepared disc") }].concat(Launcher.trayDiscs)
                // Follows the drive, also after a refused disc.
                currentIndex: Math.max(0, model.findIndex(d => d.key === Launcher.jobDisc))
                Accessible.name: qsTr("Disc in the drive")
                onActivated: Launcher.changeDisc(currentValue)
            }
            AppButton {
                visible: Launcher.jobHasDrive
                compact: true
                iconName: "eject"
                text: qsTr("Eject")
                available: Launcher.jobDisc.length > 0 && !Launcher.jobDriveBusy
                tooltip: qsTr("Opens the drive. A game running from the disc closes and the dashboard returns.")
                onClicked: Launcher.changeDisc("")
            }
            AppButton {
                visible: dock.running
                compact: true
                variant: "danger"
                iconName: "stop"
                text: Launcher.jobMode === "play" ? qsTr("Close session") : qsTr("Cancel")
                tooltip: Launcher.jobMode === "play" ? qsTr("Asks the game window to close, so that it can finish writing its saves") : ""
                onClicked: Launcher.stopJob()
            }
            IconButton {
                visible: !dock.running && Launcher.jobLogs.length > 0
                iconName: "folder"
                tooltip: qsTr("Open the preparation logs")
                onClicked: Launcher.openFolder(Launcher.jobLogs)
            }
            IconButton {
                iconName: "eye"
                tooltip: qsTr("Show in library")
                onClicked: dock.showEntry(Launcher.jobEntryId)
            }
            IconButton {
                iconName: "copy"
                tooltip: qsTr("Copy output")
                onClicked: Launcher.copyText(Launcher.jobLog.text())
            }
            IconButton {
                iconName: dock.expanded ? "chevron-down" : "terminal"
                tooltip: dock.expanded ? qsTr("Hide output") : qsTr("Show output")
                checked: dock.expanded
                onClicked: dock.expanded = !dock.expanded
            }
            IconButton {
                visible: !dock.running
                iconName: "x"
                tooltip: qsTr("Dismiss")
                onClicked: { dock.expanded = false; Launcher.dismissJob() }
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.bottomMargin: 14
            visible: dock.expanded
            radius: Theme.radius
            color: Theme.surfaceSunken
            border.color: Theme.border
            ListView {
                id: log
                anchors.fill: parent
                anchors.margins: 10
                clip: true
                model: Launcher.jobLog
                boundsBehavior: Flickable.StopAtBounds
                property bool follow: true
                onMovementEnded: follow = atYEnd
                onCountChanged: if (follow) Qt.callLater(positionViewAtEnd)
                onVisibleChanged: if (visible) Qt.callLater(positionViewAtEnd)
                ScrollBar.vertical: AppScrollBar {}
                delegate: Text {
                    required property string line
                    width: log.width - 12
                    text: line
                    color: /error|failed|missing indirect branch/i.test(line) ? Theme.danger
                         : line.startsWith("$") || line.startsWith("#") ? Theme.highlight
                         : line.startsWith("[") || line.startsWith("+") ? Theme.textMuted : Theme.text
                    font.family: Launcher.monoFamily
                    font.pixelSize: 12
                    wrapMode: Text.WrapAnywhere
                }
            }
        }
    }
}
