import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Write an image: Linux and hybrid ISOs byte for byte, compressed images on
// the fly, Windows Setup unpacked to FAT32.
ColumnLayout {
    id: page
    spacing: 14
    signal start()
    property alias verify: verifyBox.checked
    readonly property var image: backend.image
    readonly property bool hasImage: image.path !== undefined && image.path !== ""
    readonly property bool canStart: hasImage && backend.drives.length > 0 && !backend.busy && image.kind !== "dmg" && image.kind !== "unknown"

    DrivePicker { Layout.fillWidth: true }

    PanelCard {
        Layout.fillWidth: true
        title: qsTr("Image")
        subtitle: page.hasImage ? "" : qsTr("ISO, IMG, RAW or compressed (.xz, .gz, .zst, .bz2). Linux, Windows, utilities, Raspberry Pi and more.")

        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            AppIcon {
                name: "write"
                color: theme.accent
                Layout.preferredWidth: 28
                Layout.preferredHeight: 28
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Label {
                    objectName: "imageName"
                    Layout.fillWidth: true
                    text: page.hasImage ? page.image.name : qsTr("No image chosen")
                    font.pixelSize: 16
                    font.bold: page.hasImage
                    elide: Text.ElideMiddle
                }
                Label {
                    Layout.fillWidth: true
                    visible: page.hasImage
                    text: page.describe()
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                    elide: Text.ElideRight
                }
            }
            QuietButton {
                objectName: "chooseImage"
                text: qsTr("Choose…")
                iconName: "folder"
                enabled: !backend.busy
                onClicked: backend.chooseImage()
            }
        }

        Label {
            Layout.fillWidth: true
            visible: page.image.kind === "dmg"
            text: qsTr("Apple .dmg images cannot be written to a stick directly. To make a macOS installer, use the macOS page.")
            wrapMode: Text.Wrap
            color: theme.colors.yellow || theme.foreground
        }
        Label {
            Layout.fillWidth: true
            visible: page.image.kind === "iso" && !page.image.hybrid && !backend.windowsMode
            text: qsTr("This ISO has no partition table of its own, so it may not start from a stick when copied as is. If it is Windows Setup, turn on Windows mode.")
            wrapMode: Text.Wrap
            color: theme.colors.yellow || theme.foreground
        }

        RowLayout {
            Layout.fillWidth: true
            visible: page.image.kind === "iso"
            Switch {
                objectName: "windowsSwitch"
                checked: backend.windowsMode
                enabled: !backend.busy
                onToggled: backend.windowsMode = checked
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Windows mode: unpack the ISO to a FAT32 stick that starts on UEFI computers (large install images are split)")
                wrapMode: Text.Wrap
                font.pixelSize: 13
            }
        }
        RowLayout {
            Layout.fillWidth: true
            visible: !backend.windowsMode
            CheckBox {
                id: verifyBox
                objectName: "verifyBox"
                checked: true
                enabled: !backend.busy
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Verify after writing: read the drive back and compare it with the image")
                wrapMode: Text.Wrap
                font.pixelSize: 13
            }
        }
    }

    PanelCard {
        Layout.fillWidth: true
        visible: page.hasImage
        title: qsTr("Checksum")
        subtitle: qsTr("Compare it with the SHA-256 published by whoever made the image, to be sure it was not damaged or altered.")
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            QuietButton {
                text: backend.hashing ? qsTr("Calculating…") : qsTr("Calculate SHA-256")
                iconName: "hash"
                enabled: !backend.hashing
                onClicked: backend.computeHash()
            }
            TextField {
                Layout.fillWidth: true
                visible: backend.imageHash !== ""
                readOnly: true
                text: backend.imageHash
                font.family: "monospace"
                font.pixelSize: 12
                Material.roundedScale: theme.radius
            }
            QuietButton {
                visible: backend.imageHash !== ""
                iconName: "copy"
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Copy")
                onClicked: backend.copyText(backend.imageHash)
            }
        }
    }

    Item { Layout.fillHeight: true }

    RowLayout {
        Layout.fillWidth: true
        Item { Layout.fillWidth: true }
        AccentButton {
            objectName: "startWrite"
            text: backend.windowsMode ? qsTr("Create Windows stick") : qsTr("Write")
            iconName: "write"
            enabled: page.canStart
            onClicked: page.start()
        }
    }

    function describe() {
        const parts = [backend.formatSize(image.size)]
        if (image.compression)
            parts.push(qsTr("compressed (%1)").arg(image.compression))
        if (image.kind === "iso")
            parts.push(backend.windowsMode ? qsTr("Windows Setup ISO") : (image.hybrid ? qsTr("bootable hybrid ISO") : qsTr("ISO")))
        else if (image.kind === "img")
            parts.push(qsTr("disk image"))
        if (image.volumeLabel)
            parts.push(image.volumeLabel)
        return parts.join("  ·  ")
    }
}
