#include "httpclient.h"

#include <QEventLoopLocker>
#include <QNetworkReply>
#include <QNetworkRequest>

HttpClient::HttpClient(QObject *parent) : QObject(parent) {}

void HttpClient::get(const QUrl &url, Callback callback) {
    // The lock lives exactly as long as this request, including its callback.
    auto lock = std::make_shared<QEventLoopLocker>();
    QNetworkReply *reply = m_manager.get(QNetworkRequest(url));
    connect(reply, &QNetworkReply::finished, this, [reply, callback, lock] {
        const QByteArray data = reply->error() == QNetworkReply::NoError ? reply->readAll() : QByteArray();
        QString error;
        if (reply->error() != QNetworkReply::NoError) {
            error = tr("Network error: %1").arg(reply->errorString());
        } else {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status >= 400)
                error = tr("HTTP error %1").arg(status);
        }
        reply->deleteLater();
        callback(data, error);
    });
}
