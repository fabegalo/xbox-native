#include "cover_cache.hpp"
#include "entry.hpp"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTimer>
#include <memory>

namespace nl {
namespace {
constexpr qint64 max_thumbnail = 1024 * 1024;
constexpr qint64 max_catalogue = 128 * 1024;
constexpr qint64 max_cache = 64 * 1024 * 1024;

bool valid_key(const QString& key) {
    static const QRegularExpression format(QStringLiteral(R"(^[A-F0-9]{8}-[A-F0-9]{8}-[1-7]$)"));
    if (key.size() != 19 || !format.match(key).hasMatch()) return false;
    const auto publisher = QByteArray::fromHex(key.left(4).toLatin1());
    for (const char c : publisher)
        if (!(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9')) return false;
    return true;
}

// The same Title ID can have several regional releases. Match the certificate
// first and use only an overlapping retail region for a different revision.
QString thumbnail(const QString& key, const QByteArray& data) {
    const auto rows = QJsonDocument::fromJson(data).array();
    const auto id = key.left(8);
    const auto version = key.mid(9, 8);
    const auto region = key.right(1).toUInt();
    static const QRegularExpression format(QStringLiteral(R"(^[A-Z0-9]{8}$)"));
    int best = 0;
    QString match;
    for (const auto& row : rows) {
        const auto obj = row.toObject();
        const auto xmid = obj.value("XMID").toString();
        const auto mask = obj.value("Region").toString().section(')', 0, 0).mid(1).toUInt() & 7U;
        if (obj.value("Title_ID").toString() != id || !(region & mask) ||
            xmid.size() != 8 || !format.match(xmid).hasMatch() ||
            obj.value("Cover_Stats").toString().isEmpty()) continue;
        const auto score = 1 + (mask == region ? 2 : 0) +
            (obj.value("Version").toString().mid(2).compare(version, Qt::CaseInsensitive) == 0 ? 1 : 0);
        if (score > best) {
            best = score;
            match = xmid;
        }
    }
    return match;
}

bool valid_image(const QByteArray& data) {
    if (data.isEmpty() || data.size() > max_thumbnail) return false;
    QBuffer buffer;
    buffer.setData(data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader image(&buffer, "jpeg");
    const auto size = image.size();
    return !size.isEmpty() && size.width() <= 1024 && size.height() <= 1536 && !image.read().isNull();
}
} // namespace

CoverCache::CoverCache(QString directory, QNetworkAccessManager* network)
    : directory_(std::move(directory)), network_(network) {}

QString CoverCache::key(const Entry& entry) {
    if (entry.kind != "game" || entry.system != "xbox" || !entry.ready()) return {};
    // These are the original, untranslated certificate fields. Existing libraries
    // retain them too, so adding covers never requires another media scan.
    QString id, version;
    uint mask = 0;
    for (const auto& value : entry.details) {
        const auto detail = value.toMap();
        const auto name = detail.value("label").toString();
        const auto text = detail.value("value").toString();
        if (name == "Title ID") id = text;
        else if (name == "Version") version = text;
        else if (name == "Region mask") mask = text.toUInt(nullptr, 16);
    }
    const auto key = QStringLiteral("%1-%2-%3").arg(id, version).arg(mask & 7U);
    return valid_key(key) ? key : QString();
}

void CoverCache::setEnabled(bool enabled) {
    enabled_ = enabled;
    if (enabled) return;
    attempted_.clear();
    while (!pending_.isEmpty()) emit finished(pending_.dequeue(), {});
    const auto replies = active_;
    for (auto* reply : replies) reply->abort();
}

void CoverCache::request(const QString& key) {
    if (!valid_key(key) || QFileInfo(directory_).isSymLink()) return emit finished(key, {});
    const auto path = QDir(directory_).filePath(key + ".jpg");
    const QFileInfo info(path);
    if (info.isSymLink()) return emit finished(key, {});
    if (info.isFile() && info.size() <= max_thumbnail) {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly) && valid_image(file.read(max_thumbnail + 1)))
            return emit finished(key, QUrl::fromLocalFile(path).toString());
    }
    if (!enabled_ || attempted_.contains(key)) return emit finished(key, {});
    attempted_.insert(key);
    pending_.enqueue(key);
    pump();
}

void CoverCache::pump() {
    while (active_.size() < 2 && !pending_.isEmpty()) fetch(pending_.dequeue());
}

void CoverCache::fetch(const QString& key, const QString& xmid) {
    // MobCat publishes the front thumbnail separately from the full wraparound scan.
    const bool lookup = xmid.isEmpty();
    const auto limit = lookup ? max_catalogue : max_thumbnail;
    const auto url = lookup ? QStringLiteral("https://mobcat.zip/XboxIDs/api.php?id=%1").arg(key.left(8))
        : QStringLiteral("https://raw.githubusercontent.com/MobCat/MobCats-original-xbox-game-list/main/thumbnail/%1/%2.jpg")
              .arg(xmid.left(2), xmid);
    QNetworkRequest request{QUrl(url)};
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setRawHeader("User-Agent", "xbox-native cover downloader");
    request.setTransferTimeout(10000);
    if (!network_) network_ = new QNetworkAccessManager(this);
    auto* reply = network_->get(request);
    active_.insert(reply);
    reply->setReadBufferSize(limit + 1);
    QTimer::singleShot(15000, reply, [reply] { if (reply->isRunning()) reply->abort(); });
    auto bytes = std::make_shared<QByteArray>();
    connect(reply, &QNetworkReply::readyRead, this, [reply, bytes, limit] {
        bytes->append(reply->read(limit + 1 - bytes->size()));
        if (bytes->size() > limit) reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, bytes, limit, key, lookup] {
        active_.remove(reply);
        reply->deleteLater();
        QString result;
        if (enabled_ && reply->error() == QNetworkReply::NoError &&
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200) {
            bytes->append(reply->read(limit + 1 - bytes->size()));
            if (lookup && bytes->size() <= limit) {
                const auto id = thumbnail(key, *bytes);
                if (!id.isEmpty()) return fetch(key, id);
            } else if (!lookup && valid_image(*bytes) && store(key, *bytes)) {
                result = QUrl::fromLocalFile(QDir(directory_).filePath(key + ".jpg")).toString();
            }
        }
        emit finished(key, result);
        pump();
    });
}

bool CoverCache::store(const QString& key, const QByteArray& bytes) {
    QDir directory(directory_);
    if (QFileInfo(directory_).isSymLink() || !directory.mkpath(".")) return false;
    const auto files = directory.entryInfoList({"*.jpg"}, QDir::Files | QDir::NoSymLinks, QDir::Time | QDir::Reversed);
    qint64 size = bytes.size();
    for (const auto& file : files)
        if (valid_key(file.completeBaseName())) size += file.size();
    for (const auto& file : files) {
        if (size <= max_cache) break;
        if (valid_key(file.completeBaseName()) && QFile::remove(file.absoluteFilePath())) size -= file.size();
    }
    const auto path = directory.filePath(key + ".jpg");
    QSaveFile output(path);
    return size <= max_cache && !QFileInfo(path).isSymLink() && output.open(QIODevice::WriteOnly) &&
           output.write(bytes) == bytes.size() && output.commit();
}
} // namespace nl
