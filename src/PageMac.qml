import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A macOS (OpenCore) stick: the EFI folder, a recovery image, and optionally
// a full installer on a second partition for installing with no internet.
ColumnLayout {
    id: page
    spacing: 14
    signal start()
    readonly property bool canStart: backend.drives.length > 0 && !backend.busy && backend.macEfi !== ""

    DrivePicker { Layout.fillWidth: true }

    PanelCard {
        Layout.fillWidth: true
        title: qsTr("macOS stick (OpenCore)")
        subtitle: qsTr("For installing macOS on a PC (Hackintosh). Choose an OpenCore EFI made for that computer and a recovery image downloaded from Apple.")

        FolderRow {
            Layout.fillWidth: true
            objectName: "macEfiRow"
            label: qsTr("EFI folder")
            hint: qsTr("Required. The folder named EFI, with BOOT and OC inside.")
            path: backend.macEfi
            onChoose: backend.chooseFolder("macEfi")
        }
        FolderRow {
            Layout.fillWidth: true
            label: qsTr("Recovery")
            hint: qsTr("Recommended. The folder with BaseSystem.dmg and BaseSystem.chunklist.")
            path: backend.macRecovery
            onChoose: backend.chooseFolder("macRecovery")
        }
        FolderRow {
            Layout.fillWidth: true
            label: qsTr("Offline installer")
            hint: qsTr("Optional. The folder with InstallAssistant.pkg, for installing without internet. It gets its own exFAT partition.")
            path: backend.macOffline
            onChoose: backend.chooseFolder("macOffline")
        }
    }

    // Download a full macOS installer from Apple, for the Offline installer above.
    PanelCard {
        Layout.fillWidth: true
        title: qsTr("Download macOS from Apple")
        subtitle: qsTr("The complete installer (InstallAssistant.pkg), straight from Apple — no Apple ID. Save it, then point the Offline installer folder above at it. It is several gigabytes.")

        QuietButton {
            objectName: "listMacos"
            text: backend.macosListing ? qsTr("Reading Apple's catalog…") : qsTr("Show the versions")
            iconName: "refresh"
            enabled: !backend.macosListing
            onClicked: backend.listMacos()
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 260
            visible: backend.macosReleases.length > 0
            radius: Math.min(6, theme.radius)
            color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.04)
            border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.12)

            ListView {
                id: releaseList
                anchors.fill: parent
                anchors.margins: 6
                clip: true
                model: backend.macosReleases
                spacing: 4
                ScrollBar.vertical: ScrollBar {}
                delegate: Rectangle {
                    required property var modelData
                    width: releaseList.width - 12
                    implicitHeight: 48
                    radius: Math.min(4, theme.radius)
                    color: hover.hovered ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.08) : "transparent"
                    HoverHandler { id: hover }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 8
                        spacing: 10
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Label {
                                text: modelData.name + "  " + modelData.version
                                font.pixelSize: 14
                                font.bold: true
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                            Label {
                                text: modelData.build + "  ·  " + modelData.sizeText + "  ·  " + modelData.date
                                font.pixelSize: 11
                                color: theme.colors.muted || theme.foreground
                            }
                        }
                        QuietButton {
                            text: qsTr("Download")
                            iconName: "download"
                            enabled: !backend.busy
                            onClicked: backend.chooseMacosTarget(modelData.product)
                        }
                    }
                }
            }
        }
    }

    Item { Layout.fillHeight: true }

    RowLayout {
        Layout.fillWidth: true
        Item { Layout.fillWidth: true }
        AccentButton {
            objectName: "startMac"
            text: qsTr("Create macOS stick")
            iconName: "laptop"
            enabled: page.canStart
            onClicked: page.start()
        }
    }
}
