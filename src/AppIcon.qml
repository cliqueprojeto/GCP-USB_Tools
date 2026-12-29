import QtQuick
import QtQuick.Effects

// A line icon from qrc:/icons, drawn in any color.
Item {
    id: root
    property string name
    readonly property bool software: GraphicsInfo.api === GraphicsInfo.Software
    property color color: theme.foreground
    implicitWidth: 20
    implicitHeight: 20

    Rectangle {
        anchors.fill: parent
        anchors.margins: -2
        radius: 4
        visible: root.software && theme.light
        color: "#364154"
    }
    Image {
        id: shape
        anchors.fill: parent
        source: root.name ? "qrc:/icons/" + root.name + ".svg" : ""
        sourceSize: Qt.size(root.width * 2, root.height * 2)
        visible: root.software
    }
    MultiEffect {
        visible: !root.software
        anchors.fill: parent
        source: shape
        colorization: 1.0
        colorizationColor: root.color
    }
}
