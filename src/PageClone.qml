import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Clone a whole disk onto another, sector for sector: external to external,
// internal to external and back, or the running system's disk to a new one.
ColumnLayout {
    id: page
    spacing: 14
    signal start()
    property alias verify: verifyBox.checked
    property string sourcePath: ""
    property string targetPath: ""

    readonly property var sources: backend.sourceDrives
    readonly property var source: find(sources, sourcePath)
    // Any disk but the system's and the source itself, internal ones included.
    readonly property var targets: sources.filter(d => !d.system && d.path !== sourcePath)
    readonly property var target: find(targets, targetPath)
    readonly property bool tooSmall: !!source && !!target && target.size < source.size
    readonly property bool canStart: !!source && !!target && !tooSmall && !backend.busy
    readonly property string targetName: target ? target.model + " (" + target.path + ")" : ""

    onSourcesChanged: settle()
    onSourcePathChanged: settle()
    Component.onCompleted: settle()

    // Keep each choice while its disk is still there; otherwise take the
    // first that fits.
    function settle() {
        if (!find(sources, sourcePath))
            sourcePath = sources.length > 0 ? (sources.find(d => d.system) || sources[0]).path : ""
        if (!find(targets, targetPath))
            targetPath = targets.length > 0 ? targets[0].path : ""
    }
    function find(list, path) {
        for (let i = 0; i < list.length; ++i)
            if (list[i].path === path)
                return list[i]
        return null
    }
    function describe(drive) {
        if (!drive)
            return ""
        const where = drive.removable || drive.transport === "usb" ? qsTr("external") : qsTr("internal")
        return drive.model + "  ·  " + backend.formatSize(drive.size) + "  ·  " + drive.path + "  ·  " + where
               + (drive.system ? "  ·  " + qsTr("system in use") : "")
    }

    PanelCard {
        Layout.fillWidth: true
        title: qsTr("From")
        subtitle: qsTr("The disk to copy. It is only read: nothing on it changes.")
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            AppIcon {
                name: page.source && page.source.system ? "laptop" : "usb"
                color: theme.accent
                Layout.preferredWidth: 22
                Layout.preferredHeight: 22
            }
            ComboBox {
                objectName: "cloneSource"
                Layout.fillWidth: true
                model: page.sources
                textRole: "path"
                enabled: !backend.busy
                currentIndex: page.sources.findIndex(d => d.path === page.sourcePath)
                displayText: page.describe(page.source)
                delegate: ItemDelegate {
                    required property var modelData
                    width: ListView.view ? ListView.view.width : 0
                    text: page.describe(modelData)
                }
                onActivated: index => page.sourcePath = page.sources[index].path
                Material.roundedScale: theme.radius
            }
        }
        Label {
            Layout.fillWidth: true
            visible: !!page.source && page.source.system
            text: qsTr("This is the disk the system is running from. Files keep changing while it runs, so the copy may come out with some of them half written. For a perfect copy, start the computer from a live stick (made on the Write page) and clone from there; then this disk is not in use.")
            wrapMode: Text.Wrap
            color: theme.colors.yellow || theme.foreground
            font.pixelSize: 12
        }
    }

    PanelCard {
        Layout.fillWidth: true
        title: qsTr("To")
        subtitle: qsTr("Everything on this disk is replaced by an exact copy of the first. Internal and external disks are both listed; the system's never is.")
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            AppIcon {
                name: "down"
                color: theme.colors.red || theme.accent
                Layout.preferredWidth: 22
                Layout.preferredHeight: 22
            }
            ComboBox {
                objectName: "cloneTarget"
                Layout.fillWidth: true
                model: page.targets
                textRole: "path"
                enabled: !backend.busy && page.targets.length > 0
                currentIndex: page.targets.findIndex(d => d.path === page.targetPath)
                displayText: page.targets.length > 0 ? page.describe(page.target) : qsTr("Connect another disk")
                delegate: ItemDelegate {
                    required property var modelData
                    width: ListView.view ? ListView.view.width : 0
                    text: page.describe(modelData)
                }
                onActivated: index => page.targetPath = page.targets[index].path
                Material.roundedScale: theme.radius
            }
            QuietButton {
                iconName: "refresh"
                enabled: !backend.busy
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Look for disks again")
                onClicked: backend.refreshDrives()
            }
        }
        Label {
            Layout.fillWidth: true
            visible: page.tooSmall
            text: qsTr("The destination is smaller than the source (%1 against %2). Choose a disk at least as large.")
                  .arg(backend.formatSize(page.target ? page.target.size : 0)).arg(backend.formatSize(page.source ? page.source.size : 0))
            wrapMode: Text.Wrap
            color: theme.colors.red || theme.foreground
            font.pixelSize: 12
        }
        Label {
            Layout.fillWidth: true
            visible: !page.tooSmall && !!page.source && !!page.target && page.target.size > page.source.size
            text: qsTr("The destination is larger: the extra %1 stays free at the end of the disk, ready to grow a partition into or to make a new one.")
                  .arg(backend.formatSize(page.target ? page.target.size - page.source.size : 0))
            wrapMode: Text.Wrap
            color: theme.colors.muted || theme.foreground
            font.pixelSize: 12
        }
    }

    PanelCard {
        Layout.fillWidth: true
        title: qsTr("To start from the new disk")
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 4
            Repeater {
                model: [
                    qsTr("Partitions, boot loader, encryption and identifiers are copied exactly, so the system starts from the new disk without any change."),
                    qsTr("Before its first start, take the old disk out or erase it: two disks with the same identifiers confuse the start-up."),
                    qsTr("Choose the new disk in the boot menu (F12 on Lenovo, F8 or F11 on many others) or put it first in the BIOS.")
                ]
                delegate: Label {
                    required property string modelData
                    required property int index
                    Layout.fillWidth: true
                    text: (index + 1) + ".  " + modelData
                    wrapMode: Text.Wrap
                    font.pixelSize: 13
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            CheckBox {
                id: verifyBox
                objectName: "cloneVerify"
                checked: true
                enabled: !backend.busy
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Verify after cloning: read the new disk back and compare it with the source (takes as long again)")
                wrapMode: Text.Wrap
                font.pixelSize: 13
            }
        }
    }

    Item { Layout.fillHeight: true }

    RowLayout {
        Layout.fillWidth: true
        Item { Layout.fillWidth: true }
        AccentButton {
            objectName: "startClone"
            text: qsTr("Clone")
            iconName: "copy"
            enabled: page.canStart
            onClicked: page.start()
        }
    }
}
