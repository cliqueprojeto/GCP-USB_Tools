#include "storage.h"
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
    QApplication app(argc, argv);
    app.setApplicationName("GCP-USB-TOOLS");
    app.setOrganizationName("Gestão Cultural Pro");
    QWidget window;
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
    auto start = [&](QString message, std::function<Response()> task, bool reload = false) {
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
        devices->setEnabled(true);
        images->setEnabled(true);
        updateButtons();
        status->setText(result.message);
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
        }, true);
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
    window.show();
    refresh->click();
    return app.exec();
}
