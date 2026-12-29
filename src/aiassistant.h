// AI assistant: multi-provider configuration and chat for GCP-USB-Tools.
//
// Cross-platform (macOS, Windows, Linux). Networking goes through `curl`
// (QProcess) with a generic User-Agent, exactly like updater.cpp and
// macosdownload.cpp, so nothing of the user's identity is ever sent.
//
// The same provider pattern as the GCP app series: guess the provider from
// the key prefix, list models, rank them, test the key by a real tiny chat
// (best model down to the simplest until one answers), then save. Chat then
// uses the Anthropic, Gemini or OpenAI-compatible shape per provider.
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

#include <functional>

class QThread;

// A single provider definition.
struct AiProvider {
    QString id;        // "anthropic", "openai", ...
    QString label;     // human name
    QString baseUrl;   // e.g. https://api.anthropic.com
    QString chatPath;  // e.g. /v1/messages or /v1/chat/completions
    QString modelsPath;// e.g. /v1/models ("" = no listing endpoint)
    QStringList keyPrefixes; // prefixes that identify this provider from a key
    QString authStyle; // "bearer" | "x-api-key" | "query-key" | "x-goog" | "none"
    QString shape;     // "anthropic" | "openai" | "gemini"
    bool needsKey = true;
    QStringList preferredModels; // ranked best-first fallback list
};

// Result of a background network job, delivered back on the GUI thread.
struct AiJobResult {
    bool ok = false;
    int httpStatus = 0;
    QString text;        // chat reply or raw body
    QString error;       // human-readable error
    QStringList models;  // for a list-models job
    QString model;       // model that answered (key test)
};

class AiAssistant : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool configured READ configured NOTIFY configChanged)
    Q_PROPERTY(QString providerId READ providerId NOTIFY configChanged)
    Q_PROPERTY(QString providerLabel READ providerLabel NOTIFY configChanged)
    Q_PROPERTY(QString model READ model NOTIFY configChanged)
    Q_PROPERTY(QStringList models READ models NOTIFY modelsChanged)
    Q_PROPERTY(QVariantList providers READ providers CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY statusChanged)
    Q_PROPERTY(QVariantList messages READ messages NOTIFY messagesChanged)

public:
    explicit AiAssistant(QObject *parent = nullptr);
    ~AiAssistant() override;

    bool configured() const { return m_configured; }
    QString providerId() const { return m_providerId; }
    QString providerLabel() const;
    QString model() const { return m_model; }
    QStringList models() const { return m_models; }
    QVariantList providers() const;
    bool busy() const { return m_busy; }
    QString status() const { return m_status; }
    QString lastError() const { return m_lastError; }
    QVariantList messages() const { return m_messages; }

    // Guess the provider id from a key's prefix. "" if unknown.
    Q_INVOKABLE QString guessProvider(const QString &key) const;

    // Validate a key: detect (or use the hint) provider, list and rank models,
    // then chat-test from best to simplest until one answers. On success the
    // config is remembered in memory (call saveConfig to persist).
    Q_INVOKABLE void testKey(const QString &key, const QString &providerHint = QString());

    // Fetch the model list for the active provider/key.
    Q_INVOKABLE void listModels();

    // Pick a specific model (must be one of models()).
    Q_INVOKABLE void chooseModel(const QString &model);

    // Send a user prompt using the active provider/model. Appends to messages.
    // `preset` selects a system prompt: "" (general), "hackintosh", "kext",
    // "plist", "bug", "optimize", "recover".
    Q_INVOKABLE void sendPrompt(const QString &text, const QString &preset = QString());

    // Persist / load / forget the saved config (provider, key, model).
    Q_INVOKABLE bool saveConfig();
    Q_INVOKABLE void loadConfig();
    Q_INVOKABLE void clearConfig();

    // Clear the on-screen conversation (keeps the saved key).
    Q_INVOKABLE void clearChat();

signals:
    void configChanged();
    void modelsChanged();
    void busyChanged();
    void statusChanged();
    void messagesChanged();
    void keyTested(bool ok, const QString &message);

private:
    const AiProvider *providerById(const QString &id) const;
    QVector<QString> rankModels(const QString &providerId, QStringList models) const;
    QString configPath() const;
    void setBusy(bool b);
    void setStatus(const QString &s, const QString &err = QString());
    void appendMessage(const QString &role, const QString &text);

    // Run `fn` on a worker thread, then deliver `done(result)` on this thread.
    void runJob(std::function<AiJobResult()> fn,
                std::function<void(const AiJobResult &)> done);

    // Blocking network primitives (run on worker threads).
    static AiJobResult httpJson(const AiProvider &p, const QString &key,
                                const QString &path, const QByteArray &body,
                                const QString &method);
    static AiJobResult doListModels(const AiProvider &p, const QString &key);
    static AiJobResult doChat(const AiProvider &p, const QString &key,
                              const QString &model, const QString &system,
                              const QString &user);
    static QByteArray buildChatBody(const AiProvider &p, const QString &model,
                                    const QString &system, const QString &user);
    static QString parseChatReply(const AiProvider &p, const QByteArray &body);

    QVector<AiProvider> m_providerDefs;
    bool m_configured = false;
    bool m_busy = false;
    QString m_providerId;
    QString m_key;
    QString m_model;
    QStringList m_models;
    QString m_status;
    QString m_lastError;
    QVariantList m_messages;
    QThread *m_worker = nullptr;
};
