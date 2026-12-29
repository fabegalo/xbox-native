#include "console.hpp"

#include <QDir>
#include <QFileInfo>
#include <QSysInfo>

namespace nl::console {
namespace {
int count_roles(const QVector<Entry>& entries, const QStringList& roles) {
    int count = 0;
    for (const auto& e : entries) count += e.kind == QLatin1String("firmware") && roles.contains(e.role);
    return count;
}
} // namespace

QVariantMap brand() {
    return {{QStringLiteral("id"), QStringLiteral("xbox")},
            {QStringLiteral("name"), QStringLiteral("xbox-native")},
            {QStringLiteral("system"), QStringLiteral("Original Xbox")},
            {QStringLiteral("tagline"), QStringLiteral("Your original Xbox discs and dashboard, translated offline into native code.")},
            {QStringLiteral("firmwarePage"), QStringLiteral("System")},
            {QStringLiteral("emptyHint"),
             QStringLiteral("Add .iso disc images (XDVDFS) or folders of extracted games you own. Drag and drop works too.")},
            {QStringLiteral("searchHint"), QStringLiteral("Search title or title ID")},
            {QStringLiteral("repository"), QStringLiteral("https://github.com/fabegalo/xbox-native")},
            {QStringLiteral("bannerAspect"), 3.0},
            {QStringLiteral("cpu"), QStringLiteral("x86 · NV2A · MCPX")}};
}

QStringList default_folders() { return {QStringLiteral("games"), QStringLiteral("bios")}; }
QStringList file_filters() {
    return {QStringLiteral("Xbox discs and executables (*.iso *.xbe)"), QStringLiteral("System files (*.xbe *.qcow2 *.bin)"),
            QStringLiteral("All files (*)")};
}

const Entry* active_firmware(const QVector<Entry>& entries, const QVariantMap& active, const QString& role) {
    const QString chosen = active.value(role).toString();
    const Entry* best = nullptr;
    for (const auto& e : entries) {
        if (e.kind != QLatin1String("firmware") || e.role != role || !e.ready()) continue;
        if (e.id == chosen) return &e;
        if (!best || e.path > best->path) best = &e; // folders are named by version
    }
    return best;
}

QVariantList firmware_slots(const QVector<Entry>& entries, const QVariantMap& active, const QString& root) {
    const QDir bios(QDir(root).filePath(QStringLiteral("bios")));
    const Entry* dashboard = active_firmware(entries, active, QStringLiteral("dashboard"));
    const Entry* disk = active_firmware(entries, active, QStringLiteral("disk"));
    const int roms = count_roles(entries, {QStringLiteral("bios"), QStringLiteral("mcpx")});
    const auto slot = [](const QString& role, const QString& title, const QString& icon, const QString& description,
                         const QString& expected, const QString& folder, bool ready, int count) {
        return QVariantMap{{QStringLiteral("role"), role},
                           {QStringLiteral("title"), title},
                           {QStringLiteral("icon"), icon},
                           {QStringLiteral("description"), description},
                           {QStringLiteral("expected"), expected},
                           {QStringLiteral("folder"), QDir::toNativeSeparators(folder)},
                           {QStringLiteral("ready"), ready},
                           {QStringLiteral("optional"), true},
                           {QStringLiteral("optionalNote"), QStringLiteral("Optional: games also start without it")},
                           {QStringLiteral("activeId"), QString()},
                           {QStringLiteral("count"), count}};
    };
    auto system = slot(QStringLiteral("dashboard"), QStringLiteral("Original dashboard"), QStringLiteral("monitor"),
                       QStringLiteral("xboxdash.xbe inside its extracted C partition. It is prepared and started like a game, and is the "
                                      "original system: this launcher never imitates it."),
                       QStringLiteral("xboxdash.xbe with the files of its C partition"),
                       bios.filePath(QStringLiteral("dashboards")), dashboard != nullptr,
                       count_roles(entries, {QStringLiteral("dashboard")}));
    system.insert(QStringLiteral("selectable"), true);
    system.insert(QStringLiteral("activeId"), dashboard ? dashboard->id : QString());
    auto drive = slot(QStringLiteral("disk"), QStringLiteral("Hard disk image"), QStringLiteral("memory"),
                      QStringLiteral("A QCOW2 disk, read in place to identify the dashboard on its C partition. Sessions do not mount "
                                     "it: to start that dashboard, add the extracted files of its C partition."),
                      QStringLiteral("Standalone QCOW2 v3 disk image"), bios.filePath(QStringLiteral("hdd")), disk != nullptr,
                      count_roles(entries, {QStringLiteral("disk")}));
    auto rom = slot(QStringLiteral("bios"), QStringLiteral("BIOS and MCPX dumps"), QStringLiteral("cpu"),
                    QStringLiteral("Listed by size and SHA-256 only. The native runtime implements the kernel services itself and does "
                                   "not read these files yet."),
                    QStringLiteral("BIOS of 256 KiB, 512 KiB or 1 MiB; MCPX boot ROM of 512 bytes"), bios.path(), roms > 0, roms);
    rom.insert(QStringLiteral("roles"), QStringList{QStringLiteral("bios"), QStringLiteral("mcpx")});
    return {system, drive, rom};
}

QString unpreparable(const Entry& entry) {
    if (entry.kind == QLatin1String("firmware") && entry.role != QLatin1String("dashboard"))
        return QStringLiteral("This system file is only identified; sessions do not use it");
    return {};
}

QString initial_stage(const QString& mode) {
    return mode == QLatin1String("play") ? QStringLiteral("Verifying the prepared session") : QStringLiteral("Checking the tools and reading the media");
}

// src/aot/prepare.py prints one word per step, for each executable it translates.
QString stage(const QString& line, const QString& mode) {
    if (mode == QLatin1String("play")) return line.startsWith(QLatin1String("AOT entry ")) ? QStringLiteral("Running") : QString();
    if (line == QLatin1String("parse")) return QStringLiteral("Reading the executable");
    if (line == QLatin1String("analyze")) return QStringLiteral("Analyzing the code");
    if (line == QLatin1String("translate")) return QStringLiteral("Translating x86 code");
    if (line == QLatin1String("configure")) return QStringLiteral("Configuring the build");
    if (line == QLatin1String("compile")) return QStringLiteral("Compiling and probing the startup");
    if (line.startsWith(QLatin1String("observed target "))) return QStringLiteral("Including code found by the probe");
    if (line.startsWith(QLatin1String("Waiting for the disc loader"))) return QStringLiteral("Waiting for the disc loader to fill its cache");
    if (line.startsWith(QLatin1String("Prepared "))) return QStringLiteral("Saving the preparation");
    return {};
}

bool host_supported() {
#if defined(Q_OS_WIN)
    return QSysInfo::currentCpuArchitecture() == QLatin1String("x86_64");
#else
    return false;
#endif
}
} // namespace nl::console
