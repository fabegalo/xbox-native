#include "sessions.hpp"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>

namespace nl {
namespace {
const QString kReceipt = QStringLiteral("/receipt.json");
// The console's utility partitions: files, and the images that back their raw devices.
const QStringList kCaches{QStringLiteral("/Cache"), QStringLiteral("/Partition3.img"), QStringLiteral("/Partition4.img"),
                          QStringLiteral("/Partition5.img")};

bool drop(const QString& path) {
    const QFileInfo info(path);
    return !info.exists() || (info.isDir() ? QDir(path).removeRecursively() : QFile::remove(path));
}
bool move(const QString& from, const QString& to) { return QDir().rename(from, to); }
} // namespace

QString SessionStore::folder(const QString& id) const { return QDir(root_).filePath(id); }
QString SessionStore::session(const QString& id) const { return folder(id) + QStringLiteral("/session"); }
QString SessionStore::work(const QString& id) const { return folder(id) + QStringLiteral("/work"); }
QString SessionStore::logs(const QString& id) const { return folder(id) + QStringLiteral("/logs"); }
QString SessionStore::state(const QString& id) const {
    for (const auto& path : {session(id) + QStringLiteral("/state"), folder(id) + QStringLiteral("/saves")})
        if (QFileInfo(path).isDir()) return path;
    return {};
}

QString SessionStore::status(const QString& id, const QString& executable, const QHash<QString, QString>& contract,
                             const QString& sdk) const {
    QFile file(session(id) + kReceipt);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const auto identity = QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("identity")).toObject();
    if (identity.isEmpty()) return QStringLiteral("stale");
    if (!executable.isEmpty() && identity.value(QStringLiteral("image")).toString() != executable) return QStringLiteral("stale");
    if (!contract.isEmpty()) {
        if (identity.value(QStringLiteral("sdk")).toString() != sdk) return QStringLiteral("stale");
        const auto sources = identity.value(QStringLiteral("sources")).toObject();
        for (auto it = sources.begin(); it != sources.end(); ++it)
            if (contract.value(it.key()) != it.value().toString()) return QStringLiteral("stale");
    }
    return QStringLiteral("ready");
}

qint64 SessionStore::preparedAt(const QString& id) const {
    const QFileInfo receipt(session(id) + kReceipt);
    return receipt.isFile() ? receipt.lastModified().toMSecsSinceEpoch() : 0;
}

// The new session keeps the caches its own disc loader just wrote; everything else
// (saves, console settings) comes from the session it replaces.
bool SessionStore::adopt_state(const QString& id) const {
    const QString state = session(id) + QStringLiteral("/state"), fresh = session(id) + QStringLiteral("/state.new");
    for (const auto& old : {folder(id) + QStringLiteral("/previous/state"), folder(id) + QStringLiteral("/saves")}) {
        if (!QFileInfo(old).isDir()) continue;
        if (QFileInfo::exists(state) && (QFileInfo::exists(fresh) || !move(state, fresh))) return false;
        if (!move(old, state)) {
            move(fresh, state);
            return false;
        }
        break;
    }
    if (QFileInfo::exists(fresh)) {
        for (const auto& cache : kCaches)
            if (QFileInfo::exists(fresh + cache) && (!drop(state + cache) || !move(fresh + cache, state + cache))) return false;
        return drop(fresh);
    }
    return true;
}

bool SessionStore::recover(const QString& id) const {
    const QString previous = folder(id) + QStringLiteral("/previous");
    if (!QFileInfo::exists(previous) && !QFileInfo::exists(session(id) + QStringLiteral("/state.new"))) return true;
    if (!QFileInfo::exists(session(id))) return move(previous, session(id));
    return adopt_state(id) && !QFileInfo::exists(previous + QStringLiteral("/state")) && drop(previous);
}

bool SessionStore::publish(const QString& id, QString* error) const {
    const QString built = work(id) + QStringLiteral("/session"), current = session(id), previous = folder(id) + QStringLiteral("/previous");
    const auto fail = [&](const QString& message) {
        if (error) *error = message;
        return false;
    };
    if (!QFileInfo(built + kReceipt).isFile()) return fail(QStringLiteral("The preparation has no receipt"));
    if (!recover(id)) return fail(QStringLiteral("The previous session is in use or cannot be moved"));
    if (QFileInfo::exists(current) && !move(current, previous)) return fail(QStringLiteral("The previous session is in use or cannot be moved"));
    if (!move(built, current)) {
        if (QFileInfo::exists(previous)) move(previous, current);
        return fail(QStringLiteral("The preparation could not be saved"));
    }
    if (!recover(id) || !adopt_state(id)) return fail(QStringLiteral("The saves of the previous session could not be moved; they were kept beside it"));
    discard(id);
    return true;
}

void SessionStore::keep_logs(const QString& id) const {
    const QString source = work(id);
    if (!QFileInfo(source).isDir()) return;
    drop(logs(id));
    QDir().mkpath(logs(id));
    // Logs of a secondary executable sit in modules/<its SHA-256>.
    QStringList folders{source};
    for (const auto& name : QDir(source + QStringLiteral("/modules")).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        folders << source + QStringLiteral("/modules/") + name;
    for (const auto& path : folders)
        for (const auto& name : QDir(path).entryList({QStringLiteral("*.log")}, QDir::Files))
            move(path + QLatin1Char('/') + name,
                 logs(id) + QLatin1Char('/') + (path == source ? name : QFileInfo(path).fileName().left(8) + QLatin1Char('-') + name));
}

void SessionStore::discard(const QString& id) const {
    keep_logs(id);
    drop(work(id));
}

bool SessionStore::remove(const QString& id) const {
    if (!recover(id)) return false;
    const QString state = session(id) + QStringLiteral("/state"), saves = folder(id) + QStringLiteral("/saves");
    if (QFileInfo::exists(state)) {
        for (const auto& cache : kCaches) drop(state + cache);
        if (QFileInfo::exists(saves) || !move(state, saves)) return false;
    }
    drop(work(id));
    return drop(session(id));
}
} // namespace nl
