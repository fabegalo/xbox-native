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
            text: qsTr("Concept artwork from the project README, not a runtime screenshot.")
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
                spacing: 12
                SectionTitle { text: qsTr("What this launcher does"); iconName: "sparkles"; Layout.fillWidth: true }
                Repeater {
                    model: [
                        qsTr("Keeps a library of your own discs, extracted games and system files, referenced where they are. Originals are only read."),
                        qsTr("Identifies each file with the project's own CLI. A title, ID or hash says what a file is, not that it runs."),
                        qsTr("Prepare copies the media into a session, translates its x86 code and compiles it with the bundled Clang. To discover code, it runs the title muted and without a window for a few seconds."),
                        qsTr("Play verifies that session and starts it in its own window. Nothing is interpreted or recompiled while it runs."),
                        qsTr("The dashboard is the original one, from your own files. The launcher never imitates it.")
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
                    text: qsTr("Early development. Identified, prepared, rendered and playable are separate states; no game is certified. Development runs on Windows x64 with scripted input reached the menus of two dashboards and gameplay in some titles. Starting a game from the dashboard, returning to it and full playability remain unverified.")
                    color: Theme.textMuted
                    font.pixelSize: Theme.bodySize - 1
                    wrapMode: Text.WordWrap
                    lineHeight: 1.2
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: 10
                    AppButton { text: "README"; iconName: "book"; compact: true; onClicked: Launcher.openProjectFile(Launcher.language === "pt-BR" ? "README.pt-BR.md" : "README.md") }
                    AppButton { visible: !Launcher.packaged; text: qsTr("Development status"); iconName: "check-circle"; compact: true; onClicked: Launcher.openProjectFile("STATUS.md") }
                    AppButton { visible: Launcher.packaged; text: qsTr("Third-party licenses"); iconName: "file"; compact: true; onClicked: Launcher.openProjectFile("tools/licenses") }
                }
            }
        }

        Card {
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 10
                SectionTitle { text: qsTr("Licenses"); iconName: "shield"; Layout.fillWidth: true }
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Project code and this launcher: BSD-3-Clause. The interface uses Qt 6 (Core, Gui, Qml, Quick, Quick Controls, Svg) under the LGPL-3.0, linked dynamically; the Qt libraries can be replaced. The Windows package also carries Python, Capstone, LLVM, CMake, Ninja, the translation SDK and the Microsoft C++ runtime, each under its own license. No game, firmware or prepared game code is distributed.")
                    color: Theme.textMuted
                    font.pixelSize: Theme.bodySize - 1
                    wrapMode: Text.WordWrap
                    lineHeight: 1.2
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
