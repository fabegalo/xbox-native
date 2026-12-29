// Publication of prepared sessions: saves survive, failures and interruptions lose nothing.
#include "sessions.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <cstdio>
#include <cstdlib>

namespace {
void check(bool ok, const char* what) {
    if (ok) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::exit(1);
}
void put(const QString& path, const QByteArray& data) {
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    check(file.open(QIODevice::WriteOnly) && file.write(data) == data.size(), "write");
}
QByteArray get(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("<missing>");
}
bool exists(const QString& path) { return QFileInfo::exists(path); }

const QString id = QStringLiteral("0123456789abcdef");

void prepare(const nl::SessionStore& store, const QByteArray& image, const QByteArray& cache) {
    const QString work = store.work(id);
    put(work + "/session/receipt.json", R"({"identity":{"image":")" + image + R"(","sdk":"r1","sources":{"host.c":"h1"}}})");
    put(work + "/session/state/Cache/loader", cache);
    put(work + "/session/state/Partition5.img", cache);
    put(work + "/session/state/user.bin", "probe");
    put(work + "/compile.log", "main");
    put(work + "/modules/abcdef0123456789/probe.log", "module");
}
} // namespace

int main() {
    const QTemporaryDir folder;
    const nl::SessionStore store(folder.path());
    const QHash<QString, QString> contract{{"host.c", "h1"}, {"other.c", "x"}};
    const QString state = store.session(id) + "/state", previous = store.folder(id) + "/previous";
    QString error;
    check(store.status(id, "a", contract, "r1").isEmpty() && store.state(id).isEmpty(), "nothing prepared");

    prepare(store, "a", "one");
    check(store.publish(id, &error), "first publication");
    check(!exists(store.work(id)) && get(state + "/user.bin") == "probe", "published session");
    check(get(store.logs(id) + "/compile.log") == "main" && get(store.logs(id) + "/abcdef01-probe.log") == "module", "logs kept");
    check(store.status(id, "a", contract, "r1") == "ready", "ready");
    check(store.status(id, "b", contract, "r1") == "stale", "another executable");
    check(store.status(id, "a", contract, "r2") == "stale", "another SDK");
    check(store.status(id, "a", {{"host.c", "h2"}}, "r1") == "stale", "another runtime");

    put(state + "/UDATA/4541005a/save", "progress");
    put(state + "/TitleData/slot", "progress");
    put(state + "/user.bin", "mine");
    put(store.work(id) + "/analyze.log", "broken");
    check(!store.publish(id, &error) && !error.isEmpty(), "an incomplete preparation is refused");
    store.discard(id);
    check(get(state + "/UDATA/4541005a/save") == "progress" && store.status(id, "a", contract, "r1") == "ready", "a failure keeps the session");

    prepare(store, "b", "two");
    check(store.publish(id, &error), "second publication");
    check(store.status(id, "b", contract, "r1") == "ready" && !exists(previous) && !exists(state + ".new"), "replaced");
    check(get(state + "/UDATA/4541005a/save") == "progress" && get(state + "/user.bin") == "mine", "saves adopted");
    check(get(state + "/TitleData/slot") == "progress", "title data adopted");
    check(get(state + "/Cache/loader") == "two" && get(state + "/Partition5.img") == "two", "fresh caches");

    // Interrupted after the old session moved away.
    check(QDir().rename(store.session(id), previous) && store.recover(id), "restore the old session");
    check(get(state + "/UDATA/4541005a/save") == "progress" && !exists(previous), "old session back");
    // Interrupted after the new session arrived, before its saves.
    prepare(store, "c", "three");
    check(QDir().rename(store.session(id), previous) && QDir().rename(store.work(id) + "/session", store.session(id)), "simulate");
    check(store.recover(id) && !exists(previous), "finish the publication");
    check(get(state + "/UDATA/4541005a/save") == "progress" && get(state + "/Cache/loader") == "three", "saves of the interrupted one");

    check(store.remove(id) && !exists(store.session(id)) && store.status(id, "c", contract, "r1").isEmpty(), "deleted");
    check(get(store.state(id) + "/UDATA/4541005a/save") == "progress" && !exists(store.state(id) + "/Partition5.img"), "deletion keeps only the saves");
    prepare(store, "d", "four");
    check(store.publish(id, &error), "prepared again");
    check(get(state + "/UDATA/4541005a/save") == "progress" && !exists(store.folder(id) + "/saves"), "saves restored");
    std::puts("sessions: passed");
}
