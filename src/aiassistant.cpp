#include "aiassistant.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QThread>

#include <algorithm>

// ---- Provider table ---------------------------------------------------------
// Faithful to the GCP app-series pattern. Preferred-model lists are ranked
// best-first; the key test walks them until one answers, so a free/limited key
// settles on the best model it is actually allowed to use.
static QVector<AiProvider> makeProviders()
{
    QVector<AiProvider> v;

    auto add = [&](AiProvider p) { v.push_back(std::move(p)); };

    add({"anthropic", "Anthropic (Claude)", "https://api.anthropic.com",
         "/v1/messages", "/v1/models", {"sk-ant-"}, "x-api-key", "anthropic", true,
         {"claude-opus-4-8", "claude-sonnet-4-5", "claude-3-7-sonnet-latest",
          "claude-3-5-sonnet-latest", "claude-3-5-haiku-latest"}});

    add({"openai", "OpenAI (GPT)", "https://api.openai.com",
         "/v1/chat/completions", "/v1/models", {"sk-proj-", "sk-"}, "bearer", "openai", true,
         {"gpt-4o", "gpt-4o-mini", "gpt-4.1", "gpt-4.1-mini", "o4-mini", "gpt-3.5-turbo"}});

    add({"gemini", "Google Gemini", "https://generativelanguage.googleapis.com",
         "/v1beta/models", "/v1beta/models", {"AIza"}, "query-key", "gemini", true,
         {"gemini-2.5-pro", "gemini-2.5-flash", "gemini-2.0-flash",
          "gemini-1.5-pro", "gemini-1.5-flash"}});

    add({"mistral", "Mistral AI", "https://api.mistral.ai",
         "/v1/chat/completions", "/v1/models", {}, "bearer", "openai", true,
         {"mistral-large-latest", "mistral-small-latest", "open-mistral-nemo"}});

    add({"groq", "Groq", "https://api.groq.com/openai",
         "/v1/chat/completions", "/v1/models", {"gsk_"}, "bearer", "openai", true,
         {"llama-3.3-70b-versatile", "llama-3.1-8b-instant", "mixtral-8x7b-32768"}});

    add({"deepseek", "DeepSeek", "https://api.deepseek.com",
         "/chat/completions", "/models", {}, "bearer", "openai", true,
         {"deepseek-chat", "deepseek-reasoner"}});

    add({"xai", "xAI (Grok)", "https://api.x.ai",
         "/v1/chat/completions", "/v1/models", {"xai-"}, "bearer", "openai", true,
         {"grok-2-latest", "grok-beta"}});

    add({"openrouter", "OpenRouter", "https://openrouter.ai/api",
         "/v1/chat/completions", "/v1/models", {"sk-or-"}, "bearer", "openai", true,
         {"anthropic/claude-3.5-sonnet", "openai/gpt-4o",
          "google/gemini-2.0-flash-exp", "meta-llama/llama-3.3-70b-instruct"}});

    add({"ollama", "Ollama (local)", "http://127.0.0.1:11434",
         "/v1/chat/completions", "/api/tags", {}, "none", "openai", false,
         {"llama3.2", "llama3.1", "qwen2.5", "mistral"}});

    add({"custom", "Custom (OpenAI-compatible)", "",
         "/v1/chat/completions", "/v1/models", {}, "bearer", "openai", true, {}});

    return v;
}

AiAssistant::AiAssistant(QObject *parent)
    : QObject(parent), m_providerDefs(makeProviders())
{
    loadConfig();
}

AiAssistant::~AiAssistant()
{
    if (m_worker) {
        m_worker->quit();
        m_worker->wait(3000);
    }
}

const AiProvider *AiAssistant::providerById(const QString &id) const
{
    for (const auto &p : m_providerDefs)
        if (p.id == id)
            return &p;
    return nullptr;
}

QString AiAssistant::providerLabel() const
{
    const AiProvider *p = providerById(m_providerId);
    return p ? p->label : QString();
}

