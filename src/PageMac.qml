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
