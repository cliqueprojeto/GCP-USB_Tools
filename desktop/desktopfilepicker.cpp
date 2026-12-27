#include "desktopfilepicker.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QUrl>

void DesktopFilePicker::pick(const Request &request) {
    const QString title = request.title.isEmpty() ? tr("Choose") : request.title;
    QString path;
    if (request.directory) {
        path = QFileDialog::getExistingDirectory(nullptr, title, request.startFolder);
    } else if (request.save) {
        QString start = request.startFolder;
        if (!request.suggestedName.isEmpty())
            start = (start.isEmpty() ? QString() : start + "/") + request.suggestedName;
        QString filter;
        if (!request.patterns.isEmpty())
            filter = (request.filterName.isEmpty() ? tr("Files") : request.filterName)
                     + " (" + request.patterns.join(' ') + ")";
        path = QFileDialog::getSaveFileName(nullptr, title, start, filter);
    } else {
        QString filter;
        if (!request.patterns.isEmpty())
            filter = (request.filterName.isEmpty() ? tr("Files") : request.filterName)
                     + " (" + request.patterns.join(' ') + ");;" + tr("All files") + " (*)";
        path = QFileDialog::getOpenFileName(nullptr, title, request.startFolder, filter);
    }
    if (path.isEmpty()) {
        // A cancelled dialog is silent; the caller simply stays as it was.
        return;
    }
    emit picked(request.purpose, QUrl::fromLocalFile(path));
}
