#include "cover_cache.hpp"
#include "entry.hpp"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QImage>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTemporaryDir>
#include <QTimer>
#include <cstring>
#include <iostream>

namespace {
class Reply final : public QNetworkReply {
public:
    Reply(const QNetworkRequest& request, QByteArray bytes, QObject* parent)
        : QNetworkReply(parent), bytes_(std::move(bytes)) {
        setRequest(request);
        setUrl(request.url());
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, 200);
        open(QIODevice::ReadOnly);
        QTimer::singleShot(0, this, [this] {
            if (!isFinished()) emit readyRead();
            if (!isFinished()) {
                setFinished(true);
                emit finished();
            }
        });
    }
    void abort() override {
        if (isFinished()) return;
        setError(OperationCanceledError, "cancelled");
        setFinished(true);
        emit finished();
    }
    qint64 bytesAvailable() const override { return bytes_.size() - pos_ + QNetworkReply::bytesAvailable(); }

protected:
    qint64 readData(char* out, qint64 capacity) override {
        const auto count = qMin<qint64>(capacity, bytes_.size() - pos_);
        if (!count) return -1;
        std::memcpy(out, bytes_.constData() + pos_, count);
        pos_ += count;
        return count;
    }

private:
    QByteArray bytes_;
    qint64 pos_{};
};

class Network final : public QNetworkAccessManager {
public:
    QByteArray rows, jpeg;
    QStringList urls;

protected:
    QNetworkReply* createRequest(Operation, const QNetworkRequest& request, QIODevice*) override {
        urls.append(request.url().toString());
        return new Reply(request, request.url().host() == "mobcat.zip" ? rows : jpeg, this);
    }
};
} // namespace

#define CHECK(expr) do { if (!(expr)) { std::cerr << "failed at line " << __LINE__ << '\n'; return 1; } } while (false)

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir temp;
    CHECK(temp.isValid());
    nl::Entry entry;
    entry.system = "xbox";
    entry.status = "ready";
    entry.details = {QVariantMap{{"label", "Title ID"}, {"value", "41420011"}},
                     QVariantMap{{"label", "Region mask"}, {"value", "00000001"}},
                     QVariantMap{{"label", "Version"}, {"value", "00000002"}}};
    const auto key = nl::CoverCache::key(entry);
    CHECK(key == "41420011-00000002-1");
    entry.kind = "firmware";
    CHECK(nl::CoverCache::key(entry).isEmpty());
    Network network;
    network.rows = R"json([
        {"Title_ID":"41420011","XMID":"AB01702E","Region":"(4) PAL","Version":"0x00000002","Cover_Stats":"[1]"},
        {"Title_ID":"41420011","XMID":"AB01701A","Region":"(1) USA","Version":"0x00000001","Cover_Stats":"[1]"},
        {"Title_ID":"41420011","XMID":"AB01702A","Region":"(1) USA","Version":"0x00000002","Cover_Stats":"[1]"}
    ])json";
    QImage image(24, 32, QImage::Format_RGB32);
    image.fill(Qt::red);
    QBuffer buffer(&network.jpeg);
    CHECK(buffer.open(QIODevice::WriteOnly) && image.save(&buffer, "JPEG"));
    buffer.close();
    nl::CoverCache cache(temp.path(), &network);
    QString result;
    QEventLoop wait;
    int finished = 0;
    QObject::connect(&cache, &nl::CoverCache::finished, [&](const QString&, QString url) {
        result = url;
        ++finished;
        wait.quit();
    });
    cache.request(key);
    CHECK(finished == 1 && result.isEmpty() && network.urls.isEmpty());
    cache.setEnabled(true);
    cache.request("../41420011-00000002-1");
    CHECK(finished == 2 && result.isEmpty() && network.urls.isEmpty());
    cache.request(key);
    wait.exec();
    CHECK(finished == 3 && network.urls.size() == 2 && !result.isEmpty());
    CHECK(network.urls[0] == "https://mobcat.zip/XboxIDs/api.php?id=41420011");
    CHECK(network.urls[1].endsWith("/thumbnail/AB/AB01702A.jpg"));
    QFile cached(QUrl(result).toLocalFile());
    CHECK(cached.open(QIODevice::ReadOnly) && cached.readAll() == network.jpeg);
    cached.close();
    cache.setEnabled(false);
    cache.request(key);
    CHECK(finished == 4 && !result.isEmpty() && network.urls.size() == 2);
    CHECK(cached.open(QIODevice::WriteOnly) && cached.write("bad", 3) == 3);
    cached.close();
    cache.request(key);
    CHECK(finished == 5 && result.isEmpty());
    cache.setEnabled(true);
    network.jpeg = QByteArray(1024 * 1024 + 1, 'x');
    cache.request(key);
    wait.exec();
    CHECK(finished == 6 && result.isEmpty() && cached.size() == 3);
    cache.setEnabled(false);
    cache.setEnabled(true);
    network.rows = R"json([{"Title_ID":"41420011","XMID":"../1702A","Region":"(1) USA","Cover_Stats":"[1]"}])json";
    cache.request(key);
    wait.exec();
    CHECK(finished == 7 && result.isEmpty() && network.urls.size() == 5);
    return 0;
}