QVariantList AiAssistant::providers() const
{
    QVariantList out;
    for (const auto &p : m_providerDefs) {
        QVariantMap m;
        m["id"] = p.id;
        m["label"] = p.label;
        m["needsKey"] = p.needsKey;
        m["baseUrl"] = p.baseUrl;
        out.push_back(m);
    }
    return out;
}

QString AiAssistant::guessProvider(const QString &key) const
{
    const QString k = key.trimmed();
    if (k.isEmpty())
        return QString();
    // Most specific prefixes first (sk-ant-, sk-proj-, sk-or- before sk-).
    QVector<const AiProvider *> ordered;
    for (const auto &p : m_providerDefs)
        ordered.push_back(&p);
    std::sort(ordered.begin(), ordered.end(), [](const AiProvider *a, const AiProvider *b) {
        int la = 0, lb = 0;
        for (const auto &s : a->keyPrefixes) la = std::max(la, (int)s.size());
        for (const auto &s : b->keyPrefixes) lb = std::max(lb, (int)s.size());
        return la > lb;
    });
    for (const auto *p : ordered)
        for (const auto &pre : p->keyPrefixes)
            if (!pre.isEmpty() && k.startsWith(pre))
                return p->id;
    return QString();
}

QVector<QString> AiAssistant::rankModels(const QString &providerId, QStringList models) const
{
    const AiProvider *p = providerById(providerId);
    QVector<QString> ranked;
    if (!p)
        return ranked;
    // Preferred models that are actually present, in preferred order.
    for (const QString &pref : p->preferredModels)
        for (const QString &m : models)
            if (m == pref || m.endsWith("/" + pref))
                if (!ranked.contains(m))
                    ranked.push_back(m);
    // Then any remaining models (so an unlisted-but-valid key still has options).
    for (const QString &m : models)
        if (!ranked.contains(m))
            ranked.push_back(m);
    // If the provider gave no list, fall back to the preferred names directly.
    if (ranked.isEmpty())
        for (const QString &pref : p->preferredModels)
            ranked.push_back(pref);
    return ranked;
}

// ---- Config persistence -----------------------------------------------------
QString AiAssistant::configPath() const
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    if (dir.isEmpty())
        dir = QDir::homePath() + "/.config";
    QDir().mkpath(dir);
    return dir + "/ai.json";
}

bool AiAssistant::saveConfig()
{
    QJsonObject o;
    o["provider"] = m_providerId;
    o["model"] = m_model;
    // The key is stored obfuscated (XOR+base64), not plaintext. This is not
    // cryptographic secrecy — it only keeps the key from being read at a glance
    // in the config file; the OS user account is the real boundary.
    QByteArray raw = m_key.toUtf8();
    QByteArray mask = QCryptographicHash::hash("gcp-usb-tools/ai", QCryptographicHash::Sha256);
    for (int i = 0; i < raw.size(); ++i)
        raw[i] = raw[i] ^ mask[i % mask.size()];
    o["key"] = QString::fromLatin1(raw.toBase64());
    QFile f(configPath());
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
    f.close();
    return true;
}

void AiAssistant::loadConfig()
{
    QFile f(configPath());
    if (!f.open(QIODevice::ReadOnly))
        return;
    QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    f.close();
    m_providerId = o.value("provider").toString();
    m_model = o.value("model").toString();
    QByteArray raw = QByteArray::fromBase64(o.value("key").toString().toLatin1());
    QByteArray mask = QCryptographicHash::hash("gcp-usb-tools/ai", QCryptographicHash::Sha256);
    for (int i = 0; i < raw.size(); ++i)
        raw[i] = raw[i] ^ mask[i % mask.size()];
    m_key = QString::fromUtf8(raw);
    m_configured = !m_providerId.isEmpty() && (!m_model.isEmpty());
    const AiProvider *p = providerById(m_providerId);
    if (p && p->needsKey && m_key.isEmpty())
        m_configured = false;
    emit configChanged();
}

