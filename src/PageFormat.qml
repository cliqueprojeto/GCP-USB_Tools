import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Erase a drive and leave one partition with the chosen file system.
ColumnLayout {
    id: page
    spacing: 14
    signal start()
    readonly property bool mac: Qt.platform.os === "osx" || Qt.platform.os === "macos"
    readonly property bool windows: Qt.platform.os === "windows"
    readonly property string table: tableBox.currentIndex === 0 ? "gpt" : "mbr"
    readonly property string fs: ["fat32", "exfat", "ntfs", "ext4", "btrfs"][fsBox.currentIndex]
    readonly property string label: labelField.text
    readonly property bool typing: labelField.activeFocus
    readonly property bool canStart: backend.drives.length > 0 && !backend.busy

    DrivePicker { Layout.fillWidth: true }

    PanelCard {
        Layout.fillWidth: true
        title: qsTr("Format")
        subtitle: qsTr("Everything on the drive is erased. One partition is created with the file system you choose.")

        GridLayout {
            Layout.fillWidth: true
            columns: page.width < 610 ? 1 : 2
            columnSpacing: 16
            rowSpacing: 10

            Label { text: qsTr("Partition scheme") }
            ComboBox {
                id: tableBox
                objectName: "tableBox"
                Layout.fillWidth: true
                Material.roundedScale: theme.radius
                enabled: !backend.busy
                model: [qsTr("GPT — modern computers (UEFI)"), qsTr("MBR — older computers, TVs, cars, cameras")]
            }

            Label { text: qsTr("File system") }
            ComboBox {
                id: fsBox
                objectName: "fsBox"
                Layout.fillWidth: true
                Material.roundedScale: theme.radius
                enabled: !backend.busy
                model: page.mac ? ["FAT32", "exFAT"] : page.windows ? ["FAT32", "exFAT", "NTFS"] : ["FAT32", "exFAT", "NTFS", "ext4", "btrfs"]
                currentIndex: 1
            }

            Label { text: qsTr("Volume label") }
            TextField {
                id: labelField
                objectName: "labelField"
                Layout.fillWidth: true
                Material.roundedScale: theme.radius
                enabled: !backend.busy
                text: "USB"
                maximumLength: page.mac || page.windows || page.fs === "fat32" ? 11 : page.fs === "exfat" ? 15 : 32
                selectByMouse: true
            }
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted || theme.foreground
            font.pixelSize: 12
            text: [
                qsTr("FAT32: works everywhere, including TVs, cars and UEFI boot. Files up to 4 GB."),
                qsTr("exFAT: Windows, macOS and Linux, files of any size. The best choice for moving files."),
                qsTr("NTFS: Windows drives and backups. macOS only reads it."),
                qsTr("ext4: Linux only. Keeps Linux permissions."),
                qsTr("btrfs: Linux only, with compression and snapshots.")
            ][fsBox.currentIndex]
        }
    }

    Item { Layout.fillHeight: true }

    RowLayout {
        Layout.fillWidth: true
        Item { Layout.fillWidth: true }
        AccentButton {
            objectName: "startFormat"
            text: qsTr("Format")
            iconName: "format"
            enabled: page.canStart
            onClicked: page.start()
        }
    }
}
