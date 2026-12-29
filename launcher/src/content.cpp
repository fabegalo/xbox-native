#include "content.hpp"

#include "process.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QLocale>
#include <QRegularExpression>

namespace nl::content {
namespace {
constexpr qint64 kKiB = 1024;
constexpr qint64 kMcpxBytes = 512;
const QString kDashboardId = QStringLiteral("FFFE0000");

bool bios_size(qint64 size) { return size == 256 * kKiB || size == 512 * kKiB || size == 1024 * kKiB; }

QString size_text(qint64 size) {
    if (size < kKiB) return QStringLiteral("%1 bytes").arg(size);
    return QLocale::c().formattedDataSize(size, size % kKiB ? 1 : 0);
}

QJsonObject detail(const QString& label, const QString& value, bool mono = false) {
    return {{QStringLiteral("label"), label}, {QStringLiteral("value"), value}, {QStringLiteral("mono"), mono}};
}

QJsonObject failure(const QString& path, const QString& error) {
    return {{QStringLiteral("path"), path}, {QStringLiteral("ok"), false}, {QStringLiteral("error"), error}};
}

// "Game (USA) (En,Fr).xiso" -> "Game".
QString clean_title(QString name) {
    static const QRegularExpression container(QStringLiteral(R"(\.xiso$)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression tags(QStringLiteral(R"(\s*[\(\[][^\)\]]*[\)\]])"));
    name.remove(container);
    const QString title = QString(name).remove(tags).trimmed();
    return title.isEmpty() ? name : title;
}

// Name of the folder that holds an extracted title; a partition folder ("C") is not a name.
QString folder_name(const QFileInfo& file) {
    QDir dir = file.dir();
    while (dir.dirName().size() == 1 && dir.cdUp()) {}
    return dir.dirName();
}

// The header holds one bit per region; a retail title may carry several.
QString region(uint mask) {
    if ((mask & 7U) == 7U) return QStringLiteral("ALL");
    QStringList names;
    if (mask & 1U) names << QStringLiteral("NA");
    if (mask & 2U) names << QStringLiteral("JP");
    if (mask & 4U) names << QStringLiteral("EU");
    return names.join(QLatin1Char('+'));
}

// A title ID is a two-letter publisher code and a number: 4541005A is EA-090.
QString product_code(const QString& title_id) {
    const uint id = title_id.toUInt(nullptr, 16);
    const char first = static_cast<char>(id >> 24), second = static_cast<char>(id >> 16);
    const auto letter = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); };
    if (!letter(first) || !letter(second)) return {};
    return QStringLiteral("%1%2-%3").arg(QLatin1Char(first)).arg(QLatin1Char(second)).arg(id & 0xFFFFU, 3, 10, QLatin1Char('0'));
}

QHash<QString, QString> fields(const QString& output) {
    QHash<QString, QString> result;
    for (const auto& line : output.split(QLatin1Char('\n'))) {
        const auto split = line.indexOf(QLatin1String(": "));
        if (split > 0) result.insert(line.left(split), line.mid(split + 2).trimmed());
    }
    return result;
}

QString cli_error(const ProcessOutput& output) {
    if (!output.started) return QStringLiteral("The xbox-native CLI could not be started");
    const QString text = output.err.trimmed();
    return text.isEmpty() ? QStringLiteral("inspect failed with exit code %1").arg(output.code) : text;
}

QJsonObject rom(const QFileInfo& info) {
    QFile file(info.absoluteFilePath());
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) return failure(info.filePath(), file.errorString());
    const bool mcpx = info.size() == kMcpxBytes;
    const QString digest = QString::fromLatin1(hash.result().toHex());
    return {{QStringLiteral("path"), info.filePath()},
            {QStringLiteral("ok"), true},
            {QStringLiteral("kind"), QStringLiteral("firmware")},
            {QStringLiteral("role"), mcpx ? QStringLiteral("mcpx") : QStringLiteral("bios")},
            {QStringLiteral("title"), mcpx ? QStringLiteral("MCPX-sized dump") : QStringLiteral("BIOS-sized dump")},
            {QStringLiteral("status"), QStringLiteral("ready")},
            {QStringLiteral("sha256"), digest},
            {QStringLiteral("details"), QJsonArray{detail(QStringLiteral("Size"), size_text(info.size())),
                                                   detail(QStringLiteral("SHA-256"), digest, true)}}};
}
} // namespace

bool scannable(const QString& path) {
    const QFileInfo info(path);
    const QString suffix = info.suffix().toLower(), name = info.fileName().toLower();
    if (suffix == QLatin1String("iso") || suffix == QLatin1String("qcow2")) return true;
    if (suffix == QLatin1String("xbe")) return name == QLatin1String("default.xbe") || name == QLatin1String("xboxdash.xbe");
    return suffix == QLatin1String("bin") && (info.size() == kMcpxBytes || bios_size(info.size()));
}

QStringList scan(const QString& root, int limit) {
    QStringList found, pending{root};
    while (!pending.isEmpty() && found.size() < limit) {
        const QDir dir(pending.takeFirst());
        // An extracted title is one entry, whatever its folder contains.
        bool title = false;
        for (const auto& main : {QStringLiteral("default.xbe"), QStringLiteral("xboxdash.xbe")})
            if (!title && QFileInfo(dir.filePath(main)).isFile()) {
                found << dir.absoluteFilePath(main);
                title = true;
            }
        if (title) continue;
        for (const auto& info : dir.entryInfoList(QDir::Files | QDir::Readable, QDir::Name))
            if (scannable(info.filePath()) && found.size() < limit) found << info.absoluteFilePath();
        for (const auto& info : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name))
            pending << info.absoluteFilePath();
    }
    return found;
}

