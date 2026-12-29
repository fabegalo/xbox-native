#include "toolchain.hpp"

#include "process.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QVariantList>

namespace nl {
namespace {
#ifdef Q_OS_WIN
const QString kCli = QStringLiteral("xbox-native.exe");
#else
const QString kCli = QStringLiteral("xbox-native");
#endif

QString first_line(const QString& text) { return text.trimmed().section(QLatin1Char('\n'), 0, 0).trimmed(); }

QVariantMap tool(const QString& name, bool found, const QString& version, const QString& path, bool optional = false) {
    return {{QStringLiteral("name"), name}, {QStringLiteral("found"), found}, {QStringLiteral("version"), version},
            {QStringLiteral("path"), QDir::toNativeSeparators(path)}, {QStringLiteral("optional"), optional}};
}
} // namespace

QVariantMap Toolchain::toMap() const {
    const QString folder = installed ? QFileInfo(cli).absolutePath() : QString();
    return {{QStringLiteral("checked"), checked},
            {QStringLiteral("cliReady"), !cli.isEmpty()},
            {QStringLiteral("toolsReady"), toolsReady},
            {QStringLiteral("buildReady"), toolsReady && !buildTools.isEmpty()},
            {QStringLiteral("autoSetup"), toolsReady && buildTools.isEmpty()},
            {QStringLiteral("problem"), problem},
            {QStringLiteral("tools"),
             QVariantList{tool(QStringLiteral("xbox-native CLI"), !cli.isEmpty(), cliVersion, cli),
                          tool(QStringLiteral("Offline translator"), toolsReady, toolsVersion, folder),
                          tool(QStringLiteral("Microsoft C++ tools"), !buildTools.isEmpty(), buildToolsVersion, buildTools, true)}}};
}

bool complete_installation(const QString& cli) {
    const QDir dir = QFileInfo(cli).absoluteDir();
    return !cli.isEmpty() && dir.exists(QStringLiteral("aot/portable.py")) && dir.exists(QStringLiteral("python/python.exe"));
}

QString find_cli(const QString& root) {
    const QDir project(root);
    // XBOX_LAUNCHER_CLI selects one explicitly (tests, unusual build folders).
    if (const QString chosen = qEnvironmentVariable("XBOX_LAUNCHER_CLI"); !chosen.isEmpty()) return QFileInfo(chosen).absoluteFilePath();
    const QStringList candidates{project.filePath(kCli),
                                 project.filePath(QStringLiteral(".local/install/bin/") + kCli),
                                 QDir(QCoreApplication::applicationDirPath()).filePath(kCli),
                                 project.filePath(QStringLiteral(".local/build/win-amd64/Release/") + kCli),
                                 project.filePath(QStringLiteral(".local/build/Release/") + kCli),
                                 project.filePath(QStringLiteral(".local/build/") + kCli)};
    QString first;
    for (const auto& candidate : candidates) {
        if (!QFileInfo(candidate).isFile()) continue;
        if (complete_installation(candidate)) return candidate;
        // A build tree is newer than an installation that lacks the preparation tools.
        if (first.isEmpty() || first.contains(QLatin1String("/.local/install/"))) first = candidate;
    }
    return first;
}

Toolchain detect_toolchain(const QString& root) {
    Toolchain result;
    result.checked = true;
    result.cli = find_cli(root);
    if (result.cli.isEmpty()) {
        result.problem = QStringLiteral("The xbox-native CLI was not found: build the project first");
        return result;
    }
    result.cliVersion = first_line(run_process(result.cli, {QStringLiteral("--version")}).out);
    result.installed = complete_installation(result.cli);
    if (!result.installed) {
        result.problem = QStringLiteral("Only the CLI was found. Install the project into .local/install to add the preparation tools");
        return result;
    }
    const auto check = run_process(result.cli, {QStringLiteral("check")}, 90000);
    result.toolsReady = check.ok();
    result.toolsVersion = first_line(check.ok() ? check.out : check.err);
    if (!check.ok()) {
        result.problem = QStringLiteral("The preparation tools are incomplete: reinstall the package");
        return result;
    }
    const QDir dir = QFileInfo(result.cli).absoluteDir();
    for (const auto& info : QDir(dir.filePath(QStringLiteral("aot"))).entryInfoList(QDir::Files)) {
        QFile file(info.absoluteFilePath());
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (file.open(QIODevice::ReadOnly) && hash.addData(&file))
            result.contract.insert(info.fileName(), QString::fromLatin1(hash.result().toHex()));
    }
    const QString prefix = QStringLiteral("xboxrecomp-");
    for (const auto& name : QDir(dir.filePath(QStringLiteral("tools"))).entryList({prefix + QLatin1Char('*')}, QDir::Dirs))
        result.sdk = name.mid(prefix.size());
#ifdef Q_OS_WIN
    // The same query the CLI makes (src/aot/portable.py).
    const QString vswhere = QDir(qEnvironmentVariable("ProgramFiles(x86)")).filePath(QStringLiteral("Microsoft Visual Studio/Installer/vswhere.exe"));
    if (QFileInfo::exists(vswhere)) {
        const auto query = [&](const QString& property) {
            return first_line(run_process(vswhere, {QStringLiteral("-latest"), QStringLiteral("-version"), QStringLiteral("[17.0,18.0)"),
                                                    QStringLiteral("-products"), QStringLiteral("*"), QStringLiteral("-requires"),
                                                    QStringLiteral("Microsoft.VisualStudio.Component.VC.Tools.x86.x64"),
                                                    QStringLiteral("-property"), property, QStringLiteral("-utf8")}).out);
        };
        result.buildTools = query(QStringLiteral("installationPath"));
        result.buildToolsVersion = query(QStringLiteral("displayName"));
    }
#endif
    return result;
}
} // namespace nl
