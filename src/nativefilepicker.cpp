#include "nativefilepicker.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>

NativeFilePicker::NativeFilePicker(QObject *parent) : FilePicker(parent) {}

NativeFilePicker::~NativeFilePicker() = default;

void NativeFilePicker::openDirectory(const QString &title, const QUrl &startDir) {
    // The dialog starts in the folder the app was asked to browse from, when
    // that folder still exists; otherwise it opens in the home directory.
    QString start = startDir.toLocalFile();
    if (start.isEmpty() || !QFileInfo(start).isDir())
        start = QDir::homePath();

    // Qt's own dialog is modal and blocks, so the choice arrives before this
    // call returns. A cancelled dialog is not a failure: nothing changes.
    // The dialog has no parent widget: this picker is a plain QObject, not a
    // window, so the dialog stands on its own.
    const QString chosen =
        QFileDialog::getExistingDirectory(nullptr, title.isEmpty() ? tr("Select a folder") : title, start);
    if (chosen.isEmpty())
        return;

    emit directorySelected(QUrl::fromLocalFile(chosen));
}
