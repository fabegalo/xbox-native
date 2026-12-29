import QtQuick

// The project's icon (src/content/app-icon.svg), also used by the executables.
Image {
    property real size: 38
    width: size
    height: size
    source: "qrc:/assets/app-icon.svg"
    sourceSize: Qt.size(Math.ceil(size * Screen.devicePixelRatio), Math.ceil(size * Screen.devicePixelRatio))
    fillMode: Image.PreserveAspectFit
    smooth: true
}
