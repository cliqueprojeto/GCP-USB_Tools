import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// "Support the project": PIX for Brazil, Stripe for everywhere else.
Popup {
    id: dialog
    objectName: "support"
    readonly property string pixCode: "00020126850014br.gov.bcb.pix0136e474b71b-7491-4eac-992f-632652e5a4eb0223DEV GESTAO CULTURAL PRO5204000053039865802BR5915BRUNO ALBERTINI6006BRASIL62200516ChromeExtensions63042B27"
    readonly property string stripeUrl: "https://donate.stripe.com/fZu4gzeBSfhbd7451F6Ri00"
    readonly property string siteUrl: "https://www.gestaoculturalpro.com.br"
    property bool showCode: false
    property string copied
    anchors.centerIn: Overlay.overlay
    width: Math.min(960, (Overlay.overlay ? Overlay.overlay.width : 1000) - 60)
    modal: true
    focus: true
    padding: 24
    background: Rectangle {
        color: theme.background
        border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.15)
        radius: theme.radius
    }
    onClosed: copied = ""

    ColumnLayout {
        width: dialog.availableWidth
        spacing: 16
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            Layout.fillWidth: true
            ColumnLayout {
                spacing: 2
                Label {
                    text: qsTr("Support")
                    font.pixelSize: 11
                    font.bold: true
                    font.letterSpacing: 1.6
                    font.capitalization: Font.AllUppercase
                    color: theme.colors.magenta || theme.accent
                }
                Label {
                    text: qsTr("Be part of this project")
                    font.pixelSize: 24
                    font.bold: true
                }
            }
            Item { Layout.fillWidth: true }
            QuietButton {
                objectName: "closeSupport"
                iconName: "close"
                onClicked: dialog.close()
            }
        }

        PanelCard {
            Layout.fillWidth: true
            RowLayout {
                Layout.fillWidth: true
                spacing: 16
                Image {
                    source: "qrc:/gcp-usb-tools.svg"
                    sourceSize: Qt.size(128, 128)
                    Layout.preferredWidth: 64
                    Layout.preferredHeight: 64
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3
                    Label {
                        text: qsTr("Developed by Bruno Albertini")
                        font.pixelSize: 16
                        font.bold: true
                    }
                    Label {
                        text: "<a href=\"" + dialog.siteUrl + "\">Gestão Cultural Pro ↗</a>"
                        textFormat: Text.StyledText
                        linkColor: theme.colors.magenta || theme.accent
                        font.bold: true
                        onLinkActivated: link => Qt.openUrlExternally(link)
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                    }
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("GCP-USB-TOOLS is free and has no ads. If it helps you, consider supporting its development.")
                        wrapMode: Text.Wrap
                        color: theme.colors.muted || theme.foreground
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 16

            PanelCard {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Layout.alignment: Qt.AlignTop
                title: qsTr("PIX · Brazil")
                Rectangle {
                    Layout.alignment: Qt.AlignHCenter
                    implicitWidth: 230
                    implicitHeight: 230
                    radius: 14
                    color: "white"
                    Image {
                        anchors.fill: parent
                        anchors.margins: 14
                        source: "qrc:/assets/pix.svg"
                        sourceSize: Qt.size(404, 404)
                        smooth: false
                    }
                }
                Label {
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("Scan with your bank's app.")
                    color: theme.colors.muted || theme.foreground
                }
                AccentButton {
                    Layout.fillWidth: true
                    text: dialog.copied === "pix" ? qsTr("PIX code copied") : qsTr("Copy PIX")
                    iconName: dialog.copied === "pix" ? "check" : "copy"
                    onClicked: {
                        backend.copyText(dialog.pixCode)
                        dialog.copied = "pix"
                    }
                }
                Label {
                    text: (dialog.showCode ? "▾ " : "▸ ") + qsTr("Show PIX code")
                    color: theme.colors.magenta || theme.accent
                    font.bold: true
                    TapHandler { onTapped: dialog.showCode = !dialog.showCode }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                }
                TextArea {
                    Layout.fillWidth: true
                    visible: dialog.showCode
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.WrapAnywhere
                    text: dialog.pixCode
                    font.family: "monospace"
                    font.pixelSize: 11
                }
            }

            PanelCard {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Layout.alignment: Qt.AlignTop
                title: qsTr("Stripe · International")
                Rectangle {
                    Layout.alignment: Qt.AlignHCenter
                    implicitWidth: 230
                    implicitHeight: 230
                    radius: 14
                    color: "white"
                    Image {
                        anchors.fill: parent
                        anchors.margins: 14
                        source: "qrc:/assets/stripe.svg"
                        sourceSize: Qt.size(404, 404)
                        smooth: false
                    }
                }
                Label {
                    text: qsTr("Be part of this project")
                    font.pixelSize: 17
                    font.bold: true
                }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Give any amount through Stripe's secure checkout.")
                    wrapMode: Text.Wrap
                    color: theme.colors.muted || theme.foreground
                }
                QuietButton {
                    Layout.fillWidth: true
                    text: qsTr("Contribute via Stripe")
                    iconName: "card"
                    onClicked: Qt.openUrlExternally(dialog.stripeUrl)
                }
                QuietButton {
                    text: dialog.copied === "stripe" ? qsTr("Link copied") : qsTr("Copy Stripe link")
                    iconName: dialog.copied === "stripe" ? "check" : "copy"
                    onClicked: {
                        backend.copyText(dialog.stripeUrl)
                        dialog.copied = "stripe"
                    }
                }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Support is voluntary. Every feature of the app is available without contributing.")
                    wrapMode: Text.Wrap
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                }
            }
        }
    }
}
