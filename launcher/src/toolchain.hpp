#pragma once
// Finds the project's CLI and what preparation needs. The installed CLI carries its own
// Python, translator, Clang, CMake and Ninja; only Microsoft's C++ library and Windows SDK
// come from the computer, and the CLI itself offers their official installer.
#include <QByteArray>
#include <QHash>
#include <QString>
#include <QVariantMap>

namespace nl {
struct Toolchain {
    bool checked{};
    QString cli;          // for identification; any build of the CLI
    QString cliVersion;
    bool installed{};     // the CLI has its preparation tools beside it
    bool toolsReady{};    // `xbox-native check` passed
    QString toolsVersion;
    QString buildTools;   // Visual Studio 2022 installation with the C++ tools
    QString buildToolsVersion;
    QString problem;      // first missing requirement (English; translated by the UI)
    QHash<QString, QString> contract; // runtime source -> SHA-256, as receipts record them
    QString sdk;          // revision of the bundled SDK

    [[nodiscard]] QVariantMap toMap() const;
};

// The CLI beside the launcher (a package), a complete installation in a checkout's
// .local/install, or a bare build of the CLI. Empty when there is none.
QString find_cli(const QString& root);
bool complete_installation(const QString& cli);

// Blocking: run it on a worker thread.
Toolchain detect_toolchain(const QString& root);
} // namespace nl
