import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Save a whole drive as an .img, to restore later with the Write page.
ColumnLayout {
    id: page
    spacing: 14
    readonly property bool canStart: backend.drives.length > 0 && !backend.busy

    DrivePicker { Layout.fillWidth: true }

    PanelCard {
        Layout.fillWidth: true
        title: qsTr("Back up a drive")
        subtitle: qsTr("Saves the whole drive, every partition included, as one .img file. Write it back later on the Write page to restore the drive exactly as it is now. Nothing on the drive changes.")
        Label {
            Layout.fillWidth: true
            visible: backend.drives.length > 0
            text: qsTr("Needs %1 of free space where you save it.").arg(backend.formatSize(backend.drive.size || 0))
            color: theme.colors.muted || theme.foreground
            font.pixelSize: 12
        }
    }

    Item { Layout.fillHeight: true }

    RowLayout {
        Layout.fillWidth: true
        Item { Layout.fillWidth: true }
        AccentButton {
            objectName: "startBackup"
            text: qsTr("Save as image…")
            iconName: "backup"
            enabled: page.canStart
            onClicked: backend.chooseBackupTarget()
        }
    }
}
