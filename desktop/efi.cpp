#include "efi.h"
#include "efimanager.h"
#include <QDialog>
#include <QFileDialog>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

void manageEfi(QWidget *parent) {
    const auto folder = QFileDialog::getExistingDirectory(parent, "Selecione a pasta EFI ou OC montada");
    if (folder.isEmpty())
        return;
    EfiManager manager;
    if (!manager.open(folder)) {
        QMessageBox::warning(parent, "OpenCore", manager.message());
        return;
    }
    QDialog dialog(parent);
    dialog.setWindowTitle("OpenCore · " + manager.efi());
    dialog.resize(680, 440);
    auto *layout = new QVBoxLayout(&dialog);
    auto *summary = new QLabel;
    summary->setTextFormat(Qt::PlainText);
    summary->setWordWrap(true);
    layout->addWidget(summary);
    auto *list = new QListWidget;
    layout->addWidget(list);
    auto *actions = new QHBoxLayout;
    layout->addLayout(actions);
    auto *config = new QHBoxLayout;
    layout->addLayout(config);
    auto *feedback = new QLabel;
    feedback->setTextFormat(Qt::PlainText);
    feedback->setWordWrap(true);
    layout->addWidget(feedback);
    auto refresh = [&] {
        const int index = list->currentRow();
        list->clear();
        for (const auto &value : manager.kexts()) {
            const auto kext = value.toMap();
            list->addItem((kext.value("enabled").toBool() ? "✓ " : "– ") + kext.value("bundle").toString());
        }
        list->setCurrentRow(qMin(index, list->count() - 1));
        summary->setText(manager.product() + "\nboot-args  " + manager.bootArgs()
                         + "\nProblemas detectados  " + QString::number(manager.problems().size()));
    };
    QObject::connect(&manager, &EfiManager::changed, &dialog, refresh);
    QObject::connect(&manager, &EfiManager::messageChanged, &dialog, [&] {
        feedback->setText(manager.message());
    });
    auto button = [&](QHBoxLayout *row, QString title, std::function<void()> callback) {
        auto *item = new QPushButton(title);
        row->addWidget(item);
        QObject::connect(item, &QPushButton::clicked, &dialog, std::move(callback));
    };
    button(actions, "Adicionar kext…", [&] {
        const auto path = QFileDialog::getExistingDirectory(&dialog, "Escolha uma pasta .kext", {},
                                                            QFileDialog::DontUseNativeDialog);
        if (!path.isEmpty())
            manager.addKext(path);
    });
    button(actions, "Ativar ou desativar", [&] {
        const int row = list->currentRow();
        if (row >= 0)
            manager.setKextEnabled(row, !manager.kexts().at(row).toMap().value("enabled").toBool());
    });
    for (int step : {-1, 1})
        button(actions, step < 0 ? "Subir" : "Descer", [&, step] {
            const int row = list->currentRow();
            if (row >= 0 && row + step >= 0 && row + step < list->count()) {
                manager.moveKext(row, step);
                list->setCurrentRow(row + step);
            }
        });
    button(actions, "Remover", [&] {
        if (list->currentRow() >= 0 && QMessageBox::question(&dialog, "OpenCore",
                "Remover o kext selecionado e seus plug-ins?", QMessageBox::Yes | QMessageBox::No,
                QMessageBox::No) == QMessageBox::Yes)
            manager.removeKext(list->currentRow());
    });
    button(config, "Editar boot-args…", [&] {
        bool ok = false;
        const auto args = QInputDialog::getText(&dialog, "OpenCore", "boot-args",
                                                QLineEdit::Normal, manager.bootArgs(), &ok);
        if (ok)
            manager.saveBootArgs(args);
    });
    button(config, "Restaurar config.plist…", [&] {
        if (manager.backups().isEmpty()) {
            feedback->setText("Nenhuma cópia de segurança encontrada.");
            return;
        }
        const auto name = QInputDialog::getItem(&dialog, "OpenCore", "Restaurar cópia",
                                                 manager.backups(), 0, false);
        if (!name.isEmpty())
            manager.restoreBackup(name);
    });
    button(config, "Diagnosticar EFI", [&] {
        manager.reload();
        QStringList problems;
        for (const auto &value : manager.problems())
            problems << value.toMap().value("text").toString();
        QMessageBox::information(&dialog, "OpenCore", problems.isEmpty()
            ? QStringLiteral("Nenhum problema detectado nas referências.") : problems.join("\n"));
    });
    refresh();
    dialog.exec();
}
