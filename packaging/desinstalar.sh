#!/bin/bash
# Remove o GCP-USB-TOOLS instalado por instalar.sh.
prefixo="${XDG_DATA_HOME:-$HOME/.local/share}"
rm -f "$HOME/.local/bin/gcp-usb-tools" "$prefixo/applications/gcp-usb-tools.desktop" \
      "$prefixo/icons/hicolor/scalable/apps/gcp-usb-tools.svg" "$prefixo/kio/servicemenus/gcp-usb-tools.desktop"
rm -rf "$HOME/.local/opt/gcp-usb-tools"
command -v update-desktop-database >/dev/null && update-desktop-database -q "$prefixo/applications" 2>/dev/null
command -v notify-send >/dev/null && notify-send -a "GCP-USB-TOOLS" "GCP-USB-TOOLS removido"
