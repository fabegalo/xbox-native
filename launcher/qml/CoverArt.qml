import QtQuick
import NativeLauncher
import NativeLauncher.Backend

// Local artwork when the user has some, otherwise a generated case: a translucent green
// shell around a dark sleeve crossed by light beams whose hue derives from the title.
// Original artwork only; it does not reproduce any retail cover or logo.
Item {
    id: art
    property string cover: ""
    property string title: ""
    property string region: ""
    property string caption: ""   // disc or folder
    property bool dimmed: false
    property bool compact: false  // thumbnails: shapes only
    property real radius: Theme.radius
    readonly property real aspect: Theme.coverAspect
    readonly property bool hasImage: cover.length > 0 && image.status === Image.Ready

    readonly property var hues: ["#9be01c", "#35d07f", "#22c3d6", "#4f8dff", "#a472ff", "#ff5f8f", "#ff7a3d", "#f3c52b"]
    function hash(text) {
        let h = 0x811c9dc5 | 0
        for (let i = 0; i < text.length; ++i) h = Math.imul(h ^ text.charCodeAt(i), 16777619)
        return (h ^ (h >>> 15)) >>> 0
    }
    readonly property color tone: hues[hash(title) % hues.length]

    // Case
    Rectangle {
        id: shell
        anchors.fill: parent
        visible: !art.hasImage
        radius: art.radius
        gradient: Gradient {
            GradientStop { position: 0.0; color: "#7fb51f" }
            GradientStop { position: 0.12; color: "#4c7a10" }
            GradientStop { position: 1.0; color: "#2a4708" }
        }
        border.color: Theme.alpha("#ffffff", 0.18)

        // Sleeve
        Rectangle {
            id: sleeve
            x: parent.width * 0.045
            y: x
            width: parent.width - x * 2
            height: parent.height - x * 2
            radius: Math.max(2, art.radius * 0.5)
            clip: true
            color: "#0a0f0a"
            border.color: Theme.alpha("#000000", 0.5)

            Rectangle {
                anchors.fill: parent
                gradient: Gradient {
                    GradientStop { position: 0.0; color: Theme.alpha(art.tone, 0.30) }
                    GradientStop { position: 0.55; color: Theme.alpha(art.tone, 0.10) }
                    GradientStop { position: 1.0; color: "transparent" }
                }
            }
            // Beams, wide and faint below, thin and bright above
            Repeater {
                model: [
                    { angle: 38, width: 0.26, alpha: 0.16 }, { angle: -38, width: 0.26, alpha: 0.16 },
                    { angle: 38, width: 0.09, alpha: 0.55 }, { angle: -38, width: 0.09, alpha: 0.55 }
                ]
                Rectangle {
                    required property var modelData
                    width: sleeve.width * modelData.width
                    height: sleeve.height * 1.6
                    x: sleeve.width * 0.5 - width / 2
                    y: sleeve.height * 0.4 - height / 2
                    rotation: modelData.angle
                    antialiasing: true
                    gradient: Gradient {
                        GradientStop { position: 0.0; color: "transparent" }
                        GradientStop { position: 0.5; color: Theme.alpha(art.tone, modelData.alpha) }
                        GradientStop { position: 1.0; color: "transparent" }
                    }
                }
            }
            // Keeps the title readable over the beams
            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: parent.height * 0.5
                visible: !art.compact
                gradient: Gradient {
                    GradientStop { position: 0.0; color: "transparent" }
                    GradientStop { position: 0.6; color: Theme.alpha("#050805", 0.85) }
                    GradientStop { position: 1.0; color: "#050805" }
                }
            }
            Text {
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.margins: sleeve.width * 0.075
                visible: !art.compact && art.caption.length > 0
                text: art.caption.toUpperCase()
                color: Theme.alpha("#ffffff", 0.75)
                font.pixelSize: Math.max(7, sleeve.width * 0.06)
                font.weight: Font.Bold
                font.letterSpacing: 1.4
            }
            Text {
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: sleeve.width * 0.075
                visible: !art.compact && art.region.length > 0
                text: art.region
                color: Theme.alpha("#ffffff", 0.75)
                font.pixelSize: Math.max(7, sleeve.width * 0.06)
                font.weight: Font.Bold
                font.letterSpacing: 0.8
            }
            Column {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: sleeve.width * 0.075
                visible: !art.compact
                spacing: sleeve.width * 0.05
                Text {
                    width: parent.width
                    text: art.title
                    color: "#ffffff"
                    font.pixelSize: Math.max(10, sleeve.width * 0.105)
                    font.weight: Font.Black
                    wrapMode: Text.WordWrap
                    maximumLineCount: 4
                    elide: Text.ElideRight
                    lineHeight: 0.95
                }
                Rectangle {
                    width: sleeve.width * 0.22
                    height: Math.max(2, sleeve.width * 0.018)
                    radius: height / 2
                    color: art.tone
                }
            }
        }
    }
    Rectangle {
        anchors.fill: parent
        visible: art.hasImage
        radius: art.radius
        color: Theme.surfaceSunken
        border.color: Theme.alpha("#ffffff", 0.08)
    }
    Image {
        id: image
        anchors.fill: parent
        anchors.margins: 1
        visible: art.hasImage
        source: art.cover
        asynchronous: true
        fillMode: Image.PreserveAspectCrop
        sourceSize.width: Math.ceil(width * Screen.devicePixelRatio)
        smooth: true
        mipmap: true
    }
    Rectangle {
        anchors.fill: parent
        radius: art.radius
        visible: art.dimmed
        color: Theme.alpha("#000000", 0.5)
    }
}
