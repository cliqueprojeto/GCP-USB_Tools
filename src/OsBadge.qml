import QtQuick
import QtQuick.Controls

// A colored tile with initials for the system an image holds: recognisable
// at a glance without using anyone's trademarked logo.
Rectangle {
    id: badge
    property string os: "unknown"
    readonly property var look: ({
        windows: ["#0078D4", "Win"], ubuntu: ["#E95420", "Ub"], kubuntu: ["#0079C1", "Ku"],
        xubuntu: ["#2B8DCE", "Xu"], lubuntu: ["#0068C8", "Lu"], popos: ["#48B9C7", "Pop"],
        mint: ["#87CF3E", "Mt"], zorin: ["#15A6F0", "Zo"], elementary: ["#64BAFF", "eOS"],
        kali: ["#367BF0", "Ka"], debian: ["#A80030", "Deb"], fedora: ["#51A2DA", "Fe"],
        rhel: ["#CC0000", "EL"], opensuse: ["#73BA25", "Su"], manjaro: ["#35BF5C", "Mj"],
        endeavour: ["#7F3FBF", "En"], biglinux: ["#2D7DD2", "Big"], omarchy: ["#1E1E2E", "Om"],
        cachyos: ["#00CCFF", "Ca"], arch: ["#1793D1", "Ar"], nixos: ["#5277C3", "Nix"],
        tails: ["#56347C", "Ta"], proxmox: ["#E57000", "PVE"], truenas: ["#0095D5", "TN"],
        raspios: ["#C51A4A", "Pi"], freebsd: ["#AB2B28", "BSD"], clonezilla: ["#F5A623", "Cz"],
        gparted: ["#7A3E9D", "GP"], hirens: ["#2E7D32", "HBC"], memtest: ["#455A64", "Mem"],
        macos: ["#8E8E93", "Mac"], chromeos: ["#4285F4", "Cr"], linux: ["#333333", "Lx"],
        unknown: [Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.15), "?"]
    })
    readonly property var style: look[os] || look.unknown
    implicitWidth: 44
    implicitHeight: 44
    radius: Math.min(8, theme.radius)
    color: style[0]
    border.width: os === "omarchy" ? 1 : 0
    border.color: theme.accent

    Label {
        anchors.centerIn: parent
        text: badge.style[1]
        color: "white"
        font.bold: true
        font.pixelSize: text.length > 2 ? 12 : 15
    }
}
