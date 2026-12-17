import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A titled panel: the app's building block.
Rectangle {
    id: card
    property string title
    property string subtitle
    default property alias content: body.data
    implicitHeight: column.implicitHeight + 36
    radius: Math.max(theme.radius, 0)
    color: theme.colors.lighter_background || Qt.lighter(theme.background, 1.15)
    border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.margins: 18
        spacing: 12

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            visible: card.title !== ""
            Label {
                text: card.title
                font.pixelSize: 11
                font.bold: true
                font.letterSpacing: 1.4
                font.capitalization: Font.AllUppercase
                color: theme.accent
            }
            Label {
                Layout.fillWidth: true
                visible: card.subtitle !== ""
                text: card.subtitle
                wrapMode: Text.Wrap
                color: theme.colors.muted || theme.foreground
                font.pixelSize: 13
            }
        }
        ColumnLayout {
            id: body
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 10
        }
    }
}
