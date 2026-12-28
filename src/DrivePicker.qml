import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The target drive, shared by every page that writes to one.
PanelCard {
    id: card
    title: qsTr("Drive")
    subtitle: backend.drives.length === 0
              ? (backend.showInternal ? qsTr("No drive found.") : qsTr("Plug in a USB drive or memory card. It appears here by itself."))
              : ""

    RowLayout {
        Layout.fillWidth: true
        spacing: 10

        AppIcon {
            name: "usb"
            color: theme.accent
            Layout.preferredWidth: 28
            Layout.preferredHeight: 28
        }
        ComboBox {
            id: combo
            objectName: "driveCombo"
            Layout.fillWidth: true
            Material.roundedScale: theme.radius
            enabled: !backend.busy && backend.drives.length > 0
            model: backend.drives
            currentIndex: backend.driveIndex
            displayText: backend.drives.length === 0 ? qsTr("No drive") : card.describe(backend.drive)
            delegate: ItemDelegate {
                required property var modelData
                required property int index
                width: ListView.view.width
                text: card.describe(modelData)
                highlighted: combo.highlightedIndex === index
            }
            onActivated: index => backend.driveIndex = index
            // Right-click: what can be done with this drive right here.
            TapHandler {
                acceptedButtons: Qt.RightButton
                enabled: backend.drives.length > 0
                onTapped: driveMenu.popup()
            }
            Menu {
                id: driveMenu
                MenuItem {
                    text: qsTr("Open its partitions in Files")
                    enabled: !backend.busy
                    onTriggered: {
                        const parts = backend.drive.partitions || []
                        for (let i = 0; i < parts.length; ++i) {
                            if (parts[i].mountpoint)
                                backend.openFolder(parts[i].mountpoint)
                            else if (parts[i].fstype)
                                backend.mountAndOpen(parts[i].path)
                        }
                    }
                }
                MenuItem {
                    text: qsTr("Eject safely")
                    enabled: !backend.busy && backend.drive.removable === true
                    onTriggered: backend.eject()
                }
                MenuItem {
                    text: qsTr("Copy the device path")
                    onTriggered: backend.copyText(backend.drive.path)
                }
                MenuItem {
                    text: qsTr("Read the drives again")
                    enabled: !backend.busy
                    onTriggered: backend.refreshDrives()
                }
            }
        }
        QuietButton {
            iconName: "refresh"
            enabled: !backend.busy
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Read the drives again")
            onClicked: backend.refreshDrives()
        }
        QuietButton {
            iconName: "eject"
            enabled: !backend.busy && backend.drives.length > 0 && backend.drive.removable === true
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Eject safely")
            onClicked: backend.eject()
        }
    }
    RowLayout {
        visible: Qt.platform.os === "linux"
        Layout.fillWidth: true
        Switch {
            id: internal
            objectName: "internalSwitch"
            checked: backend.showInternal
            enabled: !backend.busy
            onToggled: backend.showInternal = checked
        }
        Label {
            Layout.fillWidth: true
            text: qsTr("Show internal disks (the disk with the running system is never shown)")
            wrapMode: Text.Wrap
            color: backend.showInternal ? (theme.colors.yellow || theme.foreground) : (theme.colors.muted || theme.foreground)
            font.pixelSize: 12
        }
    }

    function describe(drive) {
        if (!drive || !drive.path)
            return ""
        const kind = drive.transport === "usb" ? "USB" : (drive.transport ? drive.transport.toUpperCase() : "")
        return drive.model + "  ·  " + backend.formatSize(drive.size) + "  ·  " + drive.path + (kind ? "  ·  " + kind : "")
    }
}