QJsonObject identify(const QString& path, const QString& cli) {
    const QFileInfo info(path);
    if (!info.isFile()) return failure(path, QStringLiteral("not a file"));
    const QString suffix = info.suffix().toLower();
    if (suffix == QLatin1String("bin"))
        return info.size() == kMcpxBytes || bios_size(info.size())
                   ? rom(info) : failure(path, QStringLiteral("not the size of an Xbox BIOS or MCPX dump"));
    if (cli.isEmpty()) return failure(path, QStringLiteral("The xbox-native CLI was not found: build the project first"));

    const bool disk = suffix == QLatin1String("qcow2");
    const QString native = QDir::toNativeSeparators(path);
    const auto inspected = run_process(cli, {disk ? QStringLiteral("dashboard") : QStringLiteral("inspect"), native});
    if (!inspected.ok()) return failure(path, cli_error(inspected));
    const auto meta = fields(inspected.out);
    QString digest = meta.value(QStringLiteral("XBE SHA-256"));
    if (!disk) {
        const auto identified = run_process(cli, {QStringLiteral("identify"), native});
        if (!identified.ok()) return failure(path, cli_error(identified));
        digest = identified.out.trimmed();
    }

    const bool disc = meta.value(QStringLiteral("Source")).startsWith(QLatin1String("XDVDFS"));
    const QString id = meta.value(QStringLiteral("Title ID")), code = product_code(id), name = info.fileName().toLower();
    const uint mask = meta.value(QStringLiteral("Region mask")).toUInt(nullptr, 16);
    const bool dashboard = !disc && !disk && id == kDashboardId && name == QLatin1String("xboxdash.xbe");
    const bool main = disc || name == QLatin1String("default.xbe");

    QJsonArray details{detail(QStringLiteral("Header title"), meta.value(QStringLiteral("Title"))),
                       detail(QStringLiteral("Title ID"), id, true)};
    if (!code.isEmpty()) details.append(detail(QStringLiteral("Product code"), code, true));
    details.append(detail(QStringLiteral("Version"), meta.value(QStringLiteral("Version")), true));
    details.append(detail(QStringLiteral("Region mask"), meta.value(QStringLiteral("Region mask")), true));
    details.append(detail(QStringLiteral("Sections"), meta.value(QStringLiteral("Sections"))));
    details.append(detail(QStringLiteral("Executable size"), size_text(meta.value(QStringLiteral("XBE bytes")).toLongLong())));
    details.append(detail(QStringLiteral("Executable SHA-256"), digest, true));

    QJsonObject record{{QStringLiteral("path"), path},
                       {QStringLiteral("ok"), true},
                       {QStringLiteral("kind"), dashboard || disk ? QStringLiteral("firmware") : QStringLiteral("game")},
                       {QStringLiteral("role"), dashboard ? QStringLiteral("dashboard") : disk ? QStringLiteral("disk") : QString()},
                       {QStringLiteral("system"), QStringLiteral("xbox")},
                       {QStringLiteral("title"), disc ? clean_title(info.completeBaseName())
                                                 : main || dashboard ? clean_title(folder_name(info)) : info.completeBaseName()},
                       {QStringLiteral("headerTitle"), meta.value(QStringLiteral("Title"))},
                       {QStringLiteral("region"), region(mask)},
                       {QStringLiteral("status"), QStringLiteral("ready")},
                       {QStringLiteral("sha256"), digest},
                       {QStringLiteral("badges"), code.isEmpty() ? QJsonArray{disc ? QStringLiteral("Disc") : QStringLiteral("Folder")}
                                                                 : QJsonArray{disc ? QStringLiteral("Disc") : QStringLiteral("Folder"), code}},
                       {QStringLiteral("details"), details}};
    // Secondary executables are prepared with their game, from its default.xbe.
    if (!disc && !disk && !main && !dashboard && QFileInfo::exists(info.dir().filePath(QStringLiteral("default.xbe")))) {
        record.insert(QStringLiteral("status"), QStringLiteral("unsupported"));
        record.insert(QStringLiteral("reason"), QJsonObject{{QStringLiteral("code"), QStringLiteral("module")}, {QStringLiteral("arg"), info.fileName()}});
    } else if (disc && suffix != QLatin1String("iso")) {
        record.insert(QStringLiteral("status"), QStringLiteral("unsupported"));
        record.insert(QStringLiteral("reason"), QJsonObject{{QStringLiteral("code"), QStringLiteral("suffix")}, {QStringLiteral("arg"), info.fileName()}});
    }
    return record;
}

qint64 media_bytes(const QString& path) {
    const QFileInfo info(path);
    if (info.suffix().compare(QLatin1String("xbe"), Qt::CaseInsensitive) != 0) return info.size();
    qint64 total = 0;
    QDirIterator it(info.absolutePath(), QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) total += it.nextFileInfo().size();
    return total;
}
} // namespace nl::content
