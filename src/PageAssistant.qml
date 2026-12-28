import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The built-in AI assistant. Configure any provider (free or paid) by pasting
// an API key — the provider is recognised from the key, the key is tested with
// a real request, and it is saved. Then ask it anything: Hackintosh planning,
// kexts, config.plist, fixing a boot problem, optimizing or recovering.
ColumnLayout {
    id: page
    spacing: 14
    readonly property alias typing: input.activeFocus
    property string preset: ""

    // ---- Setup: provider + key ------------------------------------------
    PanelCard {
        Layout.fillWidth: true
        title: qsTr("AI provider")
        subtitle: ai.configured
            ? qsTr("Connected. Paste a different key to switch provider, or clear it to disconnect.")
            : qsTr("Paste an API key from any provider — Anthropic, OpenAI, Gemini, Mistral, Groq, DeepSeek, xAI, OpenRouter or a local Ollama. The provider is recognised automatically, the key is tested, and nothing of yours is ever sent with it.")

        // Connected summary.
        RowLayout {
            Layout.fillWidth: true
            visible: ai.configured
            spacing: 10
            AppIcon {
                name: "check"
                color: theme.colors.green || theme.accent
                Layout.preferredWidth: 22
                Layout.preferredHeight: 22
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Label {
                    text: ai.providerLabel
                    font.pixelSize: 15
                    font.bold: true
                }
                Label {
                    text: qsTr("Model: %1").arg(ai.model)
                    font.pixelSize: 12
                    color: theme.colors.muted || theme.foreground
                }
            }
            QuietButton {
                text: qsTr("Disconnect")
                iconName: "trash"
                enabled: !ai.busy
                onClicked: ai.clearConfig()
            }
        }

        // Key entry.
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            TextField {
                id: keyField
                Layout.fillWidth: true
                echoMode: TextInput.Password
                placeholderText: qsTr("Paste your API key (sk-…, AIza…, gsk_…) or leave empty for local Ollama")
                enabled: !ai.busy
                Material.roundedScale: theme.radius
                onAccepted: if (!ai.busy) ai.testKey(text, providerBox.currentProvider)
                readonly property string guessed: ai.guessProvider(text)
            }
            AccentButton {
                objectName: "testKey"
                text: ai.busy ? qsTr("Testing…") : qsTr("Test & save")
                iconName: "check"
                enabled: !ai.busy && (keyField.text.length > 0 || providerBox.currentProvider === "ollama")
                onClicked: ai.testKey(keyField.text, providerBox.currentProvider)
            }
        }

        // Provider override (used when the key prefix is ambiguous, e.g. a
        // bare sk- for OpenAI vs DeepSeek vs Mistral, or a custom endpoint).
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Label {
                text: qsTr("Provider:")
                font.pixelSize: 13
                color: theme.colors.muted || theme.foreground
            }
            ComboBox {
                id: providerBox
                Layout.preferredWidth: 260
                enabled: !ai.busy
                textRole: "label"
                valueRole: "id"
                model: ai.providers
                readonly property string currentProvider:
                    keyField.guessed !== "" && currentIndex <= 0 ? keyField.guessed
                                                                 : (currentValue || "")
                // Index 0 is a sentinel "Detect automatically".
                Component.onCompleted: currentIndex = -1
                displayText: currentIndex < 0
                    ? (keyField.guessed !== ""
                        ? qsTr("Detected: %1").arg(ai.providers[detectRow(keyField.guessed)] ? ai.providers[detectRow(keyField.guessed)].label : keyField.guessed)
                        : qsTr("Detect automatically"))
                    : currentText
                function detectRow(id) {
                    for (var i = 0; i < ai.providers.length; i++)
                        if (ai.providers[i].id === id) return i
                    return -1
                }
            }
            Item { Layout.fillWidth: true }
        }

        // Status / error line.
        Label {
            Layout.fillWidth: true
            visible: ai.status !== "" || ai.lastError !== ""
            text: ai.lastError !== "" ? ai.lastError : ai.status
            wrapMode: Text.Wrap
            font.pixelSize: 12
            color: ai.lastError !== "" ? (theme.colors.red || theme.foreground)
                                       : (theme.colors.muted || theme.foreground)
        }

        // Model picker, once connected.
        RowLayout {
            Layout.fillWidth: true
            visible: ai.configured && ai.models.length > 1
            spacing: 10
            Label {
                text: qsTr("Model:")
                font.pixelSize: 13
                color: theme.colors.muted || theme.foreground
            }
            ComboBox {
                Layout.preferredWidth: 320
                enabled: !ai.busy
                model: ai.models
                currentIndex: Math.max(0, ai.models.indexOf(ai.model))
                onActivated: ai.chooseModel(currentText)
            }
            QuietButton {
                iconName: "refresh"
                text: qsTr("Reload")
                enabled: !ai.busy
                onClicked: ai.listModels()
            }
            Item { Layout.fillWidth: true }
        }
    }

    // ---- What to ask about (presets) ------------------------------------
    PanelCard {
        Layout.fillWidth: true
        visible: ai.configured
        title: qsTr("What do you need help with?")
        subtitle: qsTr("Pick a focus so the answers are tuned to the task, then type your question below.")
        Flow {
            Layout.fillWidth: true
            spacing: 8
            Repeater {
                model: [
                    { key: "",           label: qsTr("General") },
                    { key: "hackintosh", label: qsTr("Hackintosh plan") },
                    { key: "kext",       label: qsTr("Kexts") },
                    { key: "plist",      label: qsTr("config.plist") },
                    { key: "bug",        label: qsTr("Fix a boot problem") },
                    { key: "optimize",   label: qsTr("Optimize") },
                    { key: "recover",    label: qsTr("Recover") }
                ]
                delegate: Rectangle {
                    required property var modelData
                    readonly property bool active: page.preset === modelData.key
                    implicitWidth: chipLabel.implicitWidth + 24
                    implicitHeight: chipLabel.implicitHeight + 14
                    radius: Math.min(8, theme.radius)
                    color: active ? (theme.colors.selection || Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.2))
                                  : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.06)
                    border.color: active ? theme.accent : "transparent"
                    Label {
                        id: chipLabel
                        anchors.centerIn: parent
                        text: modelData.label
                        font.pixelSize: 12
                        font.bold: active
                        color: active ? theme.accent : theme.foreground
                    }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    TapHandler { onTapped: page.preset = modelData.key }
                }
            }
        }
    }

    // ---- Conversation ----------------------------------------------------
    PanelCard {
        Layout.fillWidth: true
        Layout.fillHeight: true
        visible: ai.configured
        title: qsTr("Conversation")

        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            QuietButton {
                iconName: "close"
                text: qsTr("Clear")
                visible: ai.messages.length > 0
                enabled: !ai.busy
                onClicked: ai.clearChat()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 220
            radius: Math.min(8, theme.radius)
            color: theme.colors.dark_background || Qt.darker(theme.background, 1.1)
            border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.1)

            Label {
                anchors.centerIn: parent
                width: parent.width - 40
                visible: ai.messages.length === 0
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: qsTr("Ask anything — for example “Which kexts do I need for a B460 board with an i5-10400 and UHD 630?” or “OpenCore stops at the Apple logo, where do I start?”")
                color: theme.colors.muted || theme.foreground
                font.pixelSize: 13
            }

            ListView {
                id: chat
                anchors.fill: parent
                anchors.margins: 10
                clip: true
                spacing: 10
                model: ai.messages
                onCountChanged: positionViewAtEnd()
                ScrollBar.vertical: ScrollBar {}
                delegate: Row {
                    required property var modelData
                    width: chat.width
                    layoutDirection: modelData.role === "user" ? Qt.RightToLeft : Qt.LeftToRight
                    Rectangle {
                        readonly property bool isUser: modelData.role === "user"
                        readonly property bool isError: modelData.role === "error"
                        width: Math.min(chat.width * 0.82, bubble.implicitWidth + 24)
                        height: bubble.implicitHeight + 18
                        radius: Math.min(10, theme.radius)
                        color: isUser ? theme.accent
                             : isError ? Qt.rgba((theme.colors.red || theme.accent).r, (theme.colors.red || theme.accent).g, (theme.colors.red || theme.accent).b, 0.14)
                             : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                        Label {
                            id: bubble
                            anchors.fill: parent
                            anchors.margins: 9
                            text: modelData.text
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                            font.pixelSize: 13
                            color: parent.isUser ? (theme.accentForeground || "white")
                                 : parent.isError ? (theme.colors.red || theme.foreground)
                                 : theme.foreground
                        }
                    }
                }
            }
        }

        // Input row.
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(120, Math.max(44, input.implicitHeight + 16))
                radius: Math.min(8, theme.radius)
                color: theme.colors.dark_background || Qt.darker(theme.background, 1.1)
                border.color: input.activeFocus ? theme.accent
                    : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.12)
                ScrollView {
                    anchors.fill: parent
                    anchors.margins: 4
                    TextArea {
                        id: input
                        objectName: "assistantInput"
                        placeholderText: qsTr("Type your question…  (Enter to send, Shift+Enter for a new line)")
                        wrapMode: TextArea.Wrap
                        enabled: !ai.busy
                        background: null
                        Keys.onReturnPressed: event => {
                            if (event.modifiers & Qt.ShiftModifier) {
                                event.accepted = false
                            } else {
                                event.accepted = true
                                page.send()
                            }
                        }
                    }
                }
            }
            AccentButton {
                objectName: "assistantSend"
                text: ai.busy ? qsTr("…") : qsTr("Send")
                iconName: "write"
                enabled: !ai.busy && input.text.trim().length > 0
                onClicked: page.send()
            }
        }
    }

    // Prompt to connect, when nothing is set up yet.
    Label {
        Layout.fillWidth: true
        visible: !ai.configured
        text: qsTr("Connect a provider above to start. A free key (Groq, Gemini or a local Ollama) works too — the assistant always uses the best model your key is allowed to run.")
        wrapMode: Text.Wrap
        color: theme.colors.muted || theme.foreground
        font.pixelSize: 12
    }

    Item { Layout.fillHeight: true; visible: !ai.configured }

    function send() {
        if (ai.busy || input.text.trim().length === 0)
            return
        ai.sendPrompt(input.text, page.preset)
        input.clear()
    }
}
