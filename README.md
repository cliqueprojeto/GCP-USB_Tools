<div align="center">

# GCP-USB-TOOLS

**Um canivete suíço para pendrives, cartões e discos — simples, em português e com visual do seu desktop.**

[![Licença: GPL v3](https://img.shields.io/badge/Licença-GPLv3-blue.svg)](LICENSE)
[![Versão](https://img.shields.io/badge/vers%C3%A3o-1.0.1-green.svg)](../../releases/latest)
[![Plataformas](https://img.shields.io/badge/plataformas-Linux%20%7C%20macOS%20%7C%20Windows-blue.svg)](#instalação)

![Gravar imagem](docs/screenshots/01-gravar.png)

</div>

---

## O que ele faz

Gravar uma ISO, formatar um cartão, clonar um disco, fazer backup, reparar um pendrive que parou de montar — e até preparar a instalação do macOS num PC (Hackintosh). Tudo numa janela só, guiada pelo teclado, sem linha de comando e sem susto: **o disco do sistema em uso nunca aparece** na lista, então você não apaga o lugar errado.

## Prévia 1.1.0 para macOS e Windows

Selecione um disco externo para gravar uma imagem bruta, formatar em exFAT ou FAT32 com GPT, fazer backup ou recuperar dados. Para clonar, selecione **primeiro o destino**, clique em **Clonar para cá** e escolha a origem. Confira o modelo, a capacidade e o identificador antes de confirmar. Gravação, formatação e clonagem apagam dados no destino.

- **Gravar imagem** copia setores de IMG, RAW, BIN, DD ou ISO. A imagem precisa ser inicializável por cópia direta para dar boot. Descompacte a imagem antes de gravar. O aplicativo relê o destino para comparar o SHA-256.
- **Backup** salva um novo arquivo IMG em outra unidade. **Recuperar imagem** tenta ler novamente blocos com falhas, preenche trechos irrecuperáveis com zeros e registra posição e tamanho em bytes em um CSV. Arquivos com extensão `.partial` indicam uma cópia incompleta.
- **Montar EFI** procura a partição EFI do disco externo. Em **OpenCore e kexts**, abra a pasta EFI para conferir referências, organizar kexts, editar boot-args ou restaurar uma cópia do config.plist.
- **Criar EFI Intel** baixa OpenCore e prepara uma EFI em uma pasta vazia, conforme o perfil do PC Intel escolhido. Confira GPU, áudio, rede e portas USB do computador de destino antes de iniciar. **Diagnóstico de hardware** consulta os componentes da máquina atual.

## Funcionalidades da edição Linux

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

### macOS e Windows

Os instaladores de desenvolvimento estão nos artefatos das execuções concluídas do [GitHub Actions](../../actions). Extraia o ZIP da sua plataforma.

- **Mac Intel** — abra o DMG x86_64 e arraste o aplicativo para Aplicativos.
- **Mac com chip Apple** — use o DMG arm64. Os dois pacotes para Mac usam assinatura local de desenvolvimento e ainda dependem de notarização para distribuição pública.
- **Windows x64** — abra o instalador Setup.exe e siga o assistente. A instalação vale para o usuário atual.

O sistema solicita autorização administrativa nas operações de disco. As edições de desenvolvimento precisam de validação em mídia física. Use discos descartáveis para testar.

### Linux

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

**O aplicativo consulta a última versão estável ao abrir.** Ao abrir, ele verifica se há uma versão nova e, se houver, mostra um aviso no topo: um clique em **"Atualizar agora"** baixa, confere a integridade (SHA‑256) e instala por cima — **sem desinstalar e sem terminal**. Depois é só **"Reiniciar agora"**. No Windows e macOS, a opção de atualizar e reiniciar aparece quando há um instalador mais recente para a plataforma. Você também pode checar quando quiser em **"Verificar atualizações"**, ao lado da versão.

As versões também ficam disponíveis em **[Releases](../../releases/latest)** para instalação manual.

![Aviso de atualização](docs/screenshots/05-atualizacao.png)

## Privacidade e segurança

- O **disco do sistema em uso nunca é mostrado** — impossível apagar por engano.
- Operações de escrita no disco pedem autorização do sistema; nada roda escondido como administrador.
- Seus **originais nunca são alterados**: imagens e arquivos são apenas lidos.
- A edição Linux **segue o tema e o idioma do seu desktop**, claro ou escuro, automaticamente.

## Plataformas

| Sistema | Situação |
|---|---|
| 🐧 **Linux (x86_64)** | ✅ Suportado |
| Windows x64 | Prévia 1.1.0 |
| macOS Intel e Apple Silicon | Prévia 1.1.0 |

## Licença

Distribuído sob a **[GNU General Public License v3.0](LICENSE)** — a mesma licença dos demais aplicativos da série.

## Autor

**Bruno Albertini** · [Gestão Cultural Pro](https://www.gestaoculturalpro.com.br)

Gostou? Você pode [apoiar o projeto](https://donate.stripe.com/fZu4gzeBSfhbd7451F6Ri00). 💛

---

<div align="center">
<sub>Feito com cuidado para quem quer ferramenta de verdade, sem complicação.</sub>
</div>
