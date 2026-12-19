#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QUrl>
#include <functional>

// One asynchronous GET. Callbacks arrive on the owner thread. Every in-flight
// request holds a QEventLoopLocker, so closing the window cannot quit the app
// while the network is still busy.
class HttpClient : public QObject {
    Q_OBJECT

public:
    using Callback = std::function<void(const QByteArray &data, const QString &error)>;

    explicit HttpClient(QObject *parent = nullptr);

    void get(const QUrl &url, Callback callback);

private:
    QNetworkAccessManager m_manager;
};
