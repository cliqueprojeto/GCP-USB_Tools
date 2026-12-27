// macOS system appearance: whether the user is in Dark Mode and the accent
// colour they picked in System Settings. Objective-C++ so it reads AppKit.
// Compiled only on macOS (see macos/CMakeLists.txt).
#import <AppKit/AppKit.h>
#include <QColor>

bool desktopThemeIsLight() {
    if (@available(macOS 10.14, *)) {
        NSAppearanceName name = [[NSApp effectiveAppearance]
            bestMatchFromAppearancesWithNames:@[ NSAppearanceNameAqua, NSAppearanceNameDarkAqua ]];
        return ![name isEqualToString:NSAppearanceNameDarkAqua];
    }
    return true;
}

// The system accent (System Settings > Appearance). controlAccentColor follows
// it, including "Multicolour" (which resolves to the Apple blue).
bool desktopThemeAccent(QColor *out) {
    if (@available(macOS 10.14, *)) {
        NSColor *accent = [[NSColor controlAccentColor] colorUsingColorSpace:[NSColorSpace sRGBColorSpace]];
        if (accent) {
            *out = QColor::fromRgbF(accent.redComponent, accent.greenComponent, accent.blueComponent);
            return true;
        }
    }
    return false;
}
