import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A labelled folder choice: what it is for, what was chosen, and a button.
RowLayout {
    id: row
    property string label
    property string hint
    property string path
    signal choose()
    spacing: 12

    AppIcon {
        name: row.path !== "" ? "check" : "folder"
        color: row.path !== "" ? (theme.colors.green || theme.accent) : (theme.colors.muted || theme.foreground)
        Layout.preferredWidth: 20
        Layout.preferredHeight: 20
    }
    ColumnLayout {
        Layout.fillWidth: true
        spacing: 1
        Label {
            text: row.label
            font.bold: true
        }
        Label {
            Layout.fillWidth: true
            text: row.path !== "" ? row.path : row.hint
            elide: row.path !== "" ? Text.ElideMiddle : Text.ElideNone
            wrapMode: row.path !== "" ? Text.NoWrap : Text.Wrap
            color: theme.colors.muted || theme.foreground
            font.pixelSize: 12
        }
    }
    QuietButton {
        text: qsTr("Choose…")
        iconName: "folder"
        enabled: !backend.busy
        onClicked: row.choose()
    }
}
