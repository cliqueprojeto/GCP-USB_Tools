<div align="center">

# GCP-USB-TOOLS

**Um canivete suíço para pendrives, cartões e discos — simples, em português e com visual do seu desktop.**

[![Licença: GPL v3](https://img.shields.io/badge/Licença-GPLv3-blue.svg)](LICENSE)
[![Versão](https://img.shields.io/badge/vers%C3%A3o-1.3.2-green.svg)](../../releases/latest)
[![Plataformas](https://img.shields.io/badge/plataformas-Linux%20%7C%20macOS%20%7C%20Windows-blue.svg)](#instalação)

![Gravar imagem](docs/screenshots/01-gravar.png)

</div>

---

## O que ele faz

Gravar uma ISO, formatar um cartão, clonar um disco, fazer backup, reparar um pendrive que parou de montar — e até preparar a instalação do macOS num PC (Hackintosh). O aplicativo filtra o disco do sistema na seleção do destino. Confira a unidade escolhida antes de gravar.

## Novidades da versão 1.3.2

- **EFI e Kexts** — Corrigimos a largura do ícone de partição e da numeração dos kexts. Os controles de montagem e de abertura voltam a ficar visíveis. O backup e a restauração continuam disponíveis ao abrir a EFI do OpenCore.
- **Gravar imagem** — Escolha Linux, Windows ou macOS. O catálogo inclui Ubuntu, Debian, Linux Mint, BigLinux, Manjaro, Arch Linux, Omarchy, Zorin OS, Fedora, Deepin, elementary OS, openSUSE e Pop!_OS, além de Windows 10 e 11 e versões do macOS como Tahoe e Sequoia.
- **Versões e downloads** — O aplicativo consulta as versões disponíveis para sistemas com fonte integrada. Use **Site oficial** para obter o instalador. Após o download, atualize a lista e confira o nome do arquivo local antes de gravar. Para criar o instalador completo do macOS, use um Mac com o instalador em Aplicativos.
- **Hardware** — Abra **Sistema → Hardware → Analisar hardware** para consultar sistema, firmware, CPU, memória, vídeo, áudio, armazenamento, periféricos, rede, energia e drivers. A cobertura depende do equipamento, dos drivers e das permissões. A leitura é local, com sensores disponíveis no Linux.
- **Relatórios** — Exporte todas as categorias da leitura em **PDF, HTM, TXT ou MD**. Revise nomes, números de série e endereços de rede antes de compartilhar.

[Notas e código-fonte da versão 1.3.2](https://github.com/cliqueprojeto/GCP-USB_Tools/releases/tag/v1.3.2)

### Como preparar a mídia

1. Em **Gravar imagem**, selecione o dispositivo, a família e a distribuição ou versão. A lista de sistemas funciona mesmo sem arquivos locais.
2. Use o botão de atualização para consultar a versão e procurar arquivos. **Site oficial** abre o navegador. Após baixar, atualize a lista de instaladores locais ou use **Escolher**.
3. Confira a imagem e a unidade de destino. O catálogo não inicia gravações automaticamente. **Gravar apaga o dispositivo selecionado.**

### Como conferir o hardware

Em **Sistema → Hardware**, clique em **Analisar hardware**. Use a lista de categorias para navegar na leitura. Ao exportar, o relatório inclui todas as categorias, inclusive as que estão fora da tela. A página HTM tem índice, o PDF usa páginas A4 e os formatos TXT e MD permitem comparar leituras.

O aplicativo usa o Relatório do Sistema no macOS, consultas CIM no Windows e dados do kernel e ferramentas locais no Linux. A leitura mostra o estado no momento da análise. Sensores e dados protegidos podem estar indisponíveis.

![Partições EFI e ações do OpenCore em uma sessão de teste](docs/screenshots/06-efi.png)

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

Escolha o instalador da **[versão 1.3.2](https://github.com/cliqueprojeto/GCP-USB_Tools/releases/tag/v1.3.2)** para o seu computador.

- **[Mac Intel](https://github.com/cliqueprojeto/GCP-USB_Tools/releases/download/v1.3.2/GCP-USB-TOOLS-macOS-x86_64.dmg)** — abra o DMG x86_64 e arraste o aplicativo para Aplicativos.
- **[Mac com chip Apple](https://github.com/cliqueprojeto/GCP-USB_Tools/releases/download/v1.3.2/GCP-USB-TOOLS-macOS-arm64.dmg)** — use o DMG arm64 universal e arraste o aplicativo para Aplicativos. A versão 1.3.2 foi testada em Mac Intel e teve as duas arquiteturas verificadas. Ainda falta executar a versão final em Apple Silicon. Os dois pacotes para Mac usam assinatura local de desenvolvimento e não têm notarização da Apple.
- **[Windows x64](https://github.com/cliqueprojeto/GCP-USB_Tools/releases/download/v1.3.2/GCP-USB-TOOLS-Windows-x64-Setup.exe)** — abra o instalador Setup.exe e siga o assistente. A instalação vale para o usuário atual.

O instalador Windows ainda não tem assinatura comercial. O sistema solicita autorização administrativa nas operações de disco. Os testes usaram discos virtuais. Ainda falta validar a gravação e o boot em mídia física. Teste primeiro com discos descartáveis.

### Linux

Para **Linux x86_64 com Qt 6.8 ou superior**, baixe o pacote da sua distribuição e execute o comando na pasta do download.

| Sistema | Instalação |
|---|---|
| [Debian 13 · DEB](https://github.com/cliqueprojeto/GCP-USB_Tools/releases/download/v1.3.2/gcp-usb-tools_1.3.2-1_amd64.deb) | `sudo apt install ./gcp-usb-tools_1.3.2-1_amd64.deb` |
| [Fedora · RPM](https://github.com/cliqueprojeto/GCP-USB_Tools/releases/download/v1.3.2/gcp-usb-tools-1.3.2-1.x86_64.rpm) | `sudo dnf install ./gcp-usb-tools-1.3.2-1.x86_64.rpm` |

Os pacotes não têm assinatura digital. Confira a integridade com [SHA256SUMS](https://github.com/cliqueprojeto/GCP-USB_Tools/releases/download/v1.3.2/SHA256SUMS). Para atualizar uma instalação DEB ou RPM, baixe o novo pacote e repita o comando com o novo nome de arquivo. O atualizador integrado do Linux instala o arquivo tar.gz na conta do usuário. Evite misturar os dois métodos.

Para remover o pacote, use `sudo apt remove gcp-usb-tools` ou `sudo dnf remove gcp-usb-tools`.

#### Instalação por usuário com Qt 6.8+, Qt Quick, SVG, udisks2 e polkit

1. Baixe a [versão 1.3.2 para Linux x86_64](https://github.com/cliqueprojeto/GCP-USB_Tools/releases/download/v1.3.2/gcp-usb-tools-1.3.2-linux-x86_64.tar.gz).
2. Extraia e rode o instalador:
   ```bash
   tar -xf gcp-usb-tools-*-linux-x86_64.tar.gz
   cd gcp-usb-tools-*-linux-x86_64
   ./instalar.sh
   ```
3. Abra o **GCP-USB-TOOLS** pelo menu de aplicativos.

Para remover: `./desinstalar.sh` (ou o atalho de desinstalação no menu).

## Atualizações

Ao abrir, o aplicativo consulta a versão estável do GitHub. Você também pode clicar em **Verificar atualizações**. Quando há uma versão nova para o sistema, o aplicativo oferece o download, confere a integridade do pacote e instala a atualização. Na instalação Linux por usuário, clique em **Reiniciar agora** ao terminar. Para DEB e RPM, siga os comandos de instalação do pacote atualizado. No Windows e no macOS, o aplicativo reinicia após a atualização.

Nas versões com atualizador integrado, use **Verificar atualizações** para instalar a 1.3.2.

![Aviso de atualização](docs/screenshots/05-atualizacao.png)

## Privacidade e segurança

- O inventário de hardware é local. Para consultar versões, o catálogo usa endoflife.date, Arch Linux e a API do GitHub. Os links de download estão definidos no aplicativo.
- A seleção de destino exclui o disco identificado como disco do sistema.
- O sistema solicita autorização para operações privilegiadas de escrita no disco.
- A montagem de imagens usa o modo somente leitura. O editor de EFI guarda uma cópia de config.plist antes de gravar mudanças.
- A edição Linux **segue o tema e o idioma do seu desktop**, claro ou escuro, automaticamente.

## Plataformas

| Sistema | Situação |
|---|---|
| 🐧 **Linux (x86_64)** | ✅ Suportado |
| Windows x64 | 1.3.2 |
| macOS Intel e Apple Silicon | 1.3.2 |

## Licença

Distribuído sob a **[GNU General Public License v3.0](LICENSE)** — a mesma licença dos demais aplicativos da série.

## Autor

**Bruno Albertini** · [Gestão Cultural Pro](https://www.gestaoculturalpro.com.br)

Gostou? Você pode [apoiar o projeto](https://donate.stripe.com/fZu4gzeBSfhbd7451F6Ri00). 💛

---

<div align="center">
<sub>Feito com cuidado para quem quer ferramenta de verdade, sem complicação.</sub>
</div>
