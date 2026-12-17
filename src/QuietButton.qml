import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A secondary action: outlined, with an optional icon.
Button {
    id: button
    property string iconName
    flat: true
    focusPolicy: Qt.NoFocus
    Material.roundedScale: theme.radius
    background: Rectangle {
        radius: Math.min(6, theme.radius)
        color: button.hovered ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08) : "transparent"
        border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, button.enabled ? 0.22 : 0.08)
        implicitHeight: 38
    }
    contentItem: RowLayout {
        spacing: 8
        Item { Layout.fillWidth: true }
        opacity: button.enabled ? 1 : 0.45
        AppIcon {
            visible: button.iconName !== ""
            name: button.iconName
            color: theme.foreground
            Layout.preferredWidth: 16
            Layout.preferredHeight: 16
        }
        Label {
            visible: button.text !== ""
            text: button.text
            font.pixelSize: 13
            color: theme.foreground
        }
        Item { Layout.fillWidth: true }
    }
}
