import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    readonly property bool compact: width < 1024
    readonly property int gutter: compact ? 14 : 28
    width: Math.min(1180, Screen.desktopAvailableWidth)
    height: Math.min(800, Screen.desktopAvailableHeight)
    minimumWidth: 820
    minimumHeight: 560
    visible: true
    title: "GCP-USB-TOOLS"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    // 0 write 1 format 2 macOS stick 3 EFI 4 backup 5 clone 6 images 7 repair 8 password 9 hackintosh.
    property int page: 0
    readonly property bool dialogOpen: confirm.opened || support.opened || help.opened || quitAsk.opened
    readonly property bool typing: dialogOpen || formatPage.typing || efiPage.typing || writePage.typing || passwordPage.typing || assistantPage.typing
    readonly property var pages: [
        { icon: "write", title: qsTr("Write image"), subtitle: qsTr("Bootable sticks from ISO and IMG files: Linux, Windows, utilities.") },
        { icon: "format", title: qsTr("Format"), subtitle: qsTr("Erase a drive and choose its file system.") },
        { icon: "laptop", title: qsTr("macOS stick"), subtitle: qsTr("OpenCore installer sticks for Hackintosh.") },
        { icon: "chip", title: qsTr("EFI & Kexts"), subtitle: qsTr("Mount EFI partitions and manage OpenCore kexts.") },
        { icon: "backup", title: qsTr("Back up"), subtitle: qsTr("Save a whole drive as an image file.") },
        { icon: "copy", title: qsTr("Clone disk"), subtitle: qsTr("Copy a whole disk onto another, the system's included, ready to start from.") },
        { icon: "folder", title: qsTr("Images"), subtitle: qsTr("Mount an image on this computer or extract what it holds.") },
        { icon: "wrench", title: qsTr("Repair & Recover"), subtitle: qsTr("Fix a drive that won't open and recover deleted or lost files.") },
        { icon: "lock", title: qsTr("Password"), subtitle: qsTr("Recover a forgotten password for your own locked file.") },
        { icon: "laptop", title: qsTr("Hackintosh"), subtitle: qsTr("Check if this computer can run macOS, and what it needs.") },
        { icon: "spark", title: qsTr("AI assistant"), subtitle: qsTr("Set up any AI provider and get help with Hackintosh, kexts, config.plist, fixing problems, optimizing and recovering.") },
        { icon: "chip", title: "Hardware", subtitle: qsTr("Inspect this computer and export a system report.") }
    ]
    // The tools gathered into groups for the sidebar; each number is an index
    // into pages above, so the pages and shortcuts keep their order.
    readonly property var groups: [
        { title: qsTr("Drive & media"), items: [0, 1, 5, 4, 7] },
        { title: qsTr("Disk images"), items: [6] },
        { title: qsTr("Hackintosh"), items: [9, 2, 3] },
        { title: qsTr("System"), items: [11] },
        { title: qsTr("Files"), items: [8] },
        { title: qsTr("Assistant"), items: [10] }
    ]

    Shortcut { sequence: "?"; enabled: !win.typing || help.opened; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: win.close() }
    Shortcut { sequence: "1"; enabled: !win.typing; onActivated: win.page = 0 }
    Shortcut { sequence: "2"; enabled: !win.typing; onActivated: win.page = 1 }
    Shortcut { sequence: "3"; enabled: !win.typing; onActivated: win.page = 2 }
    Shortcut { sequence: "4"; enabled: !win.typing; onActivated: win.page = 3 }
    Shortcut { sequence: "5"; enabled: !win.typing; onActivated: win.page = 4 }
    Shortcut { sequence: "6"; enabled: !win.typing; onActivated: win.page = 5 }
    Shortcut { sequence: "7"; enabled: !win.typing; onActivated: win.page = 6 }
    Shortcut { sequence: "8"; enabled: !win.typing; onActivated: win.page = 7 }
    Shortcut { sequence: "9"; enabled: !win.typing; onActivated: win.page = 8 }
    Shortcut { sequence: "0"; enabled: !win.typing; onActivated: win.page = 9 }
    Shortcut { sequence: "Ctrl+O"; enabled: !win.dialogOpen && !backend.busy; onActivated: { win.page = 0; backend.chooseImage() } }
    Shortcut { sequence: "R"; enabled: !win.typing && !backend.busy; onActivated: backend.refreshDrives() }
    Shortcut { sequence: "A"; enabled: !win.typing; onActivated: support.open() }
    Shortcut { sequence: "Space"; enabled: !win.typing && !backend.busy; onActivated: win.startCurrent() }
    Shortcut { sequence: "Escape"; enabled: backend.busy && !win.dialogOpen; onActivated: backend.cancel() }

    // Closing mid-write asks first; the work itself would finish anyway.
    onClosing: close => {
        if (backend.busy && !quitAsk.confirmed) {
            close.accepted = false
            quitAsk.open()
        }
    }

    function startCurrent() {
        if (page === 0 && writePage.canStart)
            writePage.start()
        else if (page === 1 && formatPage.canStart)
            formatPage.start()
        else if (page === 2 && macPage.canStart)
            macPage.start()
        else if (page === 4 && backend.drives.length > 0)
            backend.chooseBackupTarget()
        else if (page === 5 && clonePage.canStart)
            clonePage.start()
        else if (page === 6 && backend.image.path)
            backend.mountImage()
        else if (page === 7 && repairPage.canStart)
            repairPage.repair()
        else if (page === 8 && passwordPage.canStart)
            backend.recoverPassword("")
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            anchors.fill: parent
            spacing: 0

            // The sidebar: brand, the five tools, support and credits.
            Rectangle {
                Layout.preferredWidth: win.compact ? 212 : 250
                Layout.maximumWidth: Layout.preferredWidth
                Layout.fillHeight: true
                color: theme.colors.dark_background || Qt.darker(theme.background, 1.2)

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: win.compact ? 9 : 14
                    spacing: 6

                    RowLayout {
                        spacing: 12
                        Layout.bottomMargin: 12
                        Layout.topMargin: 2
                        Image {
                            source: "qrc:/gcp-usb-tools.svg"
                            sourceSize: Qt.size(96, 96)
                            Layout.preferredWidth: 44
                            Layout.preferredHeight: 44
                        }
                        ColumnLayout {
                            spacing: 0
                            Label {
                                text: "GCP-USB-TOOLS"
                                font.pixelSize: 16
                                font.bold: true
                            }
                            Label {
                                text: qsTr("Version %1").arg(appVersion)
                                font.pixelSize: 11
                                color: theme.colors.muted || theme.foreground
                            }
                            Label {
                                objectName: "checkUpdatesLink"
                                // Hidden while the banner itself is handling an update.
                                visible: updater.state === 0 || updater.state === 1
                                         || updater.state === 3 || updater.state === 6
                                text: updater.state === 1 ? qsTr("Checking…") : qsTr("Check for updates")
                                font.pixelSize: 11
                                font.underline: updateHover.hovered
                                color: theme.colors.magenta || theme.accent
                                HoverHandler { id: updateHover; cursorShape: Qt.PointingHandCursor }
                                TapHandler { enabled: updater.state !== 1; onTapped: updater.check() }
                            }
                        }
                    }

                    // The tools, gathered into clear groups instead of one long
                    // list, so each job is easy to find. The list scrolls on its
                    // own when the window is short, so the footer is never cut off.
                    ScrollView {
                        id: navScroll
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                        ScrollBar.vertical.policy: ScrollBar.AsNeeded
                        ColumnLayout {
                            width: navScroll.availableWidth
                            spacing: 2
                    Repeater {
                        model: win.groups
                        delegate: ColumnLayout {
                            id: group
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: 2
                            Label {
                                text: group.modelData.title
                                font.pixelSize: 11
                                font.bold: true
                                font.capitalization: Font.AllUppercase
                                color: theme.colors.muted || theme.foreground
                                Layout.topMargin: 9
                                Layout.leftMargin: 8
                                Layout.bottomMargin: 2
                            }
                            Repeater {
                                model: group.modelData.items
                                delegate: Rectangle {
                                    id: nav
                                    required property int modelData
                                    objectName: "nav" + modelData
                                    readonly property int pageIndex: modelData
                                    Layout.fillWidth: true
                                    implicitHeight: 38
                                    radius: Math.min(8, theme.radius)
                                    color: win.page === pageIndex ? (theme.colors.selection || Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.2))
                                                              : (navHover.hovered ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.06) : "transparent")
                                    HoverHandler { id: navHover; cursorShape: Qt.PointingHandCursor }
                                    TapHandler { onTapped: win.page = nav.pageIndex }
                                    Rectangle {
                                        visible: win.page === nav.pageIndex
                                        width: 3
                                        height: 22
                                        radius: 2
                                        color: theme.accent
                                        anchors.verticalCenter: parent.verticalCenter
                                        anchors.left: parent.left
                                    }
                                    RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: 14
                                        anchors.rightMargin: 10
                                        spacing: 12
                                        AppIcon {
                                            name: win.pages[nav.pageIndex].icon
                                            color: win.page === nav.pageIndex ? theme.accent : theme.foreground
                                            Layout.preferredWidth: 20
                                            Layout.preferredHeight: 20
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            text: win.pages[nav.pageIndex].title
                                            font.pixelSize: 14
                                            font.bold: win.page === nav.pageIndex
                                            elide: Text.ElideRight
                                        }
                                    }
                                }
                            }
                        }
                    }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        QuietButton {
                            objectName: "supportButton"
                            Layout.fillWidth: true
                            text: win.compact ? "" : qsTr("Support the project")
                            ToolTip.text: qsTr("Support the project")
                            ToolTip.visible: win.compact && hovered
                            iconName: "heart"
                            onClicked: support.open()
                        }
                        QuietButton {
                            objectName: "languageButton"
                            iconName: "globe"
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Language")
                            onClicked: languageMenu.open()
                            Menu {
                                id: languageMenu
                                readonly property var options: [
                                    ["auto", qsTr("Automatic (system)")],
                                    ["pt-BR", "Português"],
                                    ["en", "English"],
                                    ["es", "Español"]
                                ]
                                Repeater {
                                    model: languageMenu.options
                                    delegate: MenuItem {
                                        required property var modelData
                                        text: modelData[1]
                                        checkable: true
                                        checked: modelData[0] === "auto" ? translator.override === ""
                                                                         : translator.override === modelData[0]
                                        onTriggered: translator.setLanguage(modelData[0])
                                    }
                                }
                            }
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        Layout.topMargin: 8
                        text: qsTr("Developed by Bruno Albertini")
                        font.pixelSize: 12
                        wrapMode: Text.Wrap
                        color: theme.colors.muted || theme.foreground
                    }
                    Label {
                        text: "<a href=\"https://www.gestaoculturalpro.com.br\">Gestão Cultural Pro ↗</a>"
                        textFormat: Text.StyledText
                        linkColor: theme.colors.magenta || theme.accent
                        font.pixelSize: 12
                        font.bold: true
                        onLinkActivated: link => Qt.openUrlExternally(link)
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                    }
                }
            }

            // The tool on the right, its status below it.
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                UpdateBanner {
                    objectName: "updateBanner"
                    Layout.fillWidth: true
                    Layout.leftMargin: win.gutter
                    Layout.rightMargin: win.gutter
                    Layout.topMargin: 16
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: win.gutter
                    Layout.rightMargin: win.gutter
                    Layout.topMargin: 22
                    Layout.bottomMargin: 8
                    spacing: 2
                    Label {
                        objectName: "pageTitle"
                        text: win.pages[win.page].title
                        font.pixelSize: win.compact ? 20 : 24
                        font.bold: true
                    }
                    Label {
                        Layout.fillWidth: true
                        text: win.pages[win.page].subtitle
                        color: theme.colors.muted || theme.foreground
                        elide: Text.ElideRight
                    }
                }

                StackLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    currentIndex: win.page

                    ScrollPage {
                        PageWrite {
                            id: writePage
                            anchors.fill: parent
                            anchors.margins: win.gutter
                            anchors.topMargin: 10
                            onStart: confirm.ask(writePage.image.kind === "apple" ? qsTr("Creating the macOS stick") : backend.windowsMode ? qsTr("Creating the Windows stick") : qsTr("Writing the image"),
                                                 () => backend.writeImage(writePage.verify))
                        }
                    }
                    ScrollPage {
                        PageFormat {
                            id: formatPage
                            anchors.fill: parent
                            anchors.margins: win.gutter
                            anchors.topMargin: 10
                            onStart: confirm.ask(qsTr("Formatting"), () => backend.formatDrive(formatPage.table, formatPage.fs, formatPage.label))
                        }
                    }
                    ScrollPage {
                        PageMac {
                            id: macPage
                            anchors.fill: parent
                            anchors.margins: win.gutter
                            anchors.topMargin: 10
                            onStart: confirm.ask(qsTr("Creating the macOS stick"), () => backend.createMacUsb())
                        }
                    }
                    ScrollPage {
                        PageEfi {
                            id: efiPage
                            anchors.fill: parent
                            anchors.margins: win.gutter
                            anchors.topMargin: 10
                        }
                    }
                    ScrollPage {
                        PageBackup {
                            anchors.fill: parent
                            anchors.margins: win.gutter
                            anchors.topMargin: 10
                        }
                    }
                    ScrollPage {
                        PageClone {
                            id: clonePage
                            anchors.fill: parent
                            anchors.margins: win.gutter
                            anchors.topMargin: 10
                            onStart: confirm.ask(qsTr("Cloning"), () => backend.cloneDrive(clonePage.sourcePath, clonePage.targetPath, clonePage.verify),
                                                 clonePage.target)
                        }
                    }
                    ScrollPage {
                        PageImages {
                            anchors.fill: parent
                            anchors.margins: win.gutter
                            anchors.topMargin: 10
                        }
                    }
                    ScrollPage {
                        PageRepair {
                            id: repairPage
                            anchors.fill: parent
                            anchors.margins: win.gutter
                            anchors.topMargin: 10
                            onRepair: backend.repairDrive()
                        }
                    }
                    ScrollPage {
                        PagePassword {
                            id: passwordPage
                            anchors.fill: parent
                            anchors.margins: win.gutter
                            anchors.topMargin: 10
                        }
                    }
                    ScrollPage {
                        PageHackintosh {
                            anchors.fill: parent
                            anchors.margins: win.gutter
                            anchors.topMargin: 10
                        }
                    }
                    ScrollPage {
                        PageAssistant {
                            id: assistantPage
                            anchors.fill: parent
                            anchors.margins: win.gutter
                            anchors.topMargin: 10
                        }
                    }
                    ScrollPage {
                        PageHardware {
                            anchors.fill: parent
                            anchors.margins: win.gutter
                            anchors.topMargin: 10
                        }
                    }
                }

                StatusBar {
                    Layout.fillWidth: true
                }
            }
        }
    }

    ConfirmErase { id: confirm }
    SupportDialog { id: support }

    Popup {
        id: quitAsk
        property bool confirmed: false
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection || theme.accent
            radius: theme.radius
        }
        ColumnLayout {
            implicitWidth: 420
            spacing: 14
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true
            Label {
                Layout.fillWidth: true
                text: qsTr("An operation is still running. Close the window and let it finish in the background?")
                wrapMode: Text.Wrap
                font.pixelSize: 15
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                QuietButton {
                    text: qsTr("Keep open")
                    onClicked: quitAsk.close()
                }
                AccentButton {
                    text: qsTr("Close window")
                    onClicked: {
                        quitAsk.confirmed = true
                        quitAsk.close()
                        win.close()
                    }
                }
            }
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection || theme.accent
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Keyboard shortcuts")
                font.pixelSize: 18
                font.bold: true
                Layout.bottomMargin: 6
            }
            Repeater {
                model: [
                    { keys: "1 – 5", action: qsTr("Go to a tool") },
                    { keys: "Ctrl+O", action: qsTr("Choose an image") },
                    { keys: "Space", action: qsTr("Start the current tool") },
                    { keys: "Esc", action: qsTr("Cancel the running operation") },
                    { keys: "R", action: qsTr("Read the drives again") },
                    { keys: "A", action: qsTr("Support the project") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24
                    Label {
                        Layout.preferredWidth: 80
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }
}
