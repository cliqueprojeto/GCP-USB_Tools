import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The strip that tells the user a new version is ready and lets them install it
// in one tap. It mirrors updater.state (see updater.h): it shows nothing until
// there is something to say, and takes no room in the layout while hidden.
Rectangle {
    id: banner

    // Must match the Updater::State enum, in order.
    readonly property int sIdle: 0
    readonly property int sChecking: 1
    readonly property int sAvailable: 2
    readonly property int sUpToDate: 3
    readonly property int sDownloading: 4
    readonly property int sReady: 5
    readonly property int sFailed: 6

    readonly property int st: updater.state
    // A silent startup check keeps quiet unless it actually found an update.
    visible: st === sAvailable || st === sDownloading || st === sReady
             || (updater.manual && (st === sChecking || st === sUpToDate || st === sFailed))
    implicitHeight: visible ? row.implicitHeight + 28 : 0

    radius: Math.max(theme.radius, 0)
    readonly property bool good: st === sReady
    readonly property bool bad: st === sFailed
    color: bad ? Qt.rgba((theme.colors.red || "#e06c75").r, (theme.colors.red || "#e06c75").g, (theme.colors.red || "#e06c75").b, 0.12)
               : Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.12)
    border.color: bad ? Qt.rgba((theme.colors.red || "#e06c75").r, (theme.colors.red || "#e06c75").g, (theme.colors.red || "#e06c75").b, 0.5)
                      : Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.45)
    border.width: 1

    RowLayout {
        id: row
        anchors.fill: parent
        anchors.leftMargin: 18
        anchors.rightMargin: 12
        anchors.topMargin: 14
        anchors.bottomMargin: 14
        spacing: 14

        AppIcon {
            name: banner.bad ? "warning" : (banner.good ? "check" : "refresh")
            color: banner.bad ? (theme.colors.red || theme.accent) : theme.accent
            Layout.preferredWidth: 22
            Layout.preferredHeight: 22
            Layout.alignment: Qt.AlignVCenter
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 4
            Label {
                objectName: "updateBannerText"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 14
                font.bold: true
                text: banner.st === banner.sChecking ? qsTr("Checking for updates…")
                    : banner.st === banner.sUpToDate ? qsTr("You already have the latest version.")
                    : banner.st === banner.sDownloading ? qsTr("Downloading and installing the update…")
                    : banner.st === banner.sReady ? qsTr("Update installed. Restart to use version %1.").arg(updater.latestVersion)
                    : banner.st === banner.sFailed ? qsTr("The update could not be completed.")
                    : qsTr("A new version (%1) is available.").arg(updater.latestVersion)
            }
            Label {
                Layout.fillWidth: true
                visible: banner.bad && updater.error !== ""
                wrapMode: Text.Wrap
                font.pixelSize: 12
                color: theme.colors.muted || theme.foreground
                text: updater.error
            }
            ProgressBar {
                Layout.fillWidth: true
                Layout.topMargin: 2
                visible: banner.st === banner.sDownloading
                from: 0
                to: 1
                value: updater.progress
                indeterminate: updater.progress <= 0
                Material.accent: theme.accent
            }
        }

        // What's new — a small popup with the release notes.
        QuietButton {
            text: qsTr("What's new")
            visible: banner.st === banner.sAvailable && updater.notes !== ""
            onClicked: notesPopup.open()
        }

        AccentButton {
            objectName: "updateInstall"
            text: qsTr("Update now")
            iconName: "down"
            visible: banner.st === banner.sAvailable
            onClicked: updater.downloadAndApply()
        }
        AccentButton {
            objectName: "updateRestart"
            text: qsTr("Restart now")
            iconName: "refresh"
            visible: banner.st === banner.sReady
            onClicked: updater.restart()
        }
        AccentButton {
            text: qsTr("Try again")
            visible: banner.bad
            onClicked: updater.check()
        }

        // A plain dismiss for everything but an in-flight download.
        QuietButton {
            iconName: "close"
            visible: banner.st === banner.sAvailable || banner.st === banner.sReady
                     || banner.st === banner.sUpToDate || banner.bad
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Dismiss")
            onClicked: updater.dismiss()
        }
    }

    Popup {
        id: notesPopup
        parent: Overlay.overlay
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        width: Math.min(560, (Overlay.overlay ? Overlay.overlay.width : 600) - 80)
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection || theme.accent
            radius: theme.radius
        }
        ColumnLayout {
            anchors.fill: parent
            spacing: 12
            Label {
                text: qsTr("What's new in version %1").arg(updater.latestVersion)
                font.pixelSize: 18
                font.bold: true
            }
            Flickable {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(360, notes.implicitHeight)
                contentHeight: notes.implicitHeight
                clip: true
                Label {
                    id: notes
                    width: parent.width
                    text: updater.notes
                    textFormat: Text.MarkdownText
                    wrapMode: Text.Wrap
                    onLinkActivated: link => Qt.openUrlExternally(link)
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                AccentButton {
                    text: qsTr("Update now")
                    iconName: "down"
                    onClicked: { notesPopup.close(); updater.downloadAndApply() }
                }
            }
        }
    }
}