void AiAssistant::clearConfig()
{
    QFile::remove(configPath());
    m_providerId.clear();
    m_key.clear();
    m_model.clear();
    m_models.clear();
    m_configured = false;
    emit configChanged();
    emit modelsChanged();
    setStatus(tr("AI settings cleared."));
}

void AiAssistant::clearChat()
{
    m_messages.clear();
    emit messagesChanged();
}

// ---- Small state helpers ----------------------------------------------------
void AiAssistant::setBusy(bool b)
{
    if (m_busy == b)
        return;
    m_busy = b;
    emit busyChanged();
}

void AiAssistant::setStatus(const QString &s, const QString &err)
{
    m_status = s;
    m_lastError = err;
    emit statusChanged();
}

void AiAssistant::appendMessage(const QString &role, const QString &text)
{
    QVariantMap m;
    m["role"] = role;      // "user" | "assistant" | "error"
    m["text"] = text;
    m_messages.push_back(m);
    emit messagesChanged();
}

void AiAssistant::chooseModel(const QString &model)
{
    if (model.isEmpty() || m_model == model)
        return;
    m_model = model;
    saveConfig();
    emit configChanged();
}

// ---- Background job plumbing ------------------------------------------------
void AiAssistant::runJob(std::function<AiJobResult()> fn,
                         std::function<void(const AiJobResult &)> done)
{
    setBusy(true);
    // QThread::create lives in Qt Core, so this works on every platform without
    // QtConcurrent (which the Linux target does not link).
    QThread *t = QThread::create([fn, done, this]() {
        AiJobResult r = fn();
        // Hand the result back to the GUI thread.
        QMetaObject::invokeMethod(this, [this, done, r]() {
            setBusy(false);
            done(r);
        }, Qt::QueuedConnection);
    });
    m_worker = t;
    connect(t, &QThread::finished, t, &QObject::deleteLater);
    connect(t, &QThread::finished, this, [this, t]() {
        if (m_worker == t)
            m_worker = nullptr;
    });
    t->start();
}

// ---- Networking (curl) ------------------------------------------------------
AiJobResult AiAssistant::httpJson(const AiProvider &p, const QString &key,
                                  const QString &path, const QByteArray &body,
                                  const QString &method)
{
    AiJobResult r;
    QString url = p.baseUrl + path;

    QStringList args;
    args << "-sS" << "-X" << method;
    // Capture the HTTP status on its own line after the body.
    args << "-w" << "\n%{http_code}";
    args << "-A" << "gcp-usb-tools";
    args << "--max-time" << "60";
    args << "-H" << "Content-Type: application/json";

    if (p.authStyle == "bearer") {
        args << "-H" << ("Authorization: Bearer " + key);
    } else if (p.authStyle == "x-api-key") {
        args << "-H" << ("x-api-key: " + key);
        args << "-H" << "anthropic-version: 2023-06-01";
    } else if (p.authStyle == "x-goog") {
        args << "-H" << ("x-goog-api-key: " + key);
    } else if (p.authStyle == "query-key") {
        url += (url.contains('?') ? "&" : "?");
        url += "key=" + key;
    }
    if (p.id == "openrouter") {
        args << "-H" << "HTTP-Referer: https://github.com/cliqueprojeto/GCP-USB_Tools";
        args << "-H" << "X-Title: GCP-USB-Tools";
    }

    if (!body.isEmpty())
        args << "--data-binary" << "@-"; // read body from stdin (avoids argv limits)

    args << url;

    QProcess curl;
    curl.start("curl", args);
    if (!curl.waitForStarted(10000)) {
        r.error = QObject::tr("Could not start curl.");
        return r;
    }
    if (!body.isEmpty()) {
        curl.write(body);
        curl.closeWriteChannel();
    }
    if (!curl.waitForFinished(65000)) {
        curl.kill();
        r.error = QObject::tr("The request timed out.");
        return r;
    }
    QByteArray out = curl.readAllStandardOutput();
    // Split trailing status line.
    int nl = out.lastIndexOf('\n');
    QString status = (nl >= 0) ? QString::fromLatin1(out.mid(nl + 1)).trimmed() : QString();
    QByteArray payload = (nl >= 0) ? out.left(nl) : out;
    r.httpStatus = status.toInt();
    r.text = QString::fromUtf8(payload);

    if (r.httpStatus == 0) {
        r.error = QObject::tr("No response — check the network or the base URL.");
        return r;
    }
    if (r.httpStatus == 401 || r.httpStatus == 403) {
        r.error = QObject::tr("The key was rejected (HTTP %1).").arg(r.httpStatus);
        return r;
    }
    if (r.httpStatus == 429) {
        r.error = QObject::tr("Rate-limited or out of quota (HTTP 429).");
        return r;
    }
    if (r.httpStatus >= 400) {
        // Try to surface the provider's message.
        QString msg;
        QJsonObject eo = QJsonDocument::fromJson(payload).object();
        if (eo.contains("error")) {
            QJsonValue ev = eo.value("error");
            msg = ev.isObject() ? ev.toObject().value("message").toString() : ev.toString();
        }
        r.error = msg.isEmpty() ? QObject::tr("Request failed (HTTP %1).").arg(r.httpStatus)
                                : msg;
        return r;
    }
    r.ok = true;
    return r;
}

