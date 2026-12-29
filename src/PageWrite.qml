import "Catalog.js" as Catalog
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Write an image: Linux and hybrid ISOs byte for byte, compressed images on
// the fly, Windows Setup unpacked to FAT32.
ColumnLayout {
    id: page
    spacing: 14
    signal start()
    property alias verify: verifyBox.checked
    readonly property bool typing: userField.activeFocus
    readonly property var image: backend.image
    readonly property bool hasImage: image.path !== undefined && image.path !== ""
    readonly property bool canStart: hasImage && backend.drives.length > 0 && !backend.busy && image.kind !== "dmg" && image.kind !== "unknown"

    DrivePicker { Layout.fillWidth: true }

    PanelCard {
        id: catalog
        Layout.fillWidth: true
        visible: typeof backend.localInstallers === "function"
        title: qsTr("Bootable USB")
        property var entries: Catalog.items("Linux")
        property var releases: ({})
        property var pending: ({})
        readonly property var selected: entries[systems.currentIndex] || entries[0]
        readonly property bool nativeMac: Qt.platform.os === "osx" || Qt.platform.os === "macos"
        readonly property bool webOnly: family.currentText === "macOS" && !nativeMac
        readonly property string version: Catalog.version(selected, releases[selected.source])
        function lookup(force) {
            const key = selected.source
            if (!key || pending[key] || (!force && releases[key])) return
            const request = new XMLHttpRequest()
            pending = Object.assign({}, pending, { [key]: request })
            request.onreadystatechange = function() {
                if (request.readyState !== XMLHttpRequest.DONE || pending[key] !== request) return
                let data = null
                try {
                    if (request.status === 200 && request.responseText.length < 2000000)
                        data = JSON.parse(request.responseText)
                } catch (e) {}
                if (key === "macos" && data && family.currentText === "macOS") {
                    const cycle = selected.cycle
                    entries = Catalog.macItems(data)
                    systems.currentIndex = Math.max(0, entries.findIndex(i => i.cycle === cycle))
                }
                releases = Object.assign({}, releases, { [key]: data })
                pending = Object.assign({}, pending, { [key]: null })
            }
            request.open("GET", Catalog.endpoint(key))
            request.send()
            deadline.restart()
        }
        Timer {
            id: deadline
            interval: 12000
            onTriggered: {
                const tasks = catalog.pending
                catalog.pending = ({})
                for (const key in tasks) if (tasks[key]) tasks[key].abort()
            }
        }
        GridLayout {
            Layout.fillWidth: true
            columns: page.width < 680 ? 2 : 3
            enabled: !backend.busy
            ComboBox {
                id: family
                objectName: "osFamily"
                Layout.fillWidth: true
                Layout.preferredWidth: 135
                model: ["Linux", "Windows", "macOS"]
                onActivated: {
                    backend.selectInstaller("Linux", "")
                    catalog.entries = currentText === "macOS" ? Catalog.macItems(catalog.releases.macos) : Catalog.items(currentText)
                    systems.currentIndex = 0
                    versions.reload()
                    catalog.lookup(false)
                }
            }
            ComboBox {
                id: systems
                objectName: "osDistribution"
                Layout.fillWidth: true
                Layout.preferredWidth: 260
                textRole: "name"
                model: catalog.entries
                onPressedChanged: if (pressed) catalog.lookup(false)
                onActivated: {
                    backend.selectInstaller("Linux", "")
                    versions.currentIndex = -1
                    catalog.lookup(false)
                }
            }
            RowLayout {
                Layout.columnSpan: parent.columns === 2 ? 2 : 1
                QuietButton {
                    iconName: "refresh"
                    Accessible.name: qsTr("Refresh")
                    onClicked: { versions.reload(); catalog.lookup(true) }
                }
                QuietButton {
                    text: qsTr("Official site")
                    iconName: "write"
                    onClicked: Qt.openUrlExternally(catalog.selected.url)
                }
            }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.accent
            text: catalog.pending[catalog.selected.source] ? qsTr("Checking versions…")
                : catalog.version ? catalog.selected.name + "  ·  " + catalog.version
                : qsTr("Check available versions on the official site.")
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted || theme.foreground
            text: catalog.webOnly ? qsTr("Create the macOS installer on a Mac.")
                : family.currentText === "macOS" ? qsTr("Full installers in Applications · 32 GB or larger")
                : qsTr("Local images in Downloads")
        }
        ComboBox {
            id: versions
            objectName: "localInstaller"
            Layout.fillWidth: true
            visible: !catalog.webOnly
            enabled: !backend.busy && count > 0
            textRole: "name"
            valueRole: "path"
            displayText: count === 0 ? qsTr("No local installer found")
                : currentIndex < 0 || currentValue !== page.image.path ? qsTr("Choose a local installer") : currentText
            function reload() {
                if (typeof backend.localInstallers === "function") {
                    model = catalog.webOnly ? [] : backend.localInstallers(family.currentText)
                    currentIndex = model.findIndex(entry => entry.path === page.image.path)
                }
            }
            Component.onCompleted: reload()
            onActivated: index => backend.selectInstaller(family.currentText, model[index].path)
        }
    }

    PanelCard {
        Layout.fillWidth: true
        title: qsTr("Image")
        subtitle: page.hasImage ? "" : qsTr("ISO, IMG, RAW or compressed (.xz, .gz, .zst, .bz2). Linux, Windows, utilities, Raspberry Pi and more.")

        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            AppIcon {
                visible: !page.hasImage
                name: "write"
                color: theme.accent
                Layout.preferredWidth: 28
                Layout.preferredHeight: 28
            }
            OsBadge {
                objectName: "osBadge"
                visible: page.hasImage
                os: page.image.os || "unknown"
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Label {
                    objectName: "osName"
                    Layout.fillWidth: true
                    visible: page.hasImage
                    text: page.systemName()
                    font.pixelSize: 16
                    font.bold: true
                    elide: Text.ElideRight
                }
                Label {
                    objectName: "imageName"
                    Layout.fillWidth: true
                    text: page.hasImage ? page.image.name : qsTr("No image chosen")
                    font.pixelSize: page.hasImage ? 13 : 16
                    elide: Text.ElideMiddle
                }
                Label {
                    Layout.fillWidth: true
                    visible: page.hasImage
                    text: page.describe()
                    color: theme.colors.muted || theme.foreground
                    font.pixelSize: 12
                    elide: Text.ElideRight
                }
            }
            QuietButton {
                objectName: "chooseImage"
                text: qsTr("Choose…")
                iconName: "folder"
                enabled: !backend.busy
                onClicked: backend.chooseImage()
            }
        }

        Label {
            Layout.fillWidth: true
            visible: page.image.kind === "dmg"
            text: qsTr("Apple .dmg images cannot be written to a stick directly. To make a macOS installer, use the macOS page.")
            wrapMode: Text.Wrap
            color: theme.colors.yellow || theme.foreground
        }
        Label {
            Layout.fillWidth: true
            visible: page.image.kind === "iso" && !page.image.hybrid && !backend.windowsMode
            text: qsTr("This ISO has no partition table of its own, so it may not start from a stick when copied as is. If it is Windows Setup, turn on Windows mode.")
            wrapMode: Text.Wrap
            color: theme.colors.yellow || theme.foreground
        }

        RowLayout {
            Layout.fillWidth: true
            visible: page.image.kind === "iso"
            Switch {
                objectName: "windowsSwitch"
                checked: backend.windowsMode
                enabled: !backend.busy
                onToggled: backend.windowsMode = checked
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Windows mode: unpack the ISO to a FAT32 stick that starts on UEFI computers (large install images are split)")
                wrapMode: Text.Wrap
                font.pixelSize: 13
            }
        }
        RowLayout {
            Layout.fillWidth: true
            visible: !backend.windowsMode && page.image.kind !== "apple"
            CheckBox {
                id: verifyBox
                objectName: "verifyBox"
                checked: true
                enabled: !backend.busy
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Verify after writing: read the drive back and compare it with the image")
                wrapMode: Text.Wrap
                font.pixelSize: 13
            }
        }
    }

    PanelCard {
        Layout.fillWidth: true
        objectName: "windowsOptions"
        visible: page.hasImage && backend.windowsMode
        title: qsTr("Windows options")
        subtitle: qsTr("Answered for you during installation, on x86, x64 and ARM64 alike. Nothing else in Windows changes.")
        GridLayout {
            Layout.fillWidth: true
            columns: width > 640 ? 2 : 1
            columnSpacing: 16
            rowSpacing: 0
            Repeater {
                model: [
                    ["bypass", qsTr("Remove the TPM 2.0, Secure Boot, 4 GB RAM and processor requirements")],
                    ["online", qsTr("Allow installing without a Microsoft account or internet")],
                    ["privacy", qsTr("Answer the data collection questions with no")],
                    ["regional", qsTr("Use this computer's language, region and keyboard (%1)").arg(Qt.locale().name.replace("_", "-"))],
                    ["bitlocker", qsTr("Turn off automatic BitLocker encryption")]
                ]
                delegate: CheckBox {
                    required property var modelData
                    Layout.fillWidth: true
                    text: modelData[1]
                    checked: !!backend.windowsOptions[modelData[0]]
                    enabled: !backend.busy
                    onToggled: page.setOption(modelData[0], checked)
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Label {
                text: qsTr("Local account")
                font.pixelSize: 13
            }
            TextField {
                id: userField
                objectName: "windowsUser"
                Layout.fillWidth: true
                placeholderText: qsTr("Name, or empty to create it during installation")
                text: backend.windowsOptions.user || ""
                maximumLength: 20
                validator: RegularExpressionValidator { regularExpression: /[A-Za-z0-9._ -]*/ }
                enabled: !backend.busy
                onTextEdited: page.setOption("user", text)
                Material.roundedScale: theme.radius
            }
        }
        Label {
            Layout.fillWidth: true
            visible: (backend.windowsOptions.user || "") !== ""
            text: qsTr("Created without a password; Windows asks for one at the first sign-in.")
            color: theme.colors.muted || theme.foreground
            font.pixelSize: 12
        }
    }

    PanelCard {
        Layout.fillWidth: true
        objectName: "windowsApps"
        visible: page.hasImage && backend.windowsMode
        title: qsTr("Apps installed with Windows")
        subtitle: qsTr("Installed automatically, from their official sources, a few minutes after the first sign-in with internet. %n chosen.", "", (backend.windowsOptions.apps || []).length)
        Flow {
            Layout.fillWidth: true
            spacing: 4
            Repeater {
                model: backend.wingetCatalog
                delegate: CheckBox {
                    required property var modelData
                    text: modelData.name
                    checked: (backend.windowsOptions.apps || []).indexOf(modelData.id) >= 0
                    enabled: !backend.busy
                    onToggled: page.toggleApp(modelData.id, checked)
                }
            }
        }
    }

    PanelCard {
        Layout.fillWidth: true
        visible: page.hasImage && page.image.kind !== "apple"
        title: qsTr("Checksum")
        subtitle: qsTr("Compare it with the SHA-256 published by whoever made the image, to be sure it was not damaged or altered.")
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            QuietButton {
                text: backend.hashing ? qsTr("Calculating…") : qsTr("Calculate SHA-256")
                iconName: "hash"
                enabled: !backend.hashing
                onClicked: backend.computeHash()
            }
            TextField {
                Layout.fillWidth: true
                visible: backend.imageHash !== ""
                readOnly: true
                text: backend.imageHash
                font.family: "monospace"
                font.pixelSize: 12
                Material.roundedScale: theme.radius
            }
            QuietButton {
                visible: backend.imageHash !== ""
                iconName: "copy"
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Copy")
                onClicked: backend.copyText(backend.imageHash)
            }
        }
    }

    Item { Layout.fillHeight: true }

    RowLayout {
        Layout.fillWidth: true
        Item { Layout.fillWidth: true }
        AccentButton {
            objectName: "startWrite"
            text: backend.windowsMode ? qsTr("Create Windows stick") : qsTr("Write")
            iconName: "write"
            enabled: page.canStart
            onClicked: page.start()
        }
    }

    function setOption(key, value) {
        const options = Object.assign({}, backend.windowsOptions)
        options[key] = value
        backend.windowsOptions = options
    }
    function toggleApp(id, on) {
        const apps = (backend.windowsOptions.apps || []).filter(a => a !== id)
        if (on)
            apps.push(id)
        setOption("apps", apps)
    }
    function archName(arch) {
        return arch === "x64" ? qsTr("64-bit (x64)") : arch === "x86" ? qsTr("32-bit (x86)") : arch === "arm64" ? "ARM64" : ""
    }
    function systemName() {
        const name = image.osName || qsTr("System not recognised")
        const parts = [name]
        if (image.arch)
            parts.push(archName(image.arch))
        if (image.language)
            parts.push(image.language)
        return parts.join("  ·  ")
    }

    function describe() {
        if (image.kind === "apple") return "Apple · createinstallmedia"
        const parts = [backend.formatSize(image.size)]
        if (image.compression)
            parts.push(qsTr("compressed (%1)").arg(image.compression))
        if (image.kind === "iso")
            parts.push(backend.windowsMode ? qsTr("Windows Setup ISO") : (image.hybrid ? qsTr("bootable hybrid ISO") : qsTr("ISO")))
        else if (image.kind === "img")
            parts.push(qsTr("disk image"))
        if (image.volumeLabel && image.volumeLabel !== image.osName)
            parts.push(image.volumeLabel)
        return parts.join("  ·  ")
    }
}
