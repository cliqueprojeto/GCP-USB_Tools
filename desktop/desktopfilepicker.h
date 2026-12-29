// Native open/save/folder dialogs for macOS and Windows, behind the same
// FilePicker interface the Linux portal picker implements, so the QML and the
// backend ask for files the same way on every system.
#pragma once

#include "filepicker.h"

class DesktopFilePicker : public FilePicker {
    Q_OBJECT
public:
    explicit DesktopFilePicker(QObject *parent = nullptr) : FilePicker(parent) {}
    void pick(const Request &request) override;
};
