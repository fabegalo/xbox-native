#pragma once
#include <QObject>
#include <QQueue>
#include <QSet>
#include <QString>

class QNetworkAccessManager;
class QNetworkReply;

namespace nl {
struct Entry;

// Runs on a worker event loop. Only public catalogue IDs leave the machine.
class CoverCache final : public QObject {
    Q_OBJECT
public:
    explicit CoverCache(QString directory, QNetworkAccessManager* network = nullptr);
    static QString key(const Entry& entry);
    void request(const QString& key);
    void setEnabled(bool enabled);

signals:
    void finished(const QString& key, const QString& url);

private:
    void pump();
    void fetch(const QString& key, const QString& xmid = {});
    bool store(const QString& key, const QByteArray& bytes);
    QString directory_;
    QNetworkAccessManager* network_;
    QSet<QString> attempted_;
    QQueue<QString> pending_;
    QSet<QNetworkReply*> active_;
    bool enabled_{false};
};
} // namespace nl
