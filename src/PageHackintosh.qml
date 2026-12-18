import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Reads this computer's hardware and says whether it can run macOS, up to
// which version, with which SMBIOS, and what each part needs. The first step
// of the Hackintosh assistant; building the EFI follows.
ColumnLayout {
    id: page
    spacing: 14
    readonly property var report: backend.hackReport
    readonly property bool hasReport: report.verdict !== undefined

    readonly property var verdictLook: ({
        great: [theme.colors.green || "#98c379", "check", qsTr("Fully compatible")],
        good: [theme.colors.green || "#98c379", "check", qsTr("Compatible")],
        limited: [theme.colors.yellow || "#e5c07b", "info", qsTr("Probably works")],
        unsupported: [theme.colors.red || "#e06c75", "warning", qsTr("Not compatible")]
    })
    readonly property var statusLook: ({
        native: [theme.colors.green || "#98c379", qsTr("Works natively")],
        kext: [theme.colors.green || "#98c379", qsTr("Works with a kext")],
        manual: [theme.colors.yellow || "#e5c07b", qsTr("Works, you add the driver")],
        partial: [theme.colors.yellow || "#e5c07b", qsTr("Partly works")],
        unsupported: [theme.colors.red || "#e06c75", qsTr("No driver")]
    })
    function partName(part) {
        return ({ cpu: qsTr("Processor"), gpu: qsTr("Graphics"), wifi: "Wi-Fi", ethernet: qsTr("Ethernet"),
                  bluetooth: "Bluetooth", audio: qsTr("Audio") })[part] || part
    }

    PanelCard {
        Layout.fillWidth: true
        title: qsTr("This computer")
        subtitle: qsTr("Reads the processor, graphics, Wi-Fi, Ethernet, audio and more — nothing is changed, and no password is asked. Run it on the computer you want to check.")
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            AppIcon {
                name: "chip"
                color: theme.accent
                Layout.preferredWidth: 26
                Layout.preferredHeight: 26
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Label {
                    Layout.fillWidth: true
                    text: page.hasReport ? (page.report.machine.product || qsTr("Unknown model")) : qsTr("Not scanned yet")
                    font.pixelSize: 15
                    font.bold: true
                    elide: Text.ElideRight
                }
                Label {
                    visible: page.hasReport
                    text: (page.hasReport && page.report.machine.type === "laptop") ? qsTr("Laptop") : qsTr("Desktop")
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                }
            }
            AccentButton {
                objectName: "scanHardware"
                text: backend.scanning ? qsTr("Reading…") : page.hasReport ? qsTr("Scan again") : qsTr("Check this computer")
                iconName: "refresh"
                enabled: !backend.scanning
                onClicked: backend.scanHardware()
            }
        }
    }

    // The verdict, the macOS ceiling and the SMBIOS.
    Rectangle {
        id: verdictBox
        Layout.fillWidth: true
        visible: page.hasReport
        implicitHeight: verdictCol.implicitHeight + 32
        radius: Math.max(theme.radius, 0)
        // A safe look even before the first scan, so bindings never read undefined.
        readonly property var v: page.verdictLook[page.hasReport ? page.report.verdict : "good"] || page.verdictLook.good
        color: Qt.rgba(v[0].r, v[0].g, v[0].b, 0.12)
        border.color: Qt.rgba(v[0].r, v[0].g, v[0].b, 0.5)
        ColumnLayout {
            id: verdictCol
            anchors.fill: parent
            anchors.margins: 16
            spacing: 10
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                AppIcon {
                    name: verdictBox.v[1]
                    color: verdictBox.v[0]
                    Layout.preferredWidth: 26
                    Layout.preferredHeight: 26
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    Label {
                        text: verdictBox.v[2]
                        font.pixelSize: 18
                        font.bold: true
                        color: verdictBox.v[0]
                    }
                    Label {
                        Layout.fillWidth: true
                        text: page.hasReport ? page.report.verdictText : ""
                        wrapMode: Text.Wrap
                        font.pixelSize: 13
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 24
                visible: page.hasReport && page.report.verdict !== "unsupported"
                ColumnLayout {
                    spacing: 0
                    Label { text: qsTr("Highest macOS"); font.pixelSize: 11; color: theme.colors.muted || theme.foreground }
                    Label { text: page.hasReport ? (page.report.maxMacos.name || "—") : "—"; font.pixelSize: 16; font.bold: true }
                }
                ColumnLayout {
                    spacing: 0
                    visible: page.hasReport && page.report.smbios !== ""
                    Label { text: "SMBIOS"; font.pixelSize: 11; color: theme.colors.muted || theme.foreground }
                    Label { text: page.hasReport ? page.report.smbios : ""; font.pixelSize: 16; font.bold: true }
                }
                Item { Layout.fillWidth: true }
            }
        }
    }

    // Each part, coloured by how well it works.
    PanelCard {
        Layout.fillWidth: true
        visible: page.hasReport
        title: qsTr("Your hardware")
        Repeater {
            model: page.hasReport ? page.report.components : []
            delegate: RowLayout {
                required property var modelData
                Layout.fillWidth: true
                spacing: 12
                readonly property var look: page.statusLook[modelData.status] || page.statusLook.unsupported
                Rectangle {
                    Layout.preferredWidth: 10
                    Layout.preferredHeight: 10
                    radius: 5
                    color: look[0]
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    Label {
                        Layout.fillWidth: true
                        text: page.partName(modelData.part) + "  ·  " + modelData.name
                        elide: Text.ElideRight
                        font.pixelSize: 13
                        font.bold: true
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: modelData.note !== undefined && modelData.note !== ""
                        text: modelData.note || ""
                        wrapMode: Text.Wrap
                        color: theme.colors.muted || theme.foreground
                        font.pixelSize: 11
                    }
                }
                Label {
                    text: look[1] + (modelData.confidence === "low" ? "  (?)" : "")
                    color: look[0]
                    font.pixelSize: 12
                }
            }
        }
    }

    // Warnings and blockers, from the database.
    PanelCard {
        Layout.fillWidth: true
        visible: page.hasReport && page.report.blockers.length > 0
        title: qsTr("Worth knowing")
        Repeater {
            model: page.hasReport ? page.report.blockers : []
            delegate: RowLayout {
                required property var modelData
                Layout.fillWidth: true
                spacing: 10
                AppIcon {
                    name: modelData.severity === "fatal" ? "warning" : "info"
                    color: modelData.severity === "fatal" ? (theme.colors.red || "#e06c75") : (theme.colors.yellow || theme.foreground)
                    Layout.preferredWidth: 18
                    Layout.preferredHeight: 18
                    Layout.alignment: Qt.AlignTop
                }
                Label {
                    Layout.fillWidth: true
                    text: modelData.both !== undefined ? modelData.both
                          : (translator.language && translator.language.indexOf("pt") === 0 ? modelData.pt : modelData.en)
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                }
            }
        }
    }

    // The kexts the build will use.
    PanelCard {
        Layout.fillWidth: true
        visible: page.hasReport && page.report.kexts.length > 0
        title: qsTr("Kexts for this computer")
        subtitle: qsTr("The drivers the EFI will carry. The next step downloads them and builds the config; the ones marked “you add” aren't fetched automatically.")
        Flow {
            Layout.fillWidth: true
            spacing: 6
            Repeater {
                model: page.hasReport ? page.report.kexts : []
                delegate: Rectangle {
                    required property var modelData
                    implicitWidth: kextRow.implicitWidth + 16
                    implicitHeight: kextRow.implicitHeight + 10
                    radius: Math.min(6, theme.radius)
                    color: modelData.manual ? Qt.rgba(theme.colors.yellow ? theme.colors.yellow.r : 1, theme.colors.yellow ? theme.colors.yellow.g : 1, theme.colors.yellow ? theme.colors.yellow.b : 0, 0.15)
                                            : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                    RowLayout {
                        id: kextRow
                        anchors.centerIn: parent
                        spacing: 5
                        Label { text: modelData.name; font.pixelSize: 12; font.bold: true }
                        Label {
                            visible: modelData.manual
                            text: qsTr("you add")
                            font.pixelSize: 10
                            color: theme.colors.yellow || theme.foreground
                        }
                    }
                }
            }
        }
    }

    // Build the EFI automatically from the diagnosis.
    PanelCard {
        Layout.fillWidth: true
        visible: page.hasReport && page.report.verdict !== "unsupported"
        title: qsTr("Build the EFI automatically")
        subtitle: qsTr("Downloads OpenCore and every kext above from their official releases and writes a ready EFI folder with config.plist, the quirks, the patches, the SMBIOS and the boot arguments for this computer. The ones marked “you add” are left for you to add by hand.")

        AccentButton {
            objectName: "buildEfi"
            Layout.fillWidth: true
            text: qsTr("Build the EFI folder…")
            enabled: !backend.busy
            onClicked: backend.chooseEfiTarget()
        }

        // The result: where it landed, and anything to add or check.
        Rectangle {
            Layout.fillWidth: true
            Layout.topMargin: 4
            visible: backend.efiResult.efiPath !== undefined
            implicitHeight: resultCol.implicitHeight + 24
            radius: Math.min(6, theme.radius)
            color: Qt.rgba(theme.colors.green ? theme.colors.green.r : 0.3,
                           theme.colors.green ? theme.colors.green.g : 0.7,
                           theme.colors.green ? theme.colors.green.b : 0.3, 0.12)
            ColumnLayout {
                id: resultCol
                anchors.fill: parent
                anchors.margins: 12
                spacing: 6
                Label {
                    Layout.fillWidth: true
                    text: backend.efiResult.efiPath !== undefined
                          ? qsTr("EFI ready with OpenCore %1.").arg(backend.efiResult.ocVersion || "")
                          : ""
                    font.bold: true
                    wrapMode: Text.Wrap
                }
                Label {
                    Layout.fillWidth: true
                    visible: (backend.efiResult.manual || []).length > 0
                    text: qsTr("Add by hand on the EFI & Kexts page: %1").arg((backend.efiResult.manual || []).join(", "))
                    wrapMode: Text.Wrap
                    color: theme.colors.yellow || theme.foreground
                    font.pixelSize: 12
                }
                Repeater {
                    model: backend.efiResult.notes || []
                    delegate: Label {
                        required property string modelData
                        Layout.fillWidth: true
                        text: "• " + modelData
                        wrapMode: Text.Wrap
                        color: theme.colors.muted || theme.foreground
                        font.pixelSize: 11
                    }
                }
                QuietButton {
                    text: qsTr("Open in Files")
                    iconName: "folder"
                    onClicked: backend.openFolder(backend.efiResult.efiPath)
                }
            }
        }
    }

    Label {
        Layout.fillWidth: true
        visible: page.hasReport
        text: qsTr("Based on the built-in database. Items marked (?) are low-confidence: check them against the Dortania guide before relying on them.")
        wrapMode: Text.Wrap
        color: theme.colors.muted || theme.foreground
        font.pixelSize: 11
    }

    Item { Layout.fillHeight: true }
}
