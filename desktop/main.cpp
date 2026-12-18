#include "operations.h"
#include "efi.h"
#include "efibuild.h"
#include "hackmatch.h"
#include <QTemporaryDir>
#include "updater.h"
#include <QTimer>
#include <QInputDialog>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QDialog>
#include <QCloseEvent>
#include "imageinfo.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGroupBox>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrentRun>

using namespace DesktopStorage;

struct Response {
    QString message;
    QList<Disk> disks;
    QString folder;
    QString hash;
};

#ifdef Q_OS_WIN
static const QString imageFilter = "Imagens (*.iso *.vhd *.vhdx *.img *.raw *.bin)";
#else
static const QString imageFilter = "Imagens (*.iso *.img *.raw *.dmg *.dd *.bin)";
#endif

int main(int argc, char **argv) {
    if (argc == 3 && QByteArray(argv[1]) == "--disk-job") {
        QCoreApplication helperApp(argc, argv);
        return helper(helperApp.arguments().at(2));
    }
    QApplication app(argc, argv);
    app.setApplicationName("GCP-USB-TOOLS");
    app.setApplicationVersion("1.1.0-rc.1");
    app.setOrganizationName("Gestão Cultural Pro");
    class Window : public QWidget {
    public:
        bool working = false;
        void closeEvent(QCloseEvent *event) override {
            if (working) {
                event->ignore();
                QMessageBox::information(this, "GCP-USB-TOOLS", "Aguarde a operação terminar.");
            }
        }
    } window;
    window.setWindowTitle("GCP-USB-TOOLS");
    window.resize(680, 480);
    auto *layout = new QVBoxLayout(&window);
    auto *devices = new QGroupBox("Discos externos");
    layout->addWidget(devices);
    auto *deviceLayout = new QVBoxLayout(devices);
    auto *list = new QListWidget;
    deviceLayout->addWidget(list);
    auto *actions = new QHBoxLayout;
    deviceLayout->addLayout(actions);
    auto *refresh = new QPushButton("Atualizar");
    auto *open = new QPushButton("Abrir volume");
    auto *remove = new QPushButton("Ejetar");
    actions->addWidget(refresh);
    actions->addStretch();
    actions->addWidget(open);
    actions->addWidget(remove);

    auto *diskButtons = new QHBoxLayout;
    deviceLayout->addLayout(diskButtons);
    auto *tools = new QGroupBox("Ferramentas");
    layout->addWidget(tools);
    auto *toolsLayout = new QHBoxLayout(tools);
    auto *efi = new QPushButton("OpenCore e kexts…");
    auto *hardware = new QPushButton("Diagnóstico de hardware");
    auto *buildEfi = new QPushButton("Criar EFI Intel…");
    toolsLayout->addWidget(buildEfi);
    toolsLayout->addWidget(efi);
    toolsLayout->addWidget(hardware);
    auto *check = new QPushButton("Verificar atualizações");
    toolsLayout->addWidget(check);
    auto *download = new QPushButton;
    download->hide();
    layout->addWidget(download);
    Updater updater(app.applicationVersion());
    auto *images = new QGroupBox("Imagens de disco");
    layout->addWidget(images);
    auto *imageLayout = new QVBoxLayout(images);
    auto *description = new QLabel("Escolha uma imagem de disco.");
    description->setWordWrap(true);
    description->setTextFormat(Qt::PlainText);
    imageLayout->addWidget(description);
    auto *buttons = new QHBoxLayout;
    imageLayout->addLayout(buttons);
    auto *choose = new QPushButton("Escolher…");
    choose->setShortcut(QKeySequence::Open);
    auto *hash = new QPushButton("Calcular SHA-256");
    auto *mount = new QPushButton("Montar somente para leitura");
    auto *unmount = new QPushButton("Desmontar");
    buttons->addWidget(choose);
    buttons->addStretch();
    buttons->addWidget(hash);
    buttons->addWidget(mount);
    buttons->addWidget(unmount);
    auto *status = new QLabel;
    status->setWordWrap(true);
    status->setTextFormat(Qt::PlainText);
    status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(status);
    auto *copy = new QPushButton("Copiar SHA-256");
    layout->addWidget(copy, 0, Qt::AlignRight);
    copy->hide();

    QList<Disk> disks;
    QString path;
    QFutureWatcher<Response> watcher;
    auto updateButtons = [&] {
        const int row = list->currentRow();
        for (int i = 0; i < diskButtons->count(); ++i)
            diskButtons->itemAt(i)->widget()->setEnabled(row >= 0);
        remove->setEnabled(row >= 0);
        open->setEnabled(row >= 0 && !disks.at(row).volumes.isEmpty());
        hash->setEnabled(!path.isEmpty());
        bool supported = !path.isEmpty();
#ifdef Q_OS_WIN
        const QString suffix = QFileInfo(path).suffix().toLower();
        supported = suffix == "iso" || suffix == "vhd" || suffix == "vhdx";
#endif
        mount->setEnabled(supported);
        unmount->setEnabled(supported);
    };
    QObject::connect(list, &QListWidget::currentRowChanged, &window, updateButtons);
    bool reloadDisks = false;
    auto start = [&](QString message, std::function<Response()> task, bool reload = false, bool protect = true) {
        window.working = protect;
        tools->setEnabled(false);
        download->setEnabled(false);
        devices->setEnabled(false);
        images->setEnabled(false);
        copy->hide();
        status->setText(message);
        reloadDisks = reload;
        watcher.setFuture(QtConcurrent::run(std::move(task)));
    };
    QObject::connect(&watcher, &QFutureWatcher<Response>::finished, &window, [&] {
        const auto result = watcher.result();
        if (reloadDisks) {
            list->clear();
            disks = result.disks;
            for (const auto &disk : disks)
                list->addItem(QString("%1   ·   %2   ·   %3").arg(disk.name,
                    QLocale().formattedDataSize(disk.size, 1, QLocale::DataSizeSIFormat), disk.id));
        }
        window.working = false;
        tools->setEnabled(true);
        download->setEnabled(true);
        devices->setEnabled(true);
        images->setEnabled(true);
        updateButtons();
        if (result.message.length() > 480) {
            QDialog report(&window);
            report.setWindowTitle("Relatório");
            report.resize(760, 540);
            auto *box = new QVBoxLayout(&report);
            auto *text = new QPlainTextEdit(result.message);
            text->setReadOnly(true);
            box->addWidget(text);
            report.exec();
            status->clear();
        } else {
            status->setText(result.message);
        }
        copy->setVisible(!result.hash.isEmpty());
        if (!result.folder.isEmpty() && !QDesktopServices::openUrl(QUrl::fromLocalFile(result.folder)))
            status->setText("Abra o volume em " + result.folder);
    });
    QObject::connect(refresh, &QPushButton::clicked, &window, [&] {
        start("Buscando discos externos…", [] {
            Response result;
            result.disks = externalDisks(result.message);
            if (result.disks.isEmpty() && result.message.isEmpty())
                result.message = "Nenhum disco externo encontrado.";
            return result;
        }, true, false);
    });
    QObject::connect(open, &QPushButton::clicked, &window, [&] {
        for (const auto &folder : disks.at(list->currentRow()).volumes)
            QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    });
    QObject::connect(remove, &QPushButton::clicked, &window, [&] {
        start("Ejetando…", [disk = disks.at(list->currentRow())] {
            Response result;
            const auto failure = eject(disk);
            result.disks = externalDisks(result.message);
            if (!failure.isEmpty())
                result.message = failure;
            else if (result.message.isEmpty())
                result.message = "Disco ejetado.";
            return result;
        }, true);
    });
    QObject::connect(choose, &QPushButton::clicked, &window, [&] {
        const auto selected = QFileDialog::getOpenFileName(&window, "Escolher imagem", {}, imageFilter);
        if (selected.isEmpty())
            return;
        path = selected;
        const auto image = ImageInfo::inspect(path);
        description->setText(image.value("name").toString() + "  ·  "
                             + QLocale().formattedDataSize(image.value("size").toLongLong()));
        status->clear();
        copy->hide();
        updateButtons();
    });
    QObject::connect(hash, &QPushButton::clicked, &window, [&] {
        start("Calculando SHA-256…", [path] {
            Response result;
            result.hash = sha256(path, result.message);
            if (!result.hash.isEmpty())
                result.message = result.hash;
            return result;
        });
    });
    QObject::connect(copy, &QPushButton::clicked, &window, [&] {
        QApplication::clipboard()->setText(watcher.result().hash);
    });
    QObject::connect(mount, &QPushButton::clicked, &window, [&] {
        start("Montando imagem…", [path] {
            Response result;
            QStringList folders;
            result.message = mountImage(path, folders);
            if (!folders.isEmpty()) {
                result.folder = folders.first();
                result.message = folders.join("\n");
            }
            return result;
        });
    });
    updateButtons();
    QObject::connect(unmount, &QPushButton::clicked, &window, [&] {
        start("Desmontando imagem…", [path] {
            Response result;
            result.message = unmountImage(path);
            if (result.message.isEmpty())
                result.message = "Imagem desmontada.";
            return result;
        });
    });
    QObject::connect(buildEfi, &QPushButton::clicked, &window, [&] {
        const auto db = HackMatch::database();
        QStringList choices;
        QList<QVariantMap> reports;
        for (const auto &entry : db.value("intelCpu").toList()) {
            const auto profile = entry.toMap();
            const auto models = profile.value("cpuModelHex").toList();
            if (models.isEmpty())
                continue;
            for (const auto &type : {QString("desktop"), QString("laptop")}) {
                if (profile.value(type + "Smbios").toString().isEmpty())
                    continue;
                const QVariantMap cpu{{"vendor", "intel"}, {"model", models.first()},
                                      {"name", profile.value("codename")}};
                auto single = db;
                single.insert("intelCpu", QVariantList{profile});
                const auto report = HackMatch::evaluate({{"machine", QVariantMap{{"type", type}}},
                                                         {"cpu", cpu}}, single);
                if (report.value("config").toString().isEmpty() || report.value("smbios").toString().isEmpty())
                    continue;
                choices << profile.value("codename").toString() + " · " + type + " · " + report.value("smbios").toString();
                reports << report;
            }
        }
        if (choices.isEmpty()) {
            status->setText("Nenhum perfil Intel disponível.");
            return;
        }
        const auto profile = QInputDialog::getItem(&window, "OpenCore para PC Intel",
            "Escolha o hardware de destino. Revise GPU, rede, áudio e USB antes de iniciar pelo disco.",
            choices, 0, false);
        if (profile.isEmpty())
            return;
        const auto dest = QFileDialog::getExistingDirectory(&window, "Pasta para a nova EFI");
        if (dest.isEmpty())
            return;
        start("Baixando OpenCore e preparando a EFI…", [dest, report = reports.at(choices.indexOf(profile)), db] {
            Response response;
            QTemporaryDir work(dest + "/.gcp-efi-XXXXXX");
            if (!work.isValid() || QFileInfo::exists(dest + "/EFI")) {
                response.message = "Escolha uma pasta gravável sem uma EFI existente.";
                return response;
            }
            const std::atomic_bool cancelled{false};
            const auto result = EfiBuild::build(report, db, work.path(), {}, cancelled);
            if (!result.ok) {
                response.message = result.error;
                return response;
            }
            if (!QDir().rename(result.efiPath, dest + "/EFI")) {
                response.message = "Não foi possível salvar a nova pasta EFI.";
                return response;
            }
            response.folder = dest + "/EFI";
            response.message = "OpenCore " + result.ocVersion + " · Revise o perfil antes de usar.\n"
                               + result.notes.join("\n") + "\n" + result.manual.join(", ");
            return response;
        });
    });
    QObject::connect(efi, &QPushButton::clicked, &window, [&] { manageEfi(&window); });
    QObject::connect(hardware, &QPushButton::clicked, &window, [&] {
        start("Consultando hardware…", [] {
            Response result;
            result.message = hardwareReport();
            return result;
        });
    });
    auto addOperation = [&](QString title, QString action) {
        auto *button = new QPushButton(title);
        diskButtons->addWidget(button);
        QObject::connect(button, &QPushButton::clicked, &window, [&, title, action] {
            if (list->currentRow() < 0)
                return;
            Job job{};
            job.disk = disks.at(list->currentRow());
            job.action = action;
            QString origin;
            if (action == "write") {
                job.file = path;
                if (job.file.isEmpty())
                    job.file = QFileDialog::getOpenFileName(&window, title, {}, "Imagens (*.img *.iso *.raw *.bin *.dd)");
                if (job.file.isEmpty())
                    return;
                origin = job.file;
            } else if (action == "clone") {
                QStringList options;
                QList<Disk> sources;
                for (const auto &disk : disks) {
                    if (disk.id != job.disk.id) {
                        options << disk.name + " · " + disk.id + " · " + QLocale().formattedDataSize(disk.size);
                        sources << disk;
                    }
                }
                if (options.isEmpty()) {
                    status->setText("Conecte também o disco de origem.");
                    return;
                }
                origin = QInputDialog::getItem(&window, title, "Origem da cópia", options, 0, false);
                if (origin.isEmpty())
                    return;
                job.source = sources.at(options.indexOf(origin));
            } else if (action == "format") {
                job.format = QInputDialog::getItem(&window, title, "Sistema de arquivos (GPT)",
                                                   {"exFAT", "FAT32"}, 0, false);
                if (job.format.isEmpty())
                    return;
                origin = job.format;
            } else if (action == "backup" || action == "rescue") {
                job.file = QFileDialog::getSaveFileName(&window, "Salvar em outro disco",
                                                         "GCP-" + job.disk.id + ".img", "Imagem (*.img)");
                if (job.file.isEmpty())
                    return;
            }
            const auto error = validate(job, disks);
            if (!error.isEmpty()) {
                status->setText(error);
                return;
            }
            if (!origin.isEmpty()) {
                const QString question = QString("%1\nApagar o destino %2 · %3 · %4?\nDigite %3 para confirmar.")
                    .arg(origin, job.disk.name, job.disk.id, QLocale().formattedDataSize(job.disk.size));
                if (QInputDialog::getText(&window, title, question) != job.disk.id)
                    return;
            }
            start(title + " em andamento. Mantenha os discos conectados.", [job] {
                Response result;
                result.message = runAuthorized(job);
                if (result.message.isEmpty())
                    result.message = job.action == "efi" ? "EFI montada. Abra a pasta em OpenCore e kexts."
                        : job.action == "format" ? "Formatação concluída." : "Cópia verificada por SHA-256.";
                QString error;
                result.disks = externalDisks(error);
                if (!error.isEmpty())
                    result.message += "\n" + error;
                return result;
            }, true);
        });
    };
    addOperation("Gravar imagem", "write");
    addOperation("Formatar", "format");
    addOperation("Clonar para cá", "clone");
    addOperation("Backup", "backup");
    addOperation("Recuperar imagem", "rescue");
    addOperation("Montar EFI", "efi");
    updateButtons();
    QObject::connect(check, &QPushButton::clicked, &updater, &Updater::check);
    QObject::connect(download, &QPushButton::clicked, &updater, &Updater::downloadAndApply);
    QObject::connect(&updater, &Updater::changed, &window, [&] {
        check->setEnabled(updater.state() != Updater::Checking);
        download->setVisible(updater.state() == Updater::Available || updater.state() == Updater::Downloading);
        if (updater.state() == Updater::Available)
            download->setText("Atualizar para " + updater.latestVersion() + " e reiniciar");
        if (updater.state() == Updater::Downloading) {
            window.working = true;
            download->setEnabled(false);
            tools->setEnabled(false);
            devices->setEnabled(false);
            images->setEnabled(false);
            download->setText(QString("Baixando e verificando… %1%").arg(int(100 * updater.progress())));
        } else if (updater.state() == Updater::Ready) {
            updater.restart();
        } else if (updater.state() == Updater::Failed) {
            if (!tools->isEnabled() && !watcher.isRunning()) {
                window.working = false;
                tools->setEnabled(true);
                devices->setEnabled(true);
                images->setEnabled(true);
                download->setEnabled(true);
                status->setText(updater.error());
            } else if (updater.manual()) {
                status->setText(updater.error());
            }
        } else if (updater.manual() && updater.state() == Updater::UpToDate) {
            status->setText("Você já usa a versão mais recente.");
        }
    });
    QTimer::singleShot(2500, &updater, &Updater::checkOnStartup);
    window.show();
    if (app.arguments().contains("--check-installation")) {
        if (HackMatch::database().value("intelCpu").toList().isEmpty())
            return 1;
        QTimer::singleShot(250, &app, &QApplication::quit);
    } else {
        refresh->click();
    }
    return app.exec();
}
