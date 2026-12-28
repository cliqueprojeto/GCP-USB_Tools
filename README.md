<div align="center">

# GCP-USB-TOOLS

**Um canivete suíço para pendrives, cartões e discos — simples, em português e com visual do seu desktop.**

[![Licença: GPL v3](https://img.shields.io/badge/Licença-GPLv3-blue.svg)](LICENSE)
[![Versão](https://img.shields.io/badge/vers%C3%A3o-1.2.0-green.svg)](../../releases/latest)
[![Plataformas](https://img.shields.io/badge/plataformas-Linux%20%7C%20macOS%20%7C%20Windows-blue.svg)](#instalação)

![Gravar imagem](docs/screenshots/01-gravar.png)

</div>

---

## O que ele faz

Gravar uma ISO, formatar um cartão, clonar um disco, fazer backup, reparar um pendrive que parou de montar — e até preparar a instalação do macOS num PC (Hackintosh). O aplicativo filtra o disco do sistema na seleção do destino. Confira a unidade escolhida antes de gravar.

## 1.3.1 em teste

- **Windows, Linux e macOS** · A seleção de imagens Linux e Windows em Downloads, o backup completo da EFI do OpenCore e a restauração com verificação estão disponíveis nos três sistemas. A ferramenta createinstallmedia da Apple exige macOS.
- **Windows** · Formatação USB em GPT ou MBR com rótulo personalizado, FAT32 (até 32 GiB), exFAT ou NTFS. A montagem utiliza o número exato da partição EFI. A desmontagem externa remove a letra de unidade. O Windows pode restringir o acesso à EFI do sistema mesmo após a montagem.
- **Linux** · A montagem usa udisksctl com saída independente do idioma do desktop. A formatação verifica as ferramentas de particionamento antes de alterar o disco. São necessários UDisks2, polkit, sfdisk, wipefs e o utilitário mkfs do formato escolhido. É preciso ter acesso de leitura para salvar o backup e de escrita para restaurá-lo.

- **Formatar no Mac** · O aplicativo confere a identidade do disco na sessão do usuário, protege o disco de inicialização e solicita uma única formatação ao diskutil. A verificação ignora os detalhes de outros discos externos.
- **EFI e Kexts** · O atalho do OpenCore prioriza a EFI do sistema. No Mac, a autorização abrange só a montagem ou desmontagem da partição EFI identificada. O Finder abre a pasta sem esperar uma nova busca por todos os discos.
- **Fazer backup da EFI** · Abra a EFI do OpenCore. Escolha uma pasta em outra unidade e guarde a pasta Backup-EFI inteira, incluindo SHA256.json. Ela pode conter identificadores privados do computador.
- **Restaurar EFI** · Abra a EFI de destino e selecione uma pasta Backup-EFI confiável do mesmo computador. Confirme os caminhos. A restauração verifica os arquivos e requer OC/config.plist e OC/OpenCore.efi. A pasta anterior fica ao lado da nova, com nome EFI-anterior e data. Mantenha espaço livre para as duas cópias e uma mídia de recuperação. Não interrompa a operação.

## 1.3.0 em teste

- **Mac** · Em **Formatar**, escolha GPT ou MBR, FAT32 ou exFAT e um nome de até 11 caracteres sem acentos. Se a unidade estiver ocupada, feche os arquivos e tente novamente.
- **EFI** · No Mac, escolha a partição do sistema ou do pendrive em **EFI e Kexts**. **Montar e abrir** abre a pasta no Finder e carrega o OpenCore quando há uma configuração válida. Alguns Macs não têm EFI acessível.
- **Pendrive inicializável** · No Mac e no Windows, escolha uma imagem local em Downloads. Use uma ISO híbrida de Linux ou uma ISO de instalação do Windows. Para arquivos WIM acima de 4 GB no Mac, instale o wimlib antes de começar.
- **Instalador da Apple** · No Mac, obtenha o instalador completo em Aplicativos. Em **Gravar imagem**, escolha macOS e a versão instalada. Use um pendrive de pelo menos 32 GB. O aplicativo verifica a assinatura e chama o createinstallmedia. A página OpenCore continua separada.
- **Telas menores** · Menu compacto, margens adaptáveis e rolagem até os botões finais nas três plataformas.

**A gravação apaga o destino.** Confira o modelo e a capacidade e mantenha uma cópia dos seus arquivos. A versão pública continua sendo a 1.2.0 até a conclusão dos testes.

## 1.2.0 para macOS e Windows

Novidades desta versão:

- **Montar a EFI do disco interno do sistema**, além da do pendrive, direto na página **EFI e Kexts** — para adicionar um kext à instalação em uso. É uma ação só de montagem: nunca apaga nem reparticiona o disco de boot.
- **Pendrive do Windows estilo Rufus**: ao gravar uma ISO do Windows, ative o modo Windows para **remover as exigências de TPM 2.0, Secure Boot, 4 GB de RAM e processador**, permitir conta local sem Microsoft, responder às perguntas de privacidade com "não", desligar o BitLocker e escolher aplicativos para instalar no primeiro login. A `install.wim` acima de 4 GB é dividida automaticamente para caber em FAT32.
- **Baixar o macOS da Apple** (sem Apple ID) e montar um instalador **offline** no pendrive OpenCore.
- **Assistente de IA** com vários provedores (Anthropic, OpenAI, Gemini, Mistral, Groq, DeepSeek, xAI, OpenRouter, Ollama ou endpoint próprio): teste a chave, salve e use para dúvidas de Hackintosh, kexts, config.plist e erros. A chave fica guardada apenas no seu computador.
- **Formatação e cancelamento confiáveis**: a formatação desmonta o volume à força antes de apagar e tem limite de tempo, então não trava; **Cancelar** interrompe a autorização e libera a interface na hora.

Confira o modelo, a capacidade e o identificador antes de confirmar. Gravação, formatação e clonagem apagam dados no destino. As operações de disco pedem autorização de administrador do próprio sistema.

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

Escolha o instalador da **[versão 1.2.0](https://github.com/cliqueprojeto/GCP-USB_Tools/releases/tag/v1.2.0)** para o seu computador.

- **[Mac Intel](https://github.com/cliqueprojeto/GCP-USB_Tools/releases/download/v1.2.0/GCP-USB-TOOLS-macOS-x86_64.dmg)** — abra o DMG x86_64 e arraste o aplicativo para Aplicativos.
- **[Mac com chip Apple](https://github.com/cliqueprojeto/GCP-USB_Tools/releases/download/v1.2.0/GCP-USB-TOOLS-macOS-arm64.dmg)** — use o DMG arm64 universal e arraste o aplicativo para Aplicativos. A versão 1.2.0 é compilada e testada para Mac Intel (x86_64) e Apple Silicon (arm64) na integração contínua. O build Intel é verificado em máquina real; a execução final em Apple Silicon ainda está em validação. Os dois pacotes para Mac usam assinatura local de desenvolvimento e ainda dependem de notarização para distribuição pública.
- **[Windows x64](https://github.com/cliqueprojeto/GCP-USB_Tools/releases/download/v1.2.0/GCP-USB-TOOLS-Windows-x64-Setup.exe)** — abra o instalador Setup.exe e siga o assistente. A instalação vale para o usuário atual.

O instalador Windows ainda não tem assinatura comercial. O sistema solicita autorização administrativa nas operações de disco. Os testes usaram discos virtuais. Ainda falta validar a gravação e o boot em mídia física. Teste primeiro com discos descartáveis.

### Linux

> Requisitos: um Linux recente com **Qt 6.8 com Qt Quick e SVG**, **udisks2** e **polkit** (presentes na maioria das distribuições).

1. Baixe a [versão 1.2.0 para Linux x86_64](https://github.com/cliqueprojeto/GCP-USB_Tools/releases/download/v1.2.0/gcp-usb-tools-1.2.0-linux-x86_64.tar.gz).
2. Extraia e rode o instalador:
   ```bash
   tar -xf gcp-usb-tools-*-linux-x86_64.tar.gz
   cd gcp-usb-tools-*-linux-x86_64
   ./instalar.sh
   ```
3. Abra o **GCP-USB-TOOLS** pelo menu de aplicativos.

Para remover: `./desinstalar.sh` (ou o atalho de desinstalação no menu).

## Atualizações

Ao abrir, o aplicativo consulta a versão estável do GitHub. Você também pode clicar em **Verificar atualizações**. Quando há uma versão nova para o sistema, o aplicativo oferece o download, confere a integridade do pacote e instala a atualização. No Linux, clique em **Reiniciar agora** ao terminar. No Windows e no macOS, o aplicativo reinicia após a atualização.

Quem já tem uma versão instalada (Linux, macOS ou Windows) pode atualizar para a 1.2.0 pelo próprio aplicativo, sem desinstalar a anterior.

![Aviso de atualização](docs/screenshots/05-atualizacao.png)

## Privacidade e segurança

- A seleção de destino exclui o disco identificado como disco do sistema.
- Operações de escrita no disco pedem autorização do sistema; nada roda escondido como administrador.
- A montagem de imagens usa o modo somente leitura. O editor de EFI guarda uma cópia de config.plist antes de gravar mudanças.
- A edição Linux **segue o tema e o idioma do seu desktop**, claro ou escuro, automaticamente.

## Plataformas

| Sistema | Situação |
|---|---|
| 🐧 **Linux (x86_64)** | ✅ Suportado |
| Windows x64 | 1.2.0 |
| macOS Intel e Apple Silicon | 1.2.0 |

## Licença

Distribuído sob a **[GNU General Public License v3.0](LICENSE)** — a mesma licença dos demais aplicativos da série.

## Autor

**Bruno Albertini** · [Gestão Cultural Pro](https://www.gestaoculturalpro.com.br)

Gostou? Você pode [apoiar o projeto](https://donate.stripe.com/fZu4gzeBSfhbd7451F6Ri00). 💛

---

<div align="center">
<sub>Feito com cuidado para quem quer ferramenta de verdade, sem complicação.</sub>
</div>
