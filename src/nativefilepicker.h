#pragma once

#include "filepicker.h"

// Directory chooser through Qt's own dialog. This is the Windows picker:
// there is no XDG desktop portal there, so the app falls back to the native
// file dialog. On Unix the portal picker is used instead.
class NativeFilePicker : public FilePicker {
    Q_OBJECT

public:
    explicit NativeFilePicker(QObject *parent = nullptr);
    ~NativeFilePicker() override;

    void openDirectory(const QString &title, const QUrl &startDir) override;
};
