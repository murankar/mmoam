#pragma once

#include <QObject>
#include <QUrl>

// Abstract directory picker, so the window tests can inject a fake. The shape
// follows Omacut's filepicker.h (MIT, David Heinemeier Hansson).
class FilePicker : public QObject {
    Q_OBJECT

public:
    explicit FilePicker(QObject *parent = nullptr) : QObject(parent) {}
    ~FilePicker() override = default;

    virtual void openDirectory(const QString &title, const QUrl &startDir) = 0;

signals:
    void directorySelected(const QUrl &url);
    void failed(const QString &message);
};
