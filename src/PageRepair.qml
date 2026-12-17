import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Fix a drive that won't open, check its health, and recover deleted or lost
// files from it. Reading never changes the drive; repairing does, so it asks.
ColumnLayout {
    id: page
    spacing: 14
    signal repair()
    readonly property bool hasDrive: backend.drives.length > 0
    readonly property bool canStart: hasDrive && !backend.busy

    DrivePicker { Layout.fillWidth: true }

    PanelCard {
        Layout.fillWidth: true
        title: qsTr("Repair the file systems")
        subtitle: qsTr("Checks each partition with the right tool and fixes what it safely can: a drive that asks to be formatted, won't mount, or shows the wrong size. The drive is unmounted first.")
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            AccentButton {
                objectName: "startRepair"
                text: qsTr("Check and repair")
                iconName: "check"
                enabled: page.canStart
                onClicked: page.repair()
            }
            QuietButton {
                text: qsTr("Surface scan (read every sector)")
                iconName: "hash"
                enabled: page.canStart
                onClicked: backend.surfaceScan()
            }
            Item { Layout.fillWidth: true }
        }
    }

    PanelCard {
        Layout.fillWidth: true
        visible: backend.reports.length > 0
        title: qsTr("Result")
        Repeater {
            model: backend.reports
            delegate: RowLayout {
                required property var modelData
                Layout.fillWidth: true
                spacing: 10
                readonly property var style: ({
                    clean: ["check", theme.colors.green || theme.accent, qsTr("Clean")],
                    checked: ["check", theme.colors.green || theme.accent, qsTr("No problems found")],
                    fixed: ["check", theme.colors.green || theme.accent, qsTr("Repaired")],
                    failed: ["warning", theme.colors.red || "#e06c75", qsTr("Could not be repaired")],
                    unsupported: ["info", theme.colors.muted || theme.foreground, qsTr("Not a repairable file system")],
                    missing: ["warning", theme.colors.yellow || theme.foreground, qsTr("Tool not installed")],
                    surface: ["hash", theme.accent, ""]
                })
                readonly property var look: style[modelData.result] || ["info", theme.foreground, modelData.result]
                AppIcon {
                    name: look[0]
                    color: look[1]
                    Layout.preferredWidth: 18
                    Layout.preferredHeight: 18
                }
                Label {
                    Layout.fillWidth: true
                    text: modelData.kind === "surface"
                          ? (modelData.detail === "0" ? qsTr("Surface scan: every sector was read; the drive looks healthy.")
                                                      : qsTr("Surface scan: %n unreadable sector(s). Back up this drive now and replace it.", "", parseInt(modelData.detail)))
                          : modelData.path + "  ·  " + look[2] + (modelData.detail && modelData.result !== "missing" ? "  ·  " + modelData.detail : "")
                                                              + (modelData.result === "missing" ? "  (" + modelData.detail + ")" : "")
                    wrapMode: Text.Wrap
                }
            }
        }
    }

    PanelCard {
        Layout.fillWidth: true
        title: qsTr("Recover deleted and lost files")
        subtitle: qsTr("Scans the whole drive for files by their content, even after they were deleted or the drive was formatted, and sorts what it finds into folders by type (photos, documents, videos, and so on). The drive is only read.")
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 4
            Repeater {
                model: [
                    qsTr("Act soon and don't write anything to the drive: new files overwrite what could still be recovered."),
                    qsTr("Save the recovered files onto a different disk, with room to spare — a recovery can turn up many files."),
                    qsTr("Names and folders are usually lost; files come out grouped by type, which the next step helps you sort through.")
                ]
                delegate: Label {
                    required property string modelData
                    required property int index
                    Layout.fillWidth: true
                    text: "•  " + modelData
                    wrapMode: Text.Wrap
                    font.pixelSize: 13
                    color: theme.colors.muted || theme.foreground
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            AccentButton {
                objectName: "startRecover"
                text: qsTr("Recover files…")
                iconName: "backup"
                enabled: page.canStart
                onClicked: backend.chooseRecoverTarget()
            }
            Item { Layout.fillWidth: true }
        }
    }

    PanelCard {
        Layout.fillWidth: true
        visible: !backend.passwordToolsReady
        title: qsTr("Tools")
        subtitle: qsTr("Surface repair uses tools already on the system. File recovery needs the free TestDisk/PhotoRec package.")
        RowLayout {
            Layout.fillWidth: true
            QuietButton {
                text: qsTr("Install the recovery tools")
                iconName: "down"
                enabled: !backend.busy
                onClicked: backend.installTools()
            }
            Item { Layout.fillWidth: true }
        }
    }

    Item { Layout.fillHeight: true }
}
