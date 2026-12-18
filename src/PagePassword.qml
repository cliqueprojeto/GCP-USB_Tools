import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Recover a forgotten password for your own locked file, by trying a
// dictionary of likely words. For your own files; it tries likely passwords,
// not every possible one, so a strong password it has never seen won't be
// found.
ColumnLayout {
    id: page
    spacing: 14
    readonly property var file: backend.passwordFile
    readonly property bool hasFile: file.path !== undefined && file.path !== ""
    readonly property bool canStart: hasFile && file.supported === true && backend.passwordToolsReady && !backend.busy
    readonly property alias typing: hintField.activeFocus

    PanelCard {
        Layout.fillWidth: true
        title: qsTr("Your locked file")
        subtitle: qsTr("PDF, Word, Excel, PowerPoint, LibreOffice, ZIP, RAR or 7-Zip. The file is only read, never changed.")
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            AppIcon {
                name: "info"
                color: theme.accent
                Layout.preferredWidth: 24
                Layout.preferredHeight: 24
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Label {
                    Layout.fillWidth: true
                    text: page.hasFile ? page.file.name : qsTr("No file chosen")
                    font.pixelSize: 15
                    font.bold: page.hasFile
                    elide: Text.ElideMiddle
                }
                Label {
                    Layout.fillWidth: true
                    visible: page.hasFile
                    text: page.file.type + ((page.file.supported || page.file.removable) ? "" : "  ·  " + qsTr("not supported"))
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                }
            }
            QuietButton {
                text: qsTr("Choose…")
                iconName: "folder"
                enabled: !backend.busy
                onClicked: backend.choosePasswordFile()
            }
        }
        Label {
            Layout.fillWidth: true
            visible: page.hasFile && page.file.supported === false && page.file.removable !== true
            text: qsTr("This kind of file isn't supported, or it isn't password-protected.")
            wrapMode: Text.Wrap
            color: theme.colors.yellow || theme.foreground
            font.pixelSize: 12
        }
    }

    // Editing protection — removed outright, no password to find.
    PanelCard {
        Layout.fillWidth: true
        visible: page.hasFile && page.file.removable === true
        title: qsTr("Remove the editing lock")
        subtitle: qsTr("This file isn't encrypted — it only has a lock on editing (a protected sheet, workbook, document, or VBA project). It opens without a password, so there is nothing to find: the lock is simply removed, saved to a new copy. Your original is left untouched.")
        Flow {
            Layout.fillWidth: true
            spacing: 6
            Repeater {
                model: page.hasFile ? (page.file.locks || []) : []
                delegate: Rectangle {
                    required property string modelData
                    implicitWidth: lockLabel.implicitWidth + 16
                    implicitHeight: lockLabel.implicitHeight + 10
                    radius: Math.min(6, theme.radius)
                    color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.12)
                    Label {
                        id: lockLabel
                        anchors.centerIn: parent
                        text: modelData
                        font.pixelSize: 12
                        font.bold: true
                    }
                }
            }
        }
        AccentButton {
            objectName: "unlockFile"
            Layout.fillWidth: true
            text: qsTr("Remove the lock and save a copy…")
            enabled: !backend.busy
            onClicked: backend.chooseUnlockTarget()
        }
    }

    PanelCard {
        Layout.fillWidth: true
        title: qsTr("Hint words")
        subtitle: qsTr("Words you might have used: names, pets, dates, places, a team, an old password. The search tries these first and automatically adds the usual variations — capitals, a year or a number at the end, letters swapped for digits. The more and the better your hints, the better the chance.")
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 120
            radius: Math.min(6, theme.radius)
            color: theme.colors.dark_background || Qt.darker(theme.background, 1.1)
            border.color: hintField.activeFocus ? theme.accent : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.12)
            ScrollView {
                anchors.fill: parent
                anchors.margins: 4
                TextArea {
                    id: hintField
                    objectName: "hintWords"
                    placeholderText: qsTr("One per line, for example:\nmaria\nrex\n1980\nsantos")
                    wrapMode: TextEdit.Wrap
                    enabled: !backend.busy
                    background: null
                }
            }
        }
    }

    PanelCard {
        Layout.fillWidth: true
        visible: backend.recoveredPassword !== ""
        title: qsTr("Password found")
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            AppIcon {
                name: "check"
                color: theme.colors.green || theme.accent
                Layout.preferredWidth: 22
                Layout.preferredHeight: 22
            }
            TextField {
                Layout.fillWidth: true
                readOnly: true
                text: backend.recoveredPassword
                font.family: "monospace"
                font.pixelSize: 15
                Material.roundedScale: theme.radius
            }
            QuietButton {
                iconName: "copy"
                text: qsTr("Copy")
                onClicked: backend.copyText(backend.recoveredPassword)
            }
        }
    }

    Label {
        Layout.fillWidth: true
        visible: !backend.passwordToolsReady
        text: qsTr("This needs the free John the Ripper tool. Install it on the Repair & Recover page, or with your system's package manager (the “john” package).")
        wrapMode: Text.Wrap
        color: theme.colors.yellow || theme.foreground
        font.pixelSize: 12
    }
    Label {
        Layout.fillWidth: true
        text: qsTr("For files you own. Trying a dictionary can take a long time and may not find a strong password; you can stop it whenever you like.")
        wrapMode: Text.Wrap
        color: theme.colors.muted || theme.foreground
        font.pixelSize: 12
    }

    Item { Layout.fillHeight: true }

    RowLayout {
        Layout.fillWidth: true
        Item { Layout.fillWidth: true }
        AccentButton {
            objectName: "startPassword"
            text: qsTr("Try to recover the password")
            iconName: "check"
            enabled: page.canStart
            onClicked: backend.recoverPassword(hintField.text)
        }
    }
}