AiJobResult AiAssistant::doListModels(const AiProvider &p, const QString &key)
{
    AiJobResult r;
    if (p.modelsPath.isEmpty()) {
        r.ok = true;
        r.models = p.preferredModels;
        return r;
    }
    AiJobResult raw = httpJson(p, key, p.modelsPath, {}, "GET");
    if (!raw.ok) {
        // Even if listing failed, we can still try preferred models directly.
        r = raw;
        r.models = p.preferredModels;
        return r;
    }
    QJsonDocument doc = QJsonDocument::fromJson(raw.text.toUtf8());
    QStringList ids;
    if (p.shape == "gemini") {
        for (const QJsonValue &v : doc.object().value("models").toArray()) {
            QJsonObject mo = v.toObject();
            // Only models that support generateContent.
            bool gen = false;
            for (const QJsonValue &m : mo.value("supportedGenerationMethods").toArray())
                if (m.toString() == "generateContent") gen = true;
            QString name = mo.value("name").toString(); // "models/gemini-..."
            if (gen && !name.isEmpty())
                ids << name.section('/', -1);
        }
    } else if (p.id == "ollama") {
        for (const QJsonValue &v : doc.object().value("models").toArray())
            ids << v.toObject().value("name").toString();
    } else {
        // OpenAI/Anthropic shape: { data: [ { id }, ... ] }
        for (const QJsonValue &v : doc.object().value("data").toArray()) {
            QString id = v.toObject().value("id").toString();
            if (!id.isEmpty())
                ids << id;
        }
    }
    r.ok = true;
    r.models = ids.isEmpty() ? p.preferredModels : ids;
    return r;
}

QByteArray AiAssistant::buildChatBody(const AiProvider &p, const QString &model,
                                      const QString &system, const QString &user)
{
    QJsonObject body;
    if (p.shape == "anthropic") {
        body["model"] = model;
        body["max_tokens"] = 1024;
        if (!system.isEmpty())
            body["system"] = system;
        QJsonArray msgs;
        QJsonObject um;
        um["role"] = "user";
        um["content"] = user;
        msgs.append(um);
        body["messages"] = msgs;
    } else if (p.shape == "gemini") {
        QJsonArray contents;
        QJsonObject um;
        um["role"] = "user";
        QJsonArray parts;
        QJsonObject tp;
        tp["text"] = user;
        parts.append(tp);
        um["parts"] = parts;
        contents.append(um);
        body["contents"] = contents;
        if (!system.isEmpty()) {
            QJsonObject si;
            QJsonArray sp;
            QJsonObject st;
            st["text"] = system;
            sp.append(st);
            si["parts"] = sp;
            body["systemInstruction"] = si;
        }
    } else { // openai
        body["model"] = model;
        QJsonArray msgs;
        if (!system.isEmpty()) {
            QJsonObject sm;
            sm["role"] = "system";
            sm["content"] = system;
            msgs.append(sm);
        }
        QJsonObject um;
        um["role"] = "user";
        um["content"] = user;
        msgs.append(um);
        body["messages"] = msgs;
    }
    return QJsonDocument(body).toJson(QJsonDocument::Compact);
}

