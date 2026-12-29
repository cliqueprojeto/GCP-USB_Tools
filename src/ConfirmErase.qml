import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The last word before anything is erased. Escape and the default button
// keep the drive as it is.
Popup {
    id: dialog
    objectName: "confirmErase"
    property string action
    property var onConfirmed: null
    // The drive to name; the selected one unless the page passes another.
    property string identity
    Connections {
        target: backend
        function onDrivesChanged() { if (dialog.opened) dialog.close() }
    }
    property var target: ({})
    readonly property var shown: target && target.path ? target : backend.drive
    anchors.centerIn: Overlay.overlay
    modal: true
    focus: true
    padding: 28
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.red || "#e06c75"
        radius: theme.radius
    }

    function ask(actionText, callback, drive) {
        identity = drive ? "" : (backend.drive.identity || "")
        target = drive || backend.drive
        action = actionText
        onConfirmed = callback
        open()
    }

    ColumnLayout {
        implicitWidth: 460
        spacing: 14
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            spacing: 12
            AppIcon {
                name: "warning"
                color: theme.colors.red || "#e06c75"
                Layout.preferredWidth: 30
                Layout.preferredHeight: 30
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Erase everything on this drive?")
                font.pixelSize: 19
                font.bold: true
                wrapMode: Text.Wrap
            }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: driveInfo.implicitHeight + 20
            radius: Math.min(6, theme.radius)
            color: theme.colors.lighter_background || theme.background
            Label {
                id: driveInfo
                anchors.fill: parent
                anchors.margins: 10
                text: (dialog.shown.model || "") + "\n" + backend.formatSize(dialog.shown.size || 0) + "  ·  " + (dialog.shown.path || "")
                font.bold: true
                wrapMode: Text.Wrap
            }
        }
        Label {
            Layout.fillWidth: true
            text: qsTr("%1 erases every file and partition on it. This cannot be undone.").arg(dialog.action)
            wrapMode: Text.Wrap
            color: theme.colors.muted || theme.foreground
        }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            QuietButton {
                objectName: "keepDrive"
                text: qsTr("Cancel")
                onClicked: dialog.close()
            }
            AccentButton {
                objectName: "eraseDrive"
                text: qsTr("Erase and continue")
                danger: true
                enabled: !backend.busy && (!dialog.identity || dialog.identity === backend.drive.identity)
                onClicked: {
                    dialog.close()
                    if (dialog.onConfirmed)
                        dialog.onConfirmed()
                }
            }
        }
    }
}
