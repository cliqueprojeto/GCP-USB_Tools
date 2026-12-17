import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Open an image without writing it anywhere: mount it read-only on this
// computer, or copy what it holds into a folder.
ColumnLayout {
    id: page
    spacing: 14
    readonly property var image: backend.image
    readonly property bool hasImage: image.path !== undefined && image.path !== ""
    readonly property bool compressed: !!image.compression

    PanelCard {
        Layout.fillWidth: true
        title: qsTr("Image")
        subtitle: qsTr("ISO, IMG and other disk images. Nothing in the image is ever changed.")
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            OsBadge {
                visible: page.hasImage
                os: page.image.os || "unknown"
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Label {
                    Layout.fillWidth: true
                    text: page.hasImage ? (page.image.osName || page.image.name) : qsTr("No image chosen")
                    font.pixelSize: 16
                    font.bold: page.hasImage
                    elide: Text.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    visible: page.hasImage
                    text: page.image.name + "  ·  " + backend.formatSize(page.image.size || 0)
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                    elide: Text.ElideMiddle
                }
            }
            QuietButton {
                text: qsTr("Choose…")
                iconName: "folder"
                enabled: !backend.busy
                onClicked: backend.chooseImage()
            }
        }
        RowLayout {
            Layout.fillWidth: true
            visible: page.hasImage
            spacing: 10
            AccentButton {
                objectName: "mountImage"
                text: qsTr("Mount and open")
                iconName: "folder"
                enabled: !backend.busy && !page.compressed && page.image.kind !== "dmg"
                onClicked: backend.mountImage()
            }
            QuietButton {
                objectName: "extractImage"
                text: page.compressed ? qsTr("Decompress to a folder…") : qsTr("Extract to a folder…")
                iconName: "down"
                enabled: !backend.busy && page.image.kind !== "dmg"
                onClicked: backend.chooseExtractTarget()
            }
            Item { Layout.fillWidth: true }
        }
        Label {
            Layout.fillWidth: true
            visible: page.compressed
            text: qsTr("A compressed image must be decompressed before it can be mounted. Decompress it, then choose the .img that comes out.")
            wrapMode: Text.Wrap
            color: theme.colors.muted || theme.foreground
            font.pixelSize: 12
        }
        Label {
            Layout.fillWidth: true
            visible: page.image.kind === "dmg"
            text: qsTr("Apple .dmg images open only on macOS.")
            wrapMode: Text.Wrap
            color: theme.colors.yellow || theme.foreground
            font.pixelSize: 12
        }
    }

    PanelCard {
        Layout.fillWidth: true
        title: qsTr("Mounted images")
        subtitle: backend.mountedImages.length === 0 ? qsTr("None. Mounted images appear here and in the Files sidebar.")
                                                    : qsTr("Read-only. Right-click one for more.")
        Repeater {
            model: backend.mountedImages
            delegate: Rectangle {
                id: row
                required property var modelData
                Layout.fillWidth: true
                implicitHeight: line.implicitHeight + 16
                radius: Math.min(6, theme.radius)
                color: rowMouse.containsMouse ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05) : "transparent"
                readonly property string firstMount: modelData.mountpoints.length > 0 ? modelData.mountpoints[0] : ""

                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.RightButton
                    onClicked: menu.popup()
                }
                RowLayout {
                    id: line
                    anchors.fill: parent
                    anchors.margins: 8
                    spacing: 12
                    AppIcon {
                        name: "chip"
                        color: theme.accent
                        Layout.preferredWidth: 20
                        Layout.preferredHeight: 20
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label {
                            Layout.fillWidth: true
                            text: row.modelData.name + "  ·  " + row.modelData.loop
                            font.bold: true
                            elide: Text.ElideMiddle
                        }
                        Label {
                            Layout.fillWidth: true
                            text: row.modelData.mountpoints.length > 0 ? row.modelData.mountpoints.join("  ·  ") : qsTr("Attached, not mounted")
                            color: theme.colors.muted || theme.foreground
                            font.pixelSize: 12
                            elide: Text.ElideMiddle
                        }
                    }
                    QuietButton {
                        visible: row.firstMount !== ""
                        text: qsTr("Open")
                        iconName: "folder"
                        onClicked: backend.openFolder(row.firstMount)
                    }
                    QuietButton {
                        text: qsTr("Unmount")
                        iconName: "eject"
                        enabled: !backend.busy
                        onClicked: backend.unmountImage(row.modelData.loop)
                    }
                }
                Menu {
                    id: menu
                    MenuItem {
                        text: qsTr("Open in Files")
                        enabled: row.firstMount !== ""
                        onTriggered: backend.openFolder(row.firstMount)
                    }
                    MenuItem {
                        text: qsTr("Unmount")
                        enabled: !backend.busy
                        onTriggered: backend.unmountImage(row.modelData.loop)
                    }
                    MenuItem {
                        text: qsTr("Copy the folder's path")
                        enabled: row.firstMount !== ""
                        onTriggered: backend.copyText(row.firstMount)
                    }
                    MenuItem {
                        text: qsTr("Show the image file")
                        onTriggered: backend.openFolder(row.modelData.image.substring(0, row.modelData.image.lastIndexOf("/")))
                    }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            QuietButton {
                iconName: "refresh"
                text: qsTr("Update")
                onClicked: backend.refreshMountedImages()
            }
        }
    }

    PanelCard {
        Layout.fillWidth: true
        title: qsTr("From the file manager")
        subtitle: qsTr("Right-click an ISO or IMG in Files: Write to a USB stick, Mount image, Extract image to a folder and Calculate SHA-256 are there, only for disk images.")
    }

    Item { Layout.fillHeight: true }
}
