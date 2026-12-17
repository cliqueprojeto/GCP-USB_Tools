import QtQuick
import QtQuick.Effects

// A line icon from qrc:/icons, drawn in any color.
Item {
    id: root
    property string name
    property color color: theme.foreground
    implicitWidth: 20
    implicitHeight: 20

    Image {
        id: shape
        anchors.fill: parent
        source: root.name ? "qrc:/icons/" + root.name + ".svg" : ""
        sourceSize: Qt.size(root.width * 2, root.height * 2)
        visible: false
    }
    MultiEffect {
        anchors.fill: parent
        source: shape
        colorization: 1.0
        colorizationColor: root.color
    }
}
