import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// What the running operation is doing, how far along it is, and how it ended.
Rectangle {
    id: bar
    objectName: "statusBar"
    implicitHeight: column.implicitHeight + 28
    color: theme.colors.dark_background || Qt.darker(theme.background, 1.15)
    readonly property color outcomeColor: backend.outcome === 1 ? (theme.colors.green || theme.accent)
                                       : backend.outcome === 2 ? (theme.colors.red || "#e06c75")
                                       : backend.outcome === 3 ? (theme.colors.yellow || theme.foreground)
                                       : theme.accent

    Rectangle {
        anchors.top: parent.top
        width: parent.width
        height: 1
        color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
    }

    function timeLeft(seconds) {
        if (seconds < 60)
            return qsTr("less than a minute left")
        const minutes = Math.round(seconds / 60)
        if (minutes < 60)
            return qsTr("about %n minute(s) left", "", minutes)
        const hours = Math.floor(minutes / 60)
        return qsTr("about %1 h %2 min left").arg(hours).arg(minutes % 60)
    }

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.leftMargin: 28
        anchors.rightMargin: 28
        anchors.topMargin: 14
        anchors.bottomMargin: 14
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            AppIcon {
                name: backend.outcome === 1 ? "check" : backend.outcome === 2 || backend.outcome === 3 ? "warning" : "info"
                color: bar.outcomeColor
                Layout.preferredWidth: 18
                Layout.preferredHeight: 18
            }
            Label {
                objectName: "statusText"
                Layout.fillWidth: true
                text: backend.status
                font.bold: backend.busy || backend.outcome !== 0
                elide: Text.ElideRight
            }
            Label {
                objectName: "percent"
                visible: backend.busy && backend.progress >= 0
                text: Math.floor(backend.progress * 100) + "%"
                font.bold: true
                font.pixelSize: 15
                color: theme.accent
            }
            Label {
                visible: backend.busy && backend.bytesDone > 0
                text: backend.formatSize(backend.bytesDone) + (backend.speed > 0 ? "  ·  " + qsTr("%1/s").arg(backend.formatSize(backend.speed)) : "")
                      + (backend.remaining > 0 ? "  ·  " + bar.timeLeft(backend.remaining) : "")
                color: theme.colors.muted || theme.foreground
                font.pixelSize: 12
            }
            QuietButton {
                visible: backend.busy
                objectName: "cancelButton"
                text: qsTr("Cancel")
                iconName: "close"
                onClicked: backend.cancel()
            }
            QuietButton {
                visible: !backend.busy && backend.outcome !== 0
                iconName: "close"
                onClicked: backend.dismissOutcome()
            }
        }
        ProgressBar {
            Layout.fillWidth: true
            visible: backend.busy || backend.outcome === 1
            from: 0
            to: 1
            value: backend.progress < 0 ? 0 : backend.progress
            indeterminate: backend.busy && backend.progress < 0
            Material.accent: bar.outcomeColor
        }
        Label {
            Layout.fillWidth: true
            visible: backend.detail !== ""
            text: backend.detail
            wrapMode: Text.Wrap
            color: backend.outcome === 2 ? (theme.colors.red || "#e06c75") : (theme.colors.muted || theme.foreground)
            font.pixelSize: 12
        }
    }
}
