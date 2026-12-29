#include "process.hpp"

#include <QStringDecoder>

#ifdef Q_OS_WIN
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace nl {
void configure_child(QProcess& process) {
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier(
        [](QProcess::CreateProcessArguments* args) { args->flags |= CREATE_NO_WINDOW; });
#else
    process.setChildProcessModifier([] { ::setpgid(0, 0); });
#endif
}

QString decode(const QByteArray& bytes) {
    QStringDecoder utf8(QStringDecoder::Utf8);
    const QString text = utf8(bytes);
    return utf8.hasError() ? QString::fromLocal8Bit(bytes) : text;
}

ProcessOutput run_process(const QString& program, const QStringList& arguments, int timeout_ms) {
    ProcessOutput result;
    QProcess process;
    configure_child(process);
    process.start(program, arguments);
    if (!process.waitForStarted(10000)) return result;
    result.started = true;
    if (!process.waitForFinished(timeout_ms)) {
        process.kill();
        process.waitForFinished(2000);
        result.err = QStringLiteral("timed out");
        return result;
    }
    result.code = process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
    result.out = decode(process.readAllStandardOutput());
    result.err = decode(process.readAllStandardError());
    return result;
}
} // namespace nl
