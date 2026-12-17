import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The main action. Its own accent-filled background, with a soft top
// highlight for depth, a lift on hover, a press that sinks in, and a
// disabled state that still reads as the primary action rather than a dead
// grey slab.
Button {
    id: button
    property string iconName
    property bool danger: false
    focusPolicy: Qt.NoFocus
    font.bold: true
    font.pixelSize: 14
    leftPadding: 24
    rightPadding: 24
    topPadding: 11
    bottomPadding: 11
    implicitHeight: Math.max(implicitContentHeight + topPadding + bottomPadding, 42)

    readonly property color base: danger ? (theme.colors.red || "#e06c75") : theme.accent
    // Hover lifts the colour a little, a press pushes it down; disabled keeps
    // the hue but fades it, so it still looks like the primary button.
    readonly property color fill: !enabled ? Qt.rgba(base.r, base.g, base.b, 0.32)
                                 : button.pressed ? Qt.darker(base, 1.18)
                                 : button.hovered ? Qt.lighter(base, 1.12) : base

    background: Item {
        implicitWidth: 120
        implicitHeight: 42
        // A soft shadow under the button, stronger on hover, gone when pressed.
        Rectangle {
            anchors.fill: fill
            anchors.topMargin: button.pressed ? 1 : 3
            radius: fill.radius
            color: Qt.rgba(0, 0, 0, button.enabled ? (button.hovered && !button.pressed ? 0.28 : 0.18) : 0)
            z: -1
            Behavior on anchors.topMargin { NumberAnimation { duration: 90 } }
            Behavior on color { ColorAnimation { duration: 120 } }
        }
        Rectangle {
            id: fill
            anchors.fill: parent
            anchors.topMargin: button.pressed ? 1 : 0
            radius: Math.max(theme.radius, 6)
            color: button.fill
            Behavior on color { ColorAnimation { duration: 120 } }
            Behavior on anchors.topMargin { NumberAnimation { duration: 90 } }
            // A faint lighter band across the top, the way a raised key catches light.
            Rectangle {
                width: parent.width
                height: parent.height / 2
                radius: parent.radius
                gradient: Gradient {
                    GradientStop { position: 0.0; color: Qt.rgba(1, 1, 1, button.enabled ? 0.16 : 0.05) }
                    GradientStop { position: 1.0; color: "transparent" }
                }
            }
            // A hairline edge so it stays crisp on a light theme.
            Rectangle {
                anchors.fill: parent
                radius: parent.radius
                color: "transparent"
                border.width: 1
                border.color: Qt.rgba(0, 0, 0, 0.12)
            }
        }
    }

    contentItem: RowLayout {
        spacing: 9
        opacity: button.enabled ? 1 : 0.7
        Item { Layout.fillWidth: true }
        AppIcon {
            visible: button.iconName !== ""
            name: button.iconName
            color: theme.accentForeground
            Layout.preferredWidth: 18
            Layout.preferredHeight: 18
        }
        Label {
            text: button.text
            font: button.font
            color: theme.accentForeground
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        Item { Layout.fillWidth: true }
    }
}
