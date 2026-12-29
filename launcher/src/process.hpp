#pragma once
// Short blocking child processes for worker threads (identification, tool checks).
#include <QProcess>
#include <QString>
#include <QStringList>

namespace nl {
struct ProcessOutput {
    bool started{};
    int code{-1};
    QString out;
    QString err;
    [[nodiscard]] bool ok() const { return started && code == 0; }
};

// No console window for children of this GUI application on Windows; a process group
// of their own elsewhere, so that a stop reaches the whole tree.
void configure_child(QProcess& process);
// The CLI writes UTF-8; Python and Windows tools use the system code page.
QString decode(const QByteArray& bytes);
ProcessOutput run_process(const QString& program, const QStringList& arguments, int timeout_ms = 30000);
} // namespace nl
