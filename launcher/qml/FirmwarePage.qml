import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import NativeLauncher
import NativeLauncher.Backend

Flickable {
    id: page
    signal requestImport()

    contentHeight: column.implicitHeight + Theme.pagePadding * 2
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: AppScrollBar {}

    ConfirmDialog {
        id: removeDialog
        property string entryId: ""
        title: qsTr("Remove this file from the launcher?")
        message: qsTr("Only the reference is removed; the file stays where it is.")
        confirmText: qsTr("Remove")
        destructive: true
        onConfirmed: Launcher.removeEntry(entryId)
    }

    ConfirmDialog {
        id: deleteDialog
        property string entryId: ""
        title: qsTr("Delete the preparation of “%1”?").arg(qsTr("Original dashboard"))
        message: qsTr("The prepared copy and its native code are deleted. The original file is not touched, and the saves are kept for the next preparation.")
        confirmText: qsTr("Delete")
        destructive: true
        onConfirmed: Launcher.deletePreparation(entryId)
    }
    readonly property var systemActions: {
        Launcher.revision
        const id = Launcher.firmwareSlots[0].activeId
        return id.length > 0 ? Launcher.actions(id) : ({})
    }

    ColumnLayout {
        id: column
        x: Theme.pagePadding
        y: Theme.pagePadding
        width: page.width - Theme.pagePadding * 2
        spacing: 22

        PageHeader {
            Layout.fillWidth: true
            title: Theme.tr(Launcher.brand.firmwarePage)
            subtitle: qsTr("The original dashboard and other files from your own console, read in place. Nothing is bundled or modified.")
            AppButton { text: qsTr("Rescan"); iconName: "refresh"; variant: "ghost"; onClicked: Launcher.rescan() }
            AppButton { text: qsTr("Add system file"); iconName: "plus"; variant: "primary"; onClicked: page.requestImport() }
        }

        Repeater {
            model: Launcher.firmwareSlots
            delegate: Card {
                id: slotCard
                required property var modelData
                readonly property var roles: modelData.roles || [modelData.role]
                Layout.fillWidth: true
                glow: modelData.ready
                ColumnLayout {
                    anchors.fill: parent
                    spacing: 16
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16
                        Rectangle {
                            Layout.preferredWidth: 52
                            Layout.preferredHeight: 52
                            Layout.alignment: Qt.AlignTop
                            radius: 14
                            gradient: Gradient {
                                GradientStop { position: 0; color: Theme.alpha(Theme.accent, 0.35) }
                                GradientStop { position: 1; color: Theme.alpha(Theme.accent, 0.08) }
                            }
                            border.color: Theme.alpha(Theme.accentBright, 0.4)
                            Icon { anchors.centerIn: parent; name: slotCard.modelData.icon; size: 26; color: Theme.highlight }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            RowLayout {
                                spacing: 10
                                Text {
                                    text: Theme.tr(slotCard.modelData.title)
                                    color: Theme.text
                                    font.pixelSize: Theme.titleSize
                                    font.weight: Font.Bold
                                }
                                Badge {
                                    readonly property bool optional: !slotCard.modelData.ready && slotCard.modelData.optional === true
                                    text: slotCard.modelData.ready ? qsTr("Identified") : optional ? qsTr("Optional") : qsTr("Missing")
                                    tone: slotCard.modelData.ready ? Theme.success : optional ? Theme.textMuted : Theme.warning
                                    iconName: slotCard.modelData.ready ? "check-circle" : optional ? "info" : "alert"
                                }
                            }
                            Text {
                                Layout.fillWidth: true
                                text: Theme.tr(slotCard.modelData.description)
                                color: Theme.textMuted
                                font.pixelSize: Theme.bodySize - 1
                                wrapMode: Text.WordWrap
                                lineHeight: 1.2
                            }
                            Flow {
                                Layout.fillWidth: true
                                Layout.topMargin: 4
                                spacing: 6
                                Badge { small: true; iconName: "file"; text: Theme.tr(slotCard.modelData.expected); tone: Theme.textMuted }
                            }
                        }
                    }

                    // Files found for this role; the selected dashboard is the one Prepare and Start use.
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Repeater {
                            model: Launcher.firmware
                            delegate: Rectangle {
                                id: fileRow
                                required property string entryId
                                required property string role
                                required property string title
                                required property string path
                                required property string status
                                required property string error
                                required property real preparedAt
                                readonly property bool prepared: preparedAt > 0
                                readonly property bool selectable: status === "ready" && slotCard.modelData.selectable === true
                                readonly property bool active: slotCard.modelData.activeId === entryId
                                                               || (slotCard.modelData.activeIds || []).indexOf(entryId) >= 0
                                readonly property var info: Launcher.revision >= 0 ? Launcher.entry(entryId) : ({})
                                visible: slotCard.roles.indexOf(role) >= 0
                                Layout.fillWidth: true
                                Layout.preferredHeight: visible ? 64 : 0
                                radius: Theme.radius
                                color: active ? Theme.alpha(Theme.accent, 0.12) : rowMouse.containsMouse ? Theme.surfaceHover : Theme.surfaceSunken
                                border.color: active ? Theme.alpha(Theme.accentBright, 0.5) : Theme.border
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 14
                                    anchors.rightMargin: 10
                                    spacing: 12
                                    Rectangle {
                                        visible: slotCard.modelData.selectable === true
                                        width: 18; height: 18; radius: 9
                                        color: "transparent"
                                        border.width: 2
                                        border.color: fileRow.active ? Theme.highlight : Theme.borderStrong
                                        Rectangle { anchors.centerIn: parent; width: 8; height: 8; radius: 4; color: Theme.highlight; visible: fileRow.active }
                                    }
                                    Column {
                                        Layout.fillWidth: true
                                        spacing: 3
                                        Text {
                                            width: parent.width
                                            text: slotCard.modelData.selectable === true ? fileRow.title + (fileRow.prepared ? "  ·  " + qsTr("Prepared") : "")
                                                : (fileRow.info.fileName || "") + (slotCard.roles.length > 1 ? "  ·  " + Theme.tr(fileRow.title) : "")
                                            color: Theme.text
                                            font.pixelSize: Theme.bodySize - 1
                                            font.weight: Font.DemiBold
                                            elide: Text.ElideMiddle
                                        }
                                        Text {
                                            width: parent.width
                                            text: fileRow.status === "ready" ? fileRow.path : Theme.tr(fileRow.error) || Theme.statusLabel(fileRow.status)
                                            color: fileRow.status === "ready" ? Theme.textFaint : Theme.statusColor(fileRow.status)
                                            font.pixelSize: Theme.captionSize
                                            font.family: fileRow.status === "ready" ? Launcher.monoFamily : Qt.application.font.family
                                            elide: Text.ElideMiddle
                                        }
                                    }
                                    Text {
                                        visible: (fileRow.info.sha256 || "").length > 0 && fileRow.width > 560
                                        text: "SHA-256 " + (fileRow.info.sha256 || "").slice(0, 12) + "…"
                                        color: Theme.textFaint
                                        font.family: Launcher.monoFamily
                                        font.pixelSize: Theme.captionSize
                                    }
                                    StatusBadge { status: fileRow.status; small: true }
                                    IconButton { iconName: "copy"; size: 30; tooltip: qsTr("Copy SHA-256"); visible: (fileRow.info.sha256 || "").length > 0; onClicked: Launcher.copyText(fileRow.info.sha256) }
                                    IconButton { iconName: "folder"; size: 30; tooltip: qsTr("Show file"); onClicked: Launcher.openFolder(fileRow.path) }
                                    IconButton { iconName: "trash"; size: 30; tint: Theme.danger; tooltip: qsTr("Remove"); onClicked: { removeDialog.entryId = fileRow.entryId; removeDialog.open() } }
                                }
                                MouseArea {
                                    id: rowMouse
                                    anchors.fill: parent
                                    z: -1
                                    hoverEnabled: true
                                    cursorShape: fileRow.selectable ? Qt.PointingHandCursor : Qt.ArrowCursor
                                    onClicked: if (fileRow.selectable) Launcher.setActiveFirmware(fileRow.role, fileRow.entryId)
                                }
                            }
                        }
                        Rectangle {
                            Layout.fillWidth: true
                            visible: slotCard.modelData.count === 0
                            implicitHeight: 92
                            radius: Theme.radius
                            color: Theme.surfaceSunken
                            border.color: Theme.border
                            ColumnLayout {
                                anchors.centerIn: parent
                                width: parent.width - 40
                                spacing: 6
                                Text {
                                    Layout.fillWidth: true
                                    horizontalAlignment: Text.AlignHCenter
                                    text: qsTr("Not found yet. Place your dump here, or add it from anywhere:")
                                    color: Theme.textMuted
                                    font.pixelSize: Theme.captionSize + 1
                                    wrapMode: Text.WordWrap
                                }
                                Text {
                                    Layout.fillWidth: true
                                    horizontalAlignment: Text.AlignHCenter
                                    text: slotCard.modelData.folder
                                    color: Theme.highlight
                                    font.family: Launcher.monoFamily
                                    font.pixelSize: Theme.captionSize
                                    elide: Text.ElideMiddle
                                }
                            }
                        }
                    }
                    // The original system: started like a game, with an optional prepared disc in the drive.
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 12
                        visible: slotCard.modelData.selectable === true && slotCard.modelData.ready
                        SettingRow {
                            Layout.fillWidth: true
                            title: qsTr("Disc at startup")
                            description: Launcher.trayDiscs.length > 0 ? qsTr("With a disc already in the drive, the console opens the game at once. Leave it empty to see the dashboard first, then insert a disc from the session bar.")
                                                                       : qsTr("Prepare a game in the library to be able to mount it here.")
                            iconName: "disc"
                            AppComboBox {
                                implicitWidth: 260
                                textRole: "label"
                                valueRole: "key"
                                model: [{ key: "", label: qsTr("Empty") }].concat(Launcher.trayDiscs)
                                currentIndex: Math.max(0, model.findIndex(d => d.key === Launcher.trayDisc))
                                onActivated: Launcher.trayDisc = currentValue
                            }
                        }
                        RowLayout {
                            spacing: 10
                            AppButton {
                                text: page.systemActions.prepared === "ready" || !page.systemActions.canPlay ? qsTr("Start dashboard") : qsTr("Prepare and start")
                                iconName: "play"
                                variant: "primary"
                                available: page.systemActions.canPlay === true
                                reason: Theme.tr(page.systemActions.reason || "")
                                onClicked: Launcher.play(slotCard.modelData.activeId)
                            }
                            AppButton {
                                text: (page.systemActions.prepared || "").length > 0 ? qsTr("Prepare again") : qsTr("Prepare")
                                iconName: "bolt"
                                available: page.systemActions.canPrepare === true
                                reason: Theme.tr(page.systemActions.reason || "")
                                onClicked: Launcher.prepare(slotCard.modelData.activeId)
                            }
                            AppButton {
                                visible: (page.systemActions.prepared || "").length > 0
                                text: qsTr("Delete preparation")
                                iconName: "trash"
                                variant: "danger"
                                available: !Launcher.jobRunning
                                reason: qsTr("Another job is running")
                                onClicked: { deleteDialog.entryId = slotCard.modelData.activeId; deleteDialog.open() }
                            }
                        }
                        Text {
                            Layout.fillWidth: true
                            visible: page.systemActions.prepared === "stale"
                            text: qsTr("This preparation is from another version of the file or of the tools. Prepare again; its saves are kept.")
                            color: Theme.warning
                            font.pixelSize: Theme.captionSize + 1
                            wrapMode: Text.WordWrap
                        }
                    }
                    RowLayout {
                        spacing: 10
                        AppButton { text: qsTr("Add file"); iconName: "plus"; compact: true; onClicked: page.requestImport() }
                        AppButton { text: qsTr("Open expected folder"); iconName: "folder"; compact: true; variant: "ghost"; onClicked: Launcher.openFolder(slotCard.modelData.folder) }
                    }
                }
            }
        }

        Card {
            Layout.fillWidth: true
            RowLayout {
                anchors.fill: parent
                spacing: 14
                Icon { name: "shield"; size: 22; color: Theme.textMuted; Layout.alignment: Qt.AlignTop }
                Text {
                    Layout.fillWidth: true
                    text: qsTr("A name or a size does not prove what a file is: compare its SHA-256 with a reference you trust. Never share these files.")
                    color: Theme.textMuted
                    font.pixelSize: Theme.captionSize + 1
                    wrapMode: Text.WordWrap
                    lineHeight: 1.2
                }
            }
        }
    }
}
