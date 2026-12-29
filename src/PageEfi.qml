import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// EFI partitions and the OpenCore EFI on one of them: kexts in load order,
// boot arguments, a health check and dated backups of config.plist.
ColumnLayout {
    id: page
    spacing: 14
    readonly property bool typing: bootArgsField.activeFocus || restoreDialog.opened
    readonly property bool open: efi.efi !== ""

    PanelCard {
        Layout.fillWidth: true
        title: qsTr("EFI partitions")
        subtitle: backend.efiPartitions.length === 0 ? qsTr("No EFI partition found on the drives.") : ""

        Repeater {
            model: backend.efiPartitions
            delegate: RowLayout {
                id: partRow
                required property var modelData
                Layout.fillWidth: true
                spacing: 12
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: partMenu.popup()
                }
                Menu {
                    id: partMenu
                    MenuItem {
                        text: qsTr("Manage kexts")
                        enabled: partRow.modelData.mountpoint !== ""
                        onTriggered: efi.open(partRow.modelData.mountpoint)
                    }
                    MenuItem {
                        text: qsTr("Open in Files")
                        enabled: partRow.modelData.mountpoint !== ""
                        onTriggered: backend.openFolder(partRow.modelData.mountpoint)
                    }
                    MenuItem {
                        text: qsTr("Mount and open")
                        enabled: partRow.modelData.mountpoint === ""
                        onTriggered: backend.mountPartition(partRow.modelData.path)
                    }
                    MenuItem {
                        text: qsTr("Unmount")
                        enabled: partRow.modelData.mountpoint !== "" && !partRow.modelData.system
                        onTriggered: backend.unmountPartition(partRow.modelData.path)
                    }
                    MenuItem {
                        text: qsTr("Copy the device path")
                        onTriggered: backend.copyText(partRow.modelData.path)
                    }
                }
                AppIcon {
                    name: "chip"
                    objectName: "efiPartitionIcon"
                    color: partRow.modelData.mountpoint ? theme.accent : (theme.colors.muted || theme.foreground)
                    Layout.preferredWidth: 22
                    Layout.preferredHeight: 22
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    Label {
                        Layout.fillWidth: true
                        text: partRow.modelData.model + "  ·  " + partRow.modelData.path
                              + (partRow.modelData.label ? "  ·  " + partRow.modelData.label : "")
                        elide: Text.ElideRight
                        font.bold: true
                    }
                    Label {
                        Layout.fillWidth: true
                        text: (partRow.modelData.mountpoint ? qsTr("Mounted at %1").arg(partRow.modelData.mountpoint) : qsTr("Not mounted"))
                              + "  ·  " + backend.formatSize(partRow.modelData.size)
                              + (partRow.modelData.system ? "  ·  " + qsTr("system disk") : "")
                        elide: Text.ElideRight
                        color: theme.colors.muted || theme.foreground
                        font.pixelSize: 12
                    }
                }
                QuietButton {
                    visible: partRow.modelData.mountpoint !== ""
                    text: qsTr("Open")
                    iconName: "folder"
                    onClicked: efi.open(partRow.modelData.mountpoint)
                }
                QuietButton {
                    visible: partRow.modelData.mountpoint !== "" && !partRow.modelData.system
                    text: qsTr("Unmount")
                    iconName: "eject"
                    onClicked: {
                        if (efi.efi.indexOf(partRow.modelData.mountpoint) === 0)
                            efi.close()
                        backend.unmountPartition(partRow.modelData.path)
                    }
                }
                QuietButton {
                    visible: partRow.modelData.mountpoint === ""
                    text: qsTr("Mount and open")
                    iconName: "chip"
                    onClicked: backend.mountPartition(partRow.modelData.path)
                }
            }
        }
        GridLayout {
            Layout.fillWidth: true
            columns: page.width < 730 ? 1 : 3
            Label {
                Layout.fillWidth: true
                text: qsTr("Opens the OpenCore EFI on the internal disk automatically — to add a kext (e.g. the AMD iGPU driver).")
                wrapMode: Text.Wrap
                color: theme.colors.muted || theme.foreground
                font.pixelSize: 12
            }
            QuietButton {
                objectName: "openEfiFolder"
                text: qsTr("Open an EFI folder…")
                iconName: "folder"
                onClicked: efi.chooseFolder()
            }
            AccentButton {
                objectName: "openOpenCoreEfi"
                text: qsTr("Open the OpenCore EFI")
                iconName: "chip"
                onClicked: backend.openOpenCoreEfi()
            }
        }
    }

    PanelCard {
        Layout.fillWidth: true
        visible: page.open
        title: qsTr("Full EFI backup")
        subtitle: efi.efi
        GridLayout {
            Layout.fillWidth: true
            enabled: !backend.busy
            columns: page.width < 560 ? 1 : 2
            QuietButton {
                text: qsTr("Back up EFI…")
                iconName: "backup"
                onClicked: efi.chooseSnapshot(false)
            }
            QuietButton {
                text: qsTr("Restore EFI…")
                iconName: "folder"
                onClicked: efi.chooseSnapshot(true)
            }
        }
    }

    Connections {
        target: efi
        function onConfirmRestore(backup, destination) {
            restoreDialog.backup = backup
            restoreDialog.destination = destination
            restoreDialog.open()
        }
    }
    Popup {
        id: restoreDialog
        property string backup
        property string destination
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(500, parent.width - 40)
        modal: true
        focus: true
        padding: 22
        background: Rectangle {
            color: theme.background
            radius: theme.radius
            border.color: theme.accent
        }
        ColumnLayout {
            width: restoreDialog.availableWidth
            spacing: 16
            Label {
                text: qsTr("Restore the entire EFI?")
                font.bold: true
                font.pixelSize: 18
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: qsTr("Backup: %1\nDestination: %2\n\nUse only a trusted backup for this computer. The current EFI will be kept alongside it.").arg(restoreDialog.backup).arg(restoreDialog.destination)
            }
            RowLayout {
                Item { Layout.fillWidth: true }
                QuietButton { text: qsTr("Cancel"); onClicked: restoreDialog.close() }
                AccentButton {
                    text: qsTr("Restore EFI")
                    danger: true
                    enabled: !backend.busy
                    onClicked: {
                        restoreDialog.close()
                        efi.confirmSnapshot(restoreDialog.backup, restoreDialog.destination)
                    }
                }
            }
        }
    }

    // What the last change did, in a band that stays until the next one.
    Rectangle {
        Layout.fillWidth: true
        visible: efi.message !== ""
        implicitHeight: messageLabel.implicitHeight + 20
        radius: Math.min(6, theme.radius)
        color: Qt.rgba(messageColor.r, messageColor.g, messageColor.b, 0.14)
        border.color: messageColor
        readonly property color messageColor: efi.messageIsError ? (theme.colors.red || "#e06c75") : (theme.colors.green || theme.accent)
        Label {
            id: messageLabel
            anchors.fill: parent
            anchors.margins: 10
            text: efi.message
            wrapMode: Text.Wrap
        }
    }

    GridLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        visible: page.open
        columns: page.width < 850 ? 1 : 2
        columnSpacing: 14
        rowSpacing: 14

        PanelCard {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredWidth: 500
            title: qsTr("Kexts, in load order")
            subtitle: efi.efi

            ListView {
                id: kextList
                objectName: "kextList"
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 160
                clip: true
                model: efi.kexts
                spacing: 2
                ScrollBar.vertical: ScrollBar {}
                delegate: Rectangle {
                    id: kextRow
                    required property var modelData
                    required property int index
                    width: ListView.view.width
                    height: 40
                    radius: Math.min(4, theme.radius)
                    color: hover.hovered ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05) : "transparent"
                    HoverHandler { id: hover }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: kextRow.modelData.plugin ? 30 : 6
                        anchors.rightMargin: 6
                        spacing: 6
                        Label {
                            text: (kextRow.index + 1) + "."
                            color: theme.colors.muted || theme.foreground
                            font.pixelSize: 12
                            Layout.preferredWidth: Math.max(26, implicitWidth)
                        }
                        Label {
                            Layout.fillWidth: true
                            text: kextRow.modelData.name
                            elide: Text.ElideRight
                            opacity: kextRow.modelData.enabled ? 1 : 0.5
                            font.bold: !kextRow.modelData.plugin
                        }
                        Label {
                            visible: !kextRow.modelData.present
                            text: qsTr("missing")
                            color: theme.colors.red || "#e06c75"
                            font.pixelSize: 12
                        }
                        Switch {
                            checked: kextRow.modelData.enabled
                            onToggled: efi.setKextEnabled(kextRow.index, checked)
                        }
                        QuietButton {
                            iconName: "up"
                            enabled: kextRow.index > 0
                            onClicked: efi.moveKext(kextRow.index, -1)
                        }
                        QuietButton {
                            iconName: "down"
                            enabled: kextRow.index < kextList.count - 1
                            onClicked: efi.moveKext(kextRow.index, 1)
                        }
                        QuietButton {
                            iconName: "trash"
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Remove")
                            onClicked: efi.removeKext(kextRow.index)
                        }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: qsTr("A new kext is placed after the kexts it depends on (Lilu, VirtualSMC).")
                    wrapMode: Text.Wrap
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                }
                AccentButton {
                    objectName: "addKext"
                    text: qsTr("Add kext…")
                    iconName: "plus"
                    onClicked: efi.chooseKext()
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredWidth: 370
            spacing: 14

            PanelCard {
                Layout.fillWidth: true
                title: qsTr("Boot")
                subtitle: efi.product ? qsTr("SMBIOS: %1").arg(efi.product) : ""
                Label { Layout.fillWidth: true; wrapMode: Text.Wrap; text: qsTr("Boot arguments (boot-args)") }
                RowLayout {
                    Layout.fillWidth: true
                    TextField {
                        id: bootArgsField
                        objectName: "bootArgsField"
                        Layout.fillWidth: true
                        text: efi.bootArgs
                        font.family: "monospace"
                        selectByMouse: true
                        Material.roundedScale: theme.radius
                    }
                    QuietButton {
                        text: qsTr("Save")
                        iconName: "check"
                        enabled: bootArgsField.text !== efi.bootArgs
                        onClicked: efi.saveBootArgs(bootArgsField.text)
                    }
                }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Add -v to see what macOS is doing while it starts.")
                    wrapMode: Text.Wrap
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                }
            }

            PanelCard {
                Layout.fillWidth: true
                title: qsTr("Health check")
                RowLayout {
                    visible: efi.problems.length === 0
                    AppIcon {
                        name: "check"
                        color: theme.colors.green || theme.accent
                        Layout.preferredWidth: 18
                        Layout.preferredHeight: 18
                    }
                    Label { text: qsTr("No problems found") }
                }
                Repeater {
                    model: efi.problems
                    delegate: RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        AppIcon {
                            name: "warning"
                            color: theme.colors.yellow || theme.foreground
                            Layout.preferredWidth: 16
                            Layout.preferredHeight: 16
                        }
                        Label {
                            Layout.fillWidth: true
                            text: modelData.text
                            wrapMode: Text.Wrap
                            font.pixelSize: 12
                        }
                    }
                }
            }

            PanelCard {
                Layout.fillWidth: true
                title: qsTr("Backups of config.plist")
                subtitle: efi.backups.length === 0 ? qsTr("A dated copy is kept before every change.") : ""
                RowLayout {
                    Layout.fillWidth: true
                    visible: efi.backups.length > 0
                    ComboBox {
                        id: backupBox
                        Layout.fillWidth: true
                        model: efi.backups
                        Material.roundedScale: theme.radius
                    }
                    QuietButton {
                        text: qsTr("Restore")
                        onClicked: efi.restoreBackup(backupBox.currentText)
                    }
                }
                RowLayout {
                    QuietButton {
                        text: qsTr("Show in Files")
                        iconName: "external"
                        onClicked: backend.openFolder(efi.efi + "/OC")
                    }
                    QuietButton {
                        text: qsTr("Close")
                        onClicked: efi.close()
                    }
                }
            }
            Item { Layout.fillHeight: true }
        }
    }

    Item {
        Layout.fillHeight: true
        visible: !page.open
    }
}
