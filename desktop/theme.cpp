#include "theme.h"

#include <cmath>

#ifdef Q_OS_WIN
#include <QSettings>
#endif

// Implemented in theme_mac.mm on macOS.
#ifdef Q_OS_MACOS
bool desktopThemeIsLight();
bool desktopThemeAccent(QColor *out);
#endif

namespace {

double luminance(const QColor &c) {
    auto linear = [](double v) { return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
    return .2126 * linear(c.redF()) + .7152 * linear(c.greenF()) + .0722 * linear(c.blueF());
}

#ifdef Q_OS_WIN
// Windows personalisation: AppsUseLightTheme, and the user's accent colour
// (ABGR DWORD under DWM). QSettings reads the per-user registry hives.
bool windowsIsLight() {
    QSettings s("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                QSettings::NativeFormat);
    const QVariant value = s.value("AppsUseLightTheme");
    return value.isValid() ? value.toInt() != 0 : true;
}

bool windowsAccent(QColor *out) {
    QSettings s("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\DWM", QSettings::NativeFormat);
    const QVariant value = s.value("AccentColor");  // 0xAABBGGRR
    if (!value.isValid())
        return false;
    const quint32 abgr = value.toUInt();
    *out = QColor(int(abgr & 0xFF), int((abgr >> 8) & 0xFF), int((abgr >> 16) & 0xFF));
    return true;
}
#endif

} // namespace

DesktopTheme::DesktopTheme(QObject *parent) : QObject(parent) {
    rebuild();
    // No reliable change signal across both systems from Qt alone, so poll
    // gently; a theme switch is rare and this is cheap.
    m_poll.setInterval(2000);
    connect(&m_poll, &QTimer::timeout, this, &DesktopTheme::refresh);
    m_poll.start();
}

void DesktopTheme::refresh() {
    const bool light = m_light;
    const QColor accent = m_accent;
    rebuild();
    if (light != m_light || accent != m_accent)
        emit changed();
}

void DesktopTheme::rebuild() {
    // System light/dark.
#if defined(Q_OS_MACOS)
    m_light = desktopThemeIsLight();
#elif defined(Q_OS_WIN)
    m_light = windowsIsLight();
#else
    m_light = false;
#endif

    // System accent, with a warm fallback that matches the Linux default.
    QColor accent(QStringLiteral("#FFD60A"));
#if defined(Q_OS_MACOS)
    desktopThemeAccent(&accent);
#elif defined(Q_OS_WIN)
    windowsAccent(&accent);
#endif
    m_accent = accent;

    // A calm, premium palette in both modes, keyed the way the QML expects.
    QHash<QString, QColor> p;
    if (m_light) {
        p["background"] = QColor("#f5f5f7");
        p["dark_background"] = QColor("#ebebee");
        p["foreground"] = QColor("#1c1c1e");
        p["muted"] = QColor("#6e6e73");
        p["selection"] = QColor("#d9d9de");
        p["red"] = QColor("#d7263d");
        p["green"] = QColor("#1a7f37");
        p["yellow"] = QColor("#9a6700");
        p["orange"] = QColor("#bc4b00");
        p["blue"] = QColor("#0969da");
        p["magenta"] = QColor("#8250df");
        p["cyan"] = QColor("#0b7285");
    } else {
        p["background"] = QColor("#101014");
        p["dark_background"] = QColor("#17171c");
        p["foreground"] = QColor("#e6e6e9");
        p["muted"] = QColor("#8a8a93");
        p["selection"] = QColor("#2a2a31");
        p["red"] = QColor("#f7768e");
        p["green"] = QColor("#9ece6a");
        p["yellow"] = QColor("#e0af68");
        p["orange"] = QColor("#ff9e64");
        p["blue"] = QColor("#7aa2f7");
        p["magenta"] = QColor("#bb9af7");
        p["cyan"] = QColor("#7dcfff");
    }
    p["accent"] = m_accent;
    m_palette = p;
}

QColor DesktopTheme::color(const QString &key) const {
    if (const auto it = m_palette.constFind(key); it != m_palette.constEnd())
        return *it;
    return m_palette.value("foreground", QColor("#e6e6e9"));
}

QVariantMap DesktopTheme::colors() const {
    QVariantMap out;
    for (auto it = m_palette.begin(); it != m_palette.end(); ++it)
        out.insert(it.key(), it.value());
    return out;
}

QColor DesktopTheme::accentForeground() const {
    return luminance(accent()) > .179 ? QColor("black") : QColor("white");
}
