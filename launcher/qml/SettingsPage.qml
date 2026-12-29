import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import NativeLauncher
import NativeLauncher.Backend

Flickable {
    id: page
    signal requestFolder()

    contentHeight: column.implicitHeight + Theme.pagePadding * 2
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: AppScrollBar {}

    readonly property var tools: Launcher.toolchain

    ColumnLayout {
        id: column
        x: Theme.pagePadding
        y: Theme.pagePadding
        width: Math.min(page.width - Theme.pagePadding * 2, 980)
        spacing: 22

        PageHeader {
            Layout.fillWidth: true
            title: qsTr("Settings")
            subtitle: qsTr("Stored in %1").arg(Launcher.dataDir)
        }

        Card {
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 18
                SectionTitle { text: qsTr("Appearance"); iconName: "sparkles"; Layout.fillWidth: true }
                SettingRow {
                    Layout.fillWidth: true
                    title: qsTr("Language")
                    description: qsTr("Automatic follows the system language.")
                    iconName: "globe"
                    AppComboBox {
                        textRole: "label"
                        valueRole: "key"
                        model: [
                            { key: "auto", label: qsTr("Automatic") },
                            { key: "en", label: "English" },
                            { key: "pt-BR", label: "Português (Brasil)" }
                        ]
                        currentIndex: Math.max(0, ["auto", "en", "pt-BR"].indexOf(Launcher.language))
                        onActivated: Launcher.language = currentValue
                    }
                }
                SettingRow {
                    Layout.fillWidth: true
                    title: qsTr("Library view")
                    iconName: "grid"
                    AppComboBox {
                        textRole: "label"
                        valueRole: "key"
                        model: [{ key: "grid", label: qsTr("Grid") }, { key: "list", label: qsTr("List") }]
                        currentIndex: Launcher.libraryView === "list" ? 1 : 0
                        onActivated: Launcher.libraryView = currentValue
                    }
                }
                SettingRow {
                    Layout.fillWidth: true
                    title: qsTr("Reduce motion")
                    description: qsTr("Disables hover lifts and animated transitions.")
                    iconName: "eye"
                    AppSwitch { checked: Launcher.reduceMotion; onToggled: Launcher.reduceMotion = checked }
                }
            }
        }

        Card {
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 14
                SectionTitle {
                    text: qsTr("Library folders")
                    iconName: "folder"
                    hint: qsTr("Scanned for new files")
                    Layout.fillWidth: true
                    AppButton { text: qsTr("Add folder"); iconName: "plus"; compact: true; onClicked: page.requestFolder() }
                }
                Repeater {
                    model: Launcher.folders
                    delegate: Rectangle {
                        required property string modelData
                        Layout.fillWidth: true
                        implicitHeight: 46
                        radius: Theme.radius
                        color: Theme.surfaceSunken
                        border.color: Theme.border
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 14
                            anchors.rightMargin: 6
                            spacing: 10
                            Icon { name: "folder"; size: 16; color: Theme.textMuted }
                            Text {
                                Layout.fillWidth: true
                                text: modelData
                                color: Theme.text
                                font.family: Launcher.monoFamily
                                font.pixelSize: Theme.captionSize + 1
                                elide: Text.ElideMiddle
                            }
                            IconButton { iconName: "external"; size: 30; tooltip: qsTr("Open"); onClicked: Launcher.openFolder(modelData) }
                            IconButton { iconName: "x"; size: 30; tooltip: qsTr("Stop scanning this folder"); onClicked: Launcher.removeFolder(modelData) }
                        }
                    }
                }
                Text {
                    visible: Launcher.folders.length === 0
                    text: qsTr("No folders. Files added individually are still kept.")
                    color: Theme.textFaint
                    font.pixelSize: Theme.captionSize + 1
                }
                SettingRow {
                    Layout.fillWidth: true
                    title: qsTr("Scan folders on start")
                    description: qsTr("New files are added and changed ones identified again.")
                    iconName: "refresh"
                    AppSwitch { checked: Launcher.scanOnStart; onToggled: Launcher.scanOnStart = checked }
                }
                SettingRow {
                    Layout.fillWidth: true
                    title: qsTr("Download game covers")
                    description: qsTr("Look up game IDs on MobCat and download covers from GitHub. Local artwork takes priority.")
                    iconName: "download"
                    AppSwitch { checked: Launcher.downloadCovers; onToggled: Launcher.downloadCovers = checked }
                }
            }
        }

        Card {
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 16
                SectionTitle {
                    text: qsTr("Preparation tools")
                    iconName: "wrench"
                    hint: qsTr("Used only by Prepare")
                    Layout.fillWidth: true
                    AppButton {
                        text: qsTr("Check again")
                        iconName: "refresh"
                        compact: true
                        busy: Launcher.toolchainChecking
                        onClicked: Launcher.checkToolchain()
                    }
                }
                Text {
                    Layout.fillWidth: true
                    text: qsTr("The installed CLI carries its own Python, translator, Clang, CMake and Ninja. Microsoft's C++ library and Windows SDK come from Visual Studio 2022; when they are missing, the first preparation offers Microsoft's official installer.")
                    color: Theme.textMuted
                    font.pixelSize: Theme.captionSize + 1
                    wrapMode: Text.WordWrap
                }
                Repeater {
                    model: page.tools.tools || []
                    delegate: Rectangle {
                        required property var modelData
                        Layout.fillWidth: true
                        implicitHeight: 52
                        radius: Theme.radius
                        color: Theme.surfaceSunken
                        border.color: Theme.border
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 14
                            anchors.rightMargin: 14
                            spacing: 12
                            Icon { name: modelData.found ? "check-circle" : "alert"; size: 18; stroke: 2; color: modelData.found ? Theme.success : Theme.warning }
                            Text { Layout.preferredWidth: 230; elide: Text.ElideRight; text: Theme.tr(modelData.name); color: Theme.text; font.pixelSize: Theme.bodySize - 1; font.weight: Font.DemiBold }
                            Column {
                                Layout.fillWidth: true
                                spacing: 2
                                Text { width: parent.width; text: modelData.found ? modelData.version : qsTr("Not found"); color: modelData.found ? Theme.textMuted : Theme.warning; font.pixelSize: Theme.captionSize + 1; elide: Text.ElideRight }
                                Text { width: parent.width; visible: modelData.found; text: modelData.path; color: Theme.textFaint; font.family: Launcher.monoFamily; font.pixelSize: Theme.captionSize; elide: Text.ElideMiddle }
                            }
                        }
                    }
                }
                Text {
                    Layout.fillWidth: true
                    visible: (page.tools.problem || "").length > 0
                    text: Theme.tr(page.tools.problem || "")
                    color: Theme.warning
                    font.pixelSize: Theme.captionSize + 1
                    wrapMode: Text.WordWrap
                }
                SettingRow {
                    Layout.fillWidth: true
                    title: qsTr("Discovery probe")
                    description: qsTr("Preparation runs each executable muted and without a window for this long, to find code that the translator cannot see. A disc loader that writes its cache may take up to 3 minutes.")
                    iconName: "clock"
                    AppComboBox {
                        implicitWidth: 150
                        textRole: "label"
                        valueRole: "key"
                        model: [10, 18, 30, 60].map(n => ({ key: n, label: n === 18 ? qsTr("%1 s (default)").arg(n) : qsTr("%1 s").arg(n) }))
                        currentIndex: Math.max(0, model.findIndex(o => o.key === Launcher.probeSeconds))
                        onActivated: Launcher.probeSeconds = currentValue
                    }
                }
            }
        }

        Card {
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 12
                SectionTitle { text: qsTr("Storage"); iconName: "memory"; Layout.fillWidth: true }
                InfoRow { Layout.fillWidth: true; labelWidth: 170; label: Launcher.packaged ? qsTr("Installed package") : qsTr("Project checkout"); value: Launcher.root; mono: true; copyable: true }
                InfoRow { Layout.fillWidth: true; labelWidth: 170; label: qsTr("Library and settings"); value: Launcher.dataDir; mono: true; copyable: true }
                InfoRow { Layout.fillWidth: true; labelWidth: 170; label: qsTr("Preparations and saves"); value: Launcher.cliDataDir; mono: true; copyable: true }
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Library, settings, prepared sessions and their saves live in this .local folder. Each preparation holds a full copy of its media. Keep the folder when you move to a newer package.")
                    color: Theme.textFaint
                    font.pixelSize: Theme.captionSize + 1
                    wrapMode: Text.WordWrap
                }
                RowLayout {
                    spacing: 10
                    AppButton { text: qsTr("Open data folder"); iconName: "folder"; compact: true; onClicked: Launcher.openFolder(Launcher.dataDir) }
                    AppButton { text: qsTr("Open preparations and saves"); iconName: "folder"; compact: true; variant: "ghost"; onClicked: Launcher.openFolder(Launcher.cliDataDir) }
                }
            }
        }
    }
}
