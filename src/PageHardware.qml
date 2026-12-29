import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: page
    spacing: 14
    readonly property var report: hardwareReport
    readonly property var rows: report.sections
    readonly property bool ready: rows.length > 0 && !report.busy
    PanelCard {
        Layout.fillWidth: true
        title: qsTr("System inventory")
        subtitle: qsTr("Local report. Review serial numbers, names and network addresses before sharing.")
        GridLayout {
            Layout.fillWidth: true
            columns: page.width < 660 ? 2 : 3
            QuietButton {
                text: page.report.busy ? qsTr("Scanning…") : qsTr("Scan hardware")
                iconName: "refresh"
                enabled: !page.report.busy
                onClicked: page.report.scan()
            }
            ComboBox {
                id: format
                Layout.fillWidth: true
                Layout.maximumWidth: 220
                model: ["PDF","HTM","TXT","MD"]
                enabled: page.ready
            }
            AccentButton {
                text: qsTr("Export report")
                iconName: "backup"
                enabled: page.ready
                onClicked: page.report.save(format.currentText.toLowerCase())
            }
        }
        ProgressBar {
            Layout.fillWidth: true
            visible: page.report.busy
            indeterminate: visible
        }
        Label {
            Layout.fillWidth: true
            visible: text !== ""
            text: page.report.status
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
        }
    }
    PanelCard {
        Layout.fillWidth: true
        visible: page.rows.length > 0
        title: qsTr("Details")
        ComboBox {
            id: category
            Layout.fillWidth: true
            textRole: "name"
            model: page.rows
        }
        Label {
            Layout.fillWidth: true
            text: (page.rows[category.currentIndex] || {}).body || ""
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            font.pixelSize: 14
            lineHeight: 1.35
        }
    }
    Item { Layout.fillHeight: true }
}