QString AiAssistant::parseChatReply(const AiProvider &p, const QByteArray &body)
{
    QJsonObject o = QJsonDocument::fromJson(body).object();
    if (p.shape == "anthropic") {
        QString out;
        for (const QJsonValue &v : o.value("content").toArray())
            if (v.toObject().value("type").toString() == "text")
                out += v.toObject().value("text").toString();
        return out;
    }
    if (p.shape == "gemini") {
        QJsonArray cand = o.value("candidates").toArray();
        if (cand.isEmpty())
            return QString();
        QString out;
        for (const QJsonValue &v : cand.first().toObject()
                 .value("content").toObject().value("parts").toArray())
            out += v.toObject().value("text").toString();
        return out;
    }
    // openai
    QJsonArray ch = o.value("choices").toArray();
    if (ch.isEmpty())
        return QString();
    return ch.first().toObject().value("message").toObject().value("content").toString();
}

AiJobResult AiAssistant::doChat(const AiProvider &p, const QString &key,
                                const QString &model, const QString &system,
                                const QString &user)
{
    QString path = p.chatPath;
    if (p.shape == "gemini") {
        // /v1beta/models/{model}:generateContent
        path = "/v1beta/models/" + model + ":generateContent";
    }
    QByteArray body = buildChatBody(p, model, system, user);
    AiJobResult r = httpJson(p, key, path, body, "POST");
    if (!r.ok)
        return r;
    QString reply = parseChatReply(p, r.text.toUtf8());
    if (reply.isEmpty()) {
        r.ok = false;
        r.error = QObject::tr("The model returned an empty reply.");
        return r;
    }
    r.text = reply;
    r.model = model;
    return r;
}

// ---- Public flows -----------------------------------------------------------
void AiAssistant::testKey(const QString &key, const QString &providerHint)
{
    const QString k = key.trimmed();
    QString pid = providerHint;
    if (pid.isEmpty())
        pid = guessProvider(k);
    const AiProvider *pp = providerById(pid);
    if (!pp) {
        // Unknown prefix: default to a custom OpenAI-compatible endpoint only if
        // the caller also set one; otherwise ask the user to pick.
        setStatus(QString(), tr("Could not tell which provider this key is for. "
                                "Pick the provider from the list."));
        emit keyTested(false, m_lastError);
        return;
    }
    if (pp->needsKey && k.isEmpty()) {
        setStatus(QString(), tr("This provider needs an API key."));
        emit keyTested(false, m_lastError);
        return;
    }

    AiProvider p = *pp; // copy for the worker thread
    setStatus(tr("Checking the key with %1…").arg(p.label));

    runJob(
        [this, p, k]() -> AiJobResult {
            // 1) list + rank models
            AiJobResult lm = doListModels(p, k);
            QStringList models = lm.models;
            QVector<QString> ranked = rankModels(p.id, models);
            if (ranked.isEmpty()) {
                AiJobResult r;
                r.error = QObject::tr("No usable models for this provider.");
                return r;
            }
            // 2) chat-test best → simplest until one answers
            AiJobResult last;
            for (const QString &m : ranked) {
                last = doChat(p, k, m, QString(),
                              QStringLiteral("ping"));
                if (last.ok) {
                    last.models = models.isEmpty() ? QStringList(ranked.begin(), ranked.end()) : models;
                    return last;
                }
                // 401/403 means the key itself is bad — stop early.
                if (last.httpStatus == 401 || last.httpStatus == 403)
                    break;
            }
            if (last.models.isEmpty())
                last.models = models.isEmpty() ? QStringList(ranked.begin(), ranked.end()) : models;
            return last;
        },
        [this, p, k](const AiJobResult &r) {
            if (r.ok) {
                m_providerId = p.id;
                m_key = k;
                m_model = r.model;
                m_models = r.models;
                m_configured = true;
                saveConfig();
                emit configChanged();
                emit modelsChanged();
                setStatus(tr("Key works. Using %1 on %2.").arg(r.model, p.label));
                emit keyTested(true, m_status);
            } else {
                setStatus(QString(), r.error.isEmpty()
                              ? tr("The key did not work.") : r.error);
                emit keyTested(false, m_lastError);
            }
        });
}

