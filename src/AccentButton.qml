import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The main action: accent fill, a caption that reads on any accent.
Button {
    id: button
    property string iconName
    property bool danger: false
    highlighted: true
    focusPolicy: Qt.NoFocus
    Material.roundedScale: theme.radius
    Material.accent: danger ? (theme.colors.red || "#e06c75") : theme.accent
    font.bold: true
    font.pixelSize: 14
    leftPadding: 22
    rightPadding: 22
    contentItem: RowLayout {
        spacing: 8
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
