#!/bin/bash
# Instala o GCP-USB-TOOLS para este usuário, sem terminal e sem senha.
set -uo pipefail
dir="$(cd "$(dirname "$0")" && pwd)"
avisar() { command -v notify-send >/dev/null && notify-send -a "GCP-USB-TOOLS" -i "$dir/gcp-usb-tools.svg" "$1" "${2:-}"; echo "$1 ${2:-}"; }
falhar() { avisar "Não foi possível instalar o GCP-USB-TOOLS" "$1"; exit 1; }

[[ -x "$dir/gcp-usb-tools" ]] || chmod +x "$dir/gcp-usb-tools" 2>/dev/null || falhar "O programa não foi encontrado ao lado deste instalador."
faltando=$(ldd "$dir/gcp-usb-tools" 2>/dev/null | awk '/not found/{print $1}' | tr '\n' ' ')
[[ -z $faltando ]] || falhar "Bibliotecas ausentes: $faltando (instale o Qt 6: qt6-base qt6-declarative qt6-svg)."

prefixo="${XDG_DATA_HOME:-$HOME/.local/share}"
destino="$HOME/.local/opt/gcp-usb-tools"
mkdir -p "$destino" "$HOME/.local/bin" "$prefixo/applications" "$prefixo/icons/hicolor/scalable/apps" || falhar "Sem permissão para escrever na pasta pessoal."
# Copia para um nome temporário e troca de uma vez: uma versão aberta continua funcionando.
cp "$dir/gcp-usb-tools" "$destino/gcp-usb-tools.new" && mv -f "$destino/gcp-usb-tools.new" "$destino/gcp-usb-tools" || falhar "Não foi possível copiar o programa."
cp -r "$dir/data" "$destino/" 2>/dev/null
cp "$dir/desinstalar.sh" "$destino/" && chmod +x "$destino/desinstalar.sh"
ln -sfn "$destino/gcp-usb-tools" "$HOME/.local/bin/gcp-usb-tools"
cp "$dir/gcp-usb-tools.svg" "$prefixo/icons/hicolor/scalable/apps/gcp-usb-tools.svg"
sed "s|^Exec=gcp-usb-tools|Exec=$destino/gcp-usb-tools|" "$dir/gcp-usb-tools.desktop" > "$prefixo/applications/gcp-usb-tools.desktop"
# Right-click actions on ISO/IMG files in the file manager.
if [[ -f "$dir/gcp-usb-tools-servicemenu.desktop" ]]; then
  mkdir -p "$prefixo/kio/servicemenus"
  sed "s|^Exec=gcp-usb-tools|Exec=$destino/gcp-usb-tools|" "$dir/gcp-usb-tools-servicemenu.desktop" > "$prefixo/kio/servicemenus/gcp-usb-tools.desktop"
fi
command -v update-desktop-database >/dev/null && update-desktop-database -q "$prefixo/applications" 2>/dev/null
command -v gtk-update-icon-cache >/dev/null && gtk-update-icon-cache -q -t "$prefixo/icons/hicolor" 2>/dev/null

# O atualizador interno do app chama este script com GCP_INSTALL_QUIET=1: ele só
# troca os arquivos, sem avisar nem abrir uma segunda janela (o app cuida disso).
if [[ -z "${GCP_INSTALL_QUIET:-}" ]]; then
  avisar "GCP-USB-TOOLS instalado" "Ele já está nos seus apps (Super + Espaço). Abrindo agora…"
  setsid "$destino/gcp-usb-tools" >/dev/null 2>&1 < /dev/null &
fi
exit 0