void AiAssistant::listModels()
{
    const AiProvider *pp = providerById(m_providerId);
    if (!pp) {
        setStatus(QString(), tr("Set up a provider first."));
        return;
    }
    AiProvider p = *pp;
    QString key = m_key;
    setStatus(tr("Loading models…"));
    runJob(
        [p, key]() { return doListModels(p, key); },
        [this, p](const AiJobResult &r) {
            if (r.ok || !r.models.isEmpty()) {
                QStringList ranked;
                for (const QString &m : rankModels(p.id, r.models))
                    ranked << m;
                m_models = ranked;
                emit modelsChanged();
                setStatus(tr("%1 models available.").arg(m_models.size()));
            } else {
                setStatus(QString(), r.error);
            }
        });
}

static QString presetSystemPrompt(const QString &preset)
{
    const QString base = QObject::tr(
        "You are the built-in assistant of GCP-USB-Tools, a cross-platform tool "
        "for bootable USB drives, disk imaging and Hackintosh (OpenCore). Be "
        "concise and practical. Give exact commands, file paths and config keys. "
        "Never invent kext names or config.plist keys you are unsure of.");
    if (preset == "hackintosh")
        return base + QObject::tr(" Focus: planning an OpenCore EFI for this hardware — "
            "SMBIOS choice, required kexts and load order, quirks, boot-args.");
    if (preset == "kext")
        return base + QObject::tr(" Focus: diagnosing kext problems — injection order, "
            "dependencies (Lilu first), conflicts, and what a kernel panic log points to.");
    if (preset == "plist")
        return base + QObject::tr(" Focus: OpenCore config.plist. When you give a change, "
            "name the exact path (e.g. Kernel > Quirks > ...) and the value and type.");
    if (preset == "bug")
        return base + QObject::tr(" Focus: debugging a boot or install failure. Ask for the "
            "stage it fails at and give the most likely cause first.");
    if (preset == "optimize")
        return base + QObject::tr(" Focus: optimizing a working Hackintosh — power "
            "management, sleep/wake, GPU acceleration, audio layout-id.");
    if (preset == "recover")
        return base + QObject::tr(" Focus: recovering an unbootable system or a broken EFI, "
            "step by step, least destructive option first.");
    return base;
}

void AiAssistant::sendPrompt(const QString &text, const QString &preset)
{
    const QString msg = text.trimmed();
    if (msg.isEmpty())
        return;
    const AiProvider *pp = providerById(m_providerId);
    if (!pp || m_model.isEmpty()) {
        appendMessage("error", tr("Set up an AI provider and key first (AI assistant settings)."));
        return;
    }
    appendMessage("user", msg);
    AiProvider p = *pp;
    QString key = m_key, model = m_model, system = presetSystemPrompt(preset);
    setStatus(tr("Thinking…"));
    runJob(
        [p, key, model, system, msg]() { return doChat(p, key, model, system, msg); },
        [this](const AiJobResult &r) {
            if (r.ok) {
                appendMessage("assistant", r.text);
                setStatus(tr("Ready."));
            } else {
                appendMessage("error", r.error.isEmpty() ? tr("The request failed.") : r.error);
                setStatus(QString(), r.error);
            }
        });
}
