<div align="center">

# GCP-USB-TOOLS

**Um canivete suíço para pendrives, cartões e discos — simples, em português e com visual do seu desktop.**

[![Licença: GPL v3](https://img.shields.io/badge/Licença-GPLv3-blue.svg)](LICENSE)
[![Versão](https://img.shields.io/badge/vers%C3%A3o-1.0.1-green.svg)](../../releases/latest)
[![Plataforma: Linux](https://img.shields.io/badge/plataforma-Linux-orange.svg)](#instalação)

![Gravar imagem](docs/screenshots/01-gravar.png)

</div>

---

## O que ele faz

Gravar uma ISO, formatar um cartão, clonar um disco, fazer backup, reparar um pendrive que parou de montar — e até preparar a instalação do macOS num PC (Hackintosh). Tudo numa janela só, guiada pelo teclado, sem linha de comando e sem susto: **o disco do sistema em uso nunca aparece** na lista, então você não apaga o lugar errado.

## Funcionalidades

| | Recurso | Para que serve |
|---|---|---|
| 💾 | **Gravar imagem** | Pendrives inicializáveis a partir de ISO, IMG, RAW ou compactadas (`.xz`, `.gz`, `.zst`, `.bz2`): Linux, Windows, utilitários, Raspberry Pi e mais. Confere o que gravou. |
| 🧹 | **Formatar** | Apaga o pendrive/cartão e cria uma partição no sistema de arquivos que você escolher. |
| 🍏 | **Pendrive macOS** | Pendrives instaladores **OpenCore** para Hackintosh. Baixa o macOS direto da Apple (sem Apple ID) e monta um instalador **offline**. |
| 🔩 | **EFI e Kexts** | Monta a partição EFI do OpenCore, adiciona/remove *kexts* e abre a EFI do disco interno em um toque. |
| ☁️ | **Backup** | Salva o disco inteiro — todas as partições — como um único `.img`, para restaurar depois exatamente como estava. |
| 📑 | **Clonar disco** | Copia um disco para outro, bloco a bloco. |
| 🗂️ | **Imagens** | Organiza suas ISOs e imagens de disco. Nada na imagem é alterado. |
| 🩹 | **Reparar e recuperar** | Verifica cada partição e conserta com segurança discos que pedem formatação, não montam ou mostram o tamanho errado. |
| 🔑 | **Senha** | Recupera a senha de arquivos bloqueados (PDF, Word, Excel, PowerPoint, LibreOffice, ZIP, RAR, 7‑Zip). O arquivo só é lido, nunca alterado. |
| 💻 | **Hackintosh** | Verifica se o computador roda macOS e do que ele precisa — um relatório de compatibilidade, sem alterar nada. |

<div align="center">

![EFI, Kexts e Hackintosh](docs/screenshots/02-hackintosh.png)
![Pendrive macOS](docs/screenshots/04-macos.png)

</div>

## Instalação

> **Plataforma:** aplicativo **nativo de Linux**. Ele usa os recursos de disco do sistema (udisks, polkit), então **não roda em Windows nem em macOS**.
> Requisitos: um Linux recente com **Qt 6**, **udisks2** e **polkit** (presentes na maioria das distribuições).

1. Baixe o pacote mais recente em **[Releases](../../releases/latest)**: `gcp-usb-tools-<versão>-linux-x86_64.tar.gz`.
2. Extraia e rode o instalador:
   ```bash
   tar -xf gcp-usb-tools-*-linux-x86_64.tar.gz
   cd gcp-usb-tools-*-linux-x86_64
   ./instalar.sh
   ```
3. Abra o **GCP-USB-TOOLS** pelo menu de aplicativos.

Para remover: `./desinstalar.sh` (ou o atalho de desinstalação no menu).

## Atualizações

**O aplicativo se atualiza sozinho.** Ao abrir, ele verifica se há uma versão nova e, se houver, mostra um aviso no topo: um clique em **"Atualizar agora"** baixa, confere a integridade (SHA‑256) e instala por cima — **sem desinstalar e sem terminal**. Depois é só **"Reiniciar agora"**. Você também pode checar quando quiser em **"Verificar atualizações"**, ao lado da versão.

As versões também ficam disponíveis em **[Releases](../../releases/latest)** para instalação manual.

![Aviso de atualização](docs/screenshots/05-atualizacao.png)

## Privacidade e segurança

- O **disco do sistema em uso nunca é mostrado** — impossível apagar por engano.
- Toda operação que mexe no disco pede autorização do sistema (polkit); nada roda escondido como administrador.
- Seus **originais nunca são alterados**: imagens e arquivos são apenas lidos.
- O app **segue o tema e o idioma do seu desktop**, claro ou escuro, automaticamente.

## Plataformas

| Sistema | Situação |
|---|---|
| 🐧 **Linux (x86_64)** | ✅ Suportado |
| 🪟 Windows | ❌ Não suportado (o núcleo depende de recursos exclusivos do Linux) |
| 🍏 macOS | ❌ Não suportado |

## Licença

Distribuído sob a **[GNU General Public License v3.0](LICENSE)** — a mesma licença dos demais aplicativos da série.

## Autor

**Bruno Albertini** · [Gestão Cultural Pro](https://www.gestaoculturalpro.com.br)

Gostou? Você pode [apoiar o projeto](https://donate.stripe.com/fZu4gzeBSfhbd7451F6Ri00). 💛

---

<div align="center">
<sub>Feito com cuidado para quem quer ferramenta de verdade, sem complicação.</sub>
</div>
