#include "launcher.hpp"

#include "console.hpp"
#include "content.hpp"
#include "process.hpp"

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QSaveFile>
#include <QStorageInfo>
#include <QSysInfo>

#include <algorithm>

#ifndef Q_OS_WIN
#include <csignal>
#include <sys/types.h>
#endif

namespace nl {
namespace {
constexpr int kLibrarySchema = 1;
constexpr int kScanLimit = 20000;
constexpr qint64 kBuildBytes = 2LL * 1024 * 1024 * 1024; // translated sources and objects, with a margin

qint64 now_ms() { return QDateTime::currentMSecsSinceEpoch(); }

QJsonObject read_json(const QString& path, bool* newer = nullptr, int schema = kLibrarySchema) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const auto object = QJsonDocument::fromJson(file.readAll()).object();
    if (newer) *newer = object.value(QStringLiteral("schema")).toInt(schema) > schema;
    return object;
}

bool write_json(const QString& path, const QJsonObject& object) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    file.write(QJsonDocument(object).toJson(QJsonDocument::Indented));
    return file.commit();
}

QString local_path(const QUrl& url) {
    if (url.isLocalFile()) return url.toLocalFile();
    return url.scheme().isEmpty() ? url.toString() : QString();
}
} // namespace

Launcher::Launcher(QString root, QString data_dir, QObject* parent)
    : QObject(parent), root_(std::move(root)), data_dir_(std::move(data_dir)), cli_data_(cli_data_dir(root_)),
      sessions_(QDir(cli_data_).filePath(QStringLiteral("sessions"))) {
    packaged_ = is_package(root_);
    games_ = std::make_unique<EntryFilterModel>(&model_);
    recent_ = std::make_unique<EntryFilterModel>(&model_);
    recent_->setSortMode(QStringLiteral("recent"));
    recent_->setLimit(12);
    firmware_ = std::make_unique<EntryFilterModel>(&model_);
    firmware_->setKind(QStringLiteral("firmware"));
    firmware_->setSortMode(QStringLiteral("usable"));
    pool_.setMaxThreadCount(2);
    save_timer_.setSingleShot(true);
    save_timer_.setInterval(400);
    connect(&save_timer_, &QTimer::timeout, this, &Launcher::save_now);
    kill_timer_.setSingleShot(true);
    kill_timer_.setInterval(5000);
    connect(&kill_timer_, &QTimer::timeout, this, [this] { kill_tree(true); });
}

Launcher::~Launcher() {
    *closing_ = true;
    cover_thread_.quit();
    cover_thread_.wait();
    pool_.waitForDone();
}

// ---------------------------------------------------------------- persistence

QString Launcher::data_file(const QString& name) const { return QDir(data_dir_).filePath(name); }

void Launcher::initialize() {
    QDir().mkpath(data_dir_);
    settings_ = read_json(data_file(QStringLiteral("settings.json")));
    emit settingsChanged(); // the window already exists with the defaults
    covers_ = new CoverCache(data_file(QStringLiteral("cache/xbox-covers")));
    covers_->setEnabled(downloadCovers());
    covers_->moveToThread(&cover_thread_);
    connect(&cover_thread_, &QThread::finished, covers_, &QObject::deleteLater);
    connect(covers_, &CoverCache::finished, this, [this](const QString& key, const QString& url) {
        const auto ids = cover_requests_.take(key);
        emit activityChanged();
        if (url.isEmpty()) return;
        for (const auto& id : ids) {
            const auto* row = model_.find(id);
            if (!row || CoverCache::key(*row) != key) continue;
            Entry entry = *row;
            entry.cover = find_cover(entry.path);
            if (entry.cover.isEmpty()) entry.cover = url;
            model_.upsert(entry);
            changed();
        }
    });
    cover_thread_.start();
    const auto library = read_json(data_file(QStringLiteral("library.json")), &readonly_);
    QVector<Entry> entries;
    QSet<QString> seen;
    for (const auto& value : library.value(QStringLiteral("entries")).toArray()) {
        Entry e = entry_from_json(value.toObject());
        if (e.path.isEmpty() || seen.contains(e.id)) continue;
        seen.insert(e.id);
        entries.push_back(e);
    }
    model_.reset(entries);
    for (const auto& e : model_.entries()) sessions_.recover(e.id);
    refresh_prepared();
    // First start: the project's own content folders, where the README puts files.
    if (!settings_.contains(QStringLiteral("folders"))) {
        QJsonArray folders;
        for (const auto& relative : seed_folders_ ? console::default_folders() : QStringList{}) {
            const QString folder = QDir(content_root()).filePath(relative);
            if (packaged_) QDir().mkpath(folder); // what `xbox-native init` creates
            if (QFileInfo(folder).isDir()) folders.push_back(QDir::cleanPath(folder));
        }
        settings_.insert(QStringLiteral("folders"), folders);
        save_settings();
    }
    loaded_ = true;
    emit loadedChanged();
    changed();
    checkToolchain();
    refresh_files();
    if (scanOnStart() && !folders().isEmpty()) scan(folders(), false);
}

void Launcher::flush() {
    if (save_timer_.isActive()) save_now();
    if (!process_) return;
    if (job_mode_ == QLatin1String("play")) return kill_tree(false);
    // Quitting cancels a preparation: do not leave its partial copy of the media behind.
    QProcess* process = process_;
    process->disconnect(this);
    kill_tree(true);
    process->waitForFinished(5000);
    process_ = nullptr;
    sessions_.discard(job_entry_);
}

void Launcher::schedule_save() { save_timer_.start(); }

void Launcher::save_now() {
    save_timer_.stop();
    if (readonly_) return;
    QJsonArray entries;
    for (const auto& e : model_.entries()) entries.push_back(to_json(e));
    if (!write_json(data_file(QStringLiteral("library.json")),
                    {{QStringLiteral("schema"), kLibrarySchema}, {QStringLiteral("entries"), entries}}))
        emit notify(QStringLiteral("error"), QStringLiteral("The library could not be saved"), data_file(QStringLiteral("library.json")), {});
}

void Launcher::save_settings() {
    settings_.insert(QStringLiteral("schema"), 1);
    write_json(data_file(QStringLiteral("settings.json")), settings_);
}

void Launcher::changed() {
    ++revision_;
    emit revisionChanged();
}

// ---------------------------------------------------------------- importing

void Launcher::importUrls(const QList<QUrl>& urls) {
    QStringList paths;
    for (const auto& url : urls)
        if (const auto path = local_path(url); !path.isEmpty()) paths << path;
    importPaths(paths);
}

void Launcher::importPaths(const QStringList& paths) {
    if (!paths.isEmpty()) scan(paths, true);
}

void Launcher::addFolder(const QUrl& url) {
    const QString folder = QDir::cleanPath(local_path(url));
    if (folder.isEmpty() || !QFileInfo(folder).isDir()) return;
    QStringList list = folders();
    if (!list.contains(folder, Qt::CaseInsensitive)) {
        list << folder;
        settings_.insert(QStringLiteral("folders"), QJsonArray::fromStringList(list));
        save_settings();
        emit settingsChanged();
    }
    scan({folder}, true);
}

void Launcher::removeFolder(const QString& folder) {
    QStringList list = folders();
    list.removeAll(folder);
    settings_.insert(QStringLiteral("folders"), QJsonArray::fromStringList(list));
    save_settings();
    emit settingsChanged();
}

void Launcher::rescan() {
    refresh_files();
    scan(folders(), true);
}

// Bounded recursive walk on a worker thread; the UI thread only applies results.
void Launcher::scan(const QStringList& paths, bool announce) {
    if (paths.isEmpty()) return;
    ++scans_;
    emit activityChanged();
    pool_.start([this, paths, announce] {
        QStringList files, rejected;
        for (const auto& path : paths) {
            const QFileInfo info(path);
            if (info.isFile()) {
                files << info.absoluteFilePath();
                continue;
            }
            if (!info.isDir()) {
                rejected << path;
                continue;
            }
            files << content::scan(path, kScanLimit);
        }
        QMetaObject::invokeMethod(this, [this, files, rejected, announce] {
            --scans_;
            emit activityChanged();
            add_files(files, rejected, announce);
        }, Qt::QueuedConnection);
    });
}

void Launcher::add_files(const QStringList& files, const QStringList& rejected, bool announce) {
    QStringList queue;
    int added = 0, known = 0;
    for (const auto& path : files) {
        const QFileInfo info(path);
        const QString id = entry_id(path);
        if (const Entry* existing = model_.find(id)) {
            ++known;
            if (existing->status == QLatin1String("missing") || existing->size != info.size() ||
                existing->modified != info.lastModified().toMSecsSinceEpoch())
                queue << id;
            continue;
        }
        Entry e;
        e.id = id;
        e.path = QDir::cleanPath(info.absoluteFilePath());
        e.title = info.completeBaseName();
        e.added = now_ms();
        e.size = info.size();
        e.modified = info.lastModified().toMSecsSinceEpoch();
        model_.upsert(e);
        if (announce && !content::scannable(path)) transient_.insert(id);
        queue << id;
        ++added;
    }
    if (announce) {
        if (added > 0)
            emit notify(QStringLiteral("success"), QStringLiteral("Added %1 item(s) to the library"),
                        QStringLiteral("Files stay where they are; they are being identified now."), QString::number(added));
        else if (known > 0)
            emit notify(QStringLiteral("info"), QStringLiteral("Already in your library"),
                        QStringLiteral("Changed files are identified again."), {});
        else
            emit notify(QStringLiteral("warning"), QStringLiteral("Nothing to add"),
                        rejected.isEmpty() ? QStringLiteral("No supported files were found.") : rejected.join(QLatin1Char('\n')), {});
    }
    if (added > 0) {
        changed();
        schedule_save();
    }
    queue_probe(queue);
}

void Launcher::queue_cover(const Entry& entry) {
    if (!entry.cover.isEmpty()) return;
    const auto key = CoverCache::key(entry);
    if (key.isEmpty()) return;
    auto& ids = cover_requests_[key];
    const bool first = ids.isEmpty();
    ids.insert(entry.id);
    if (!first) return;
    QMetaObject::invokeMethod(covers_, [cache = covers_, key] { cache->request(key); });
    emit activityChanged();
}

// Files that vanished become "missing"; changed ones are identified again.
void Launcher::refresh_files() {
    QStringList queue;
    for (Entry e : model_.entries()) {
        const QFileInfo info(e.path);
        if (!info.isFile()) {
            if (e.status != QLatin1String("missing")) {
                e.status = QStringLiteral("missing");
                model_.upsert(e);
            }
            continue;
        }
        const QString cover = find_cover(e.path);
        if (cover != e.cover) {
            e.cover = cover;
            model_.upsert(e);
        }
        if (e.status == QLatin1String("pending") || e.status == QLatin1String("missing") || e.size != info.size() ||
            e.modified != info.lastModified().toMSecsSinceEpoch())
            queue << e.id;
        else queue_cover(e);
    }
    changed();
    queue_probe(queue);
}

void Launcher::reidentify(const QString& id) { queue_probe({id}); }

// ---------------------------------------------------------------- identification

void Launcher::queue_probe(const QStringList& ids) {
    for (const auto& id : ids) {
        if (probe_pending_.contains(id)) continue;
        const Entry* e = model_.find(id);
        if (!e) continue;
        probe_pending_.insert(id);
        probe_queue_ << e->path;
        if (e->status != QLatin1String("pending")) {
            Entry copy = *e;
            copy.status = QStringLiteral("pending");
            model_.upsert(copy);
        }
    }
    emit activityChanged();
    pump_probes();
}

void Launcher::pump_probes() {
    if (probing_ || probe_queue_.isEmpty() || !toolchain_.checked) return;
    probing_ = true;
    const QString path = probe_queue_.takeFirst(), cli = toolchain_.cli;
    pool_.start([this, path, cli, closing = closing_] {
        const auto record = *closing ? QJsonObject{} : content::identify(path, cli);
        QMetaObject::invokeMethod(this, [this, path, record] {
            probing_ = false;
            apply_record(path, record);
            pump_probes();
        }, Qt::QueuedConnection);
    });
}

void Launcher::apply_record(const QString& path, const QJsonObject& record) {
    if (record.isEmpty()) return;
    const QString id = entry_id(path);
    probe_pending_.remove(id);
    emit activityChanged();
    const Entry* found = model_.find(id);
    if (!found) return;
    Entry e = *found;
    apply_probe(e, record);
    const QFileInfo info(e.path);
    e.size = info.size();
    e.modified = info.lastModified().toMSecsSinceEpoch();
    e.cover = find_cover(e.path);
    if (transient_.remove(id) && e.status == QLatin1String("invalid")) {
        model_.remove(id);
        emit notify(QStringLiteral("warning"), QStringLiteral("%1 was not recognized"), e.error, info.fileName());
    } else {
        model_.upsert(e);
        queue_cover(e);
        refresh_prepared(id);
    }
    changed();
    schedule_save();
}

// Receipts are read when something may have changed, not for every action query.
void Launcher::refresh_prepared(const QString& only) {
    for (Entry e : model_.entries()) {
        if (!only.isEmpty() && e.id != only) continue;
        const QString status = sessions_.status(e.id, e.sha256, toolchain_.contract, toolchain_.sdk);
        if (status.isEmpty()) prepared_.remove(e.id);
        else prepared_.insert(e.id, status);
        const qint64 at = status == QLatin1String("ready") ? sessions_.preparedAt(e.id) : 0;
        if (at != e.preparedAt) {
            e.preparedAt = at;
            model_.upsert(e);
        }
    }
}

// ---------------------------------------------------------------- library edits

void Launcher::removeEntry(const QString& id) {
    if (jobRunning() && job_entry_ == id) return;
    if (model_.remove(id)) {
        emit entryRemoved(id);
        changed();
        schedule_save();
    }
}

void Launcher::setFavorite(const QString& id, bool favorite) {
    if (const Entry* e = model_.find(id)) {
        Entry copy = *e;
        copy.favorite = favorite;
        model_.upsert(copy);
        changed();
        schedule_save();
    }
}

void Launcher::renameEntry(const QString& id, const QString& title) {
    if (const Entry* e = model_.find(id)) {
        Entry copy = *e;
        copy.customTitle = title.trimmed() == e->title ? QString() : title.trimmed();
        model_.upsert(copy);
        changed();
        schedule_save();
    }
}

QVariantMap Launcher::entry(const QString& id) const {
    const Entry* e = model_.find(id);
    return e ? e->toMap() : QVariantMap{};
}

void Launcher::setActiveFirmware(const QString& role, const QString& id) {
    auto active = settings_.value(QStringLiteral("activeFirmware")).toObject();
    active.insert(role, id);
    settings_.insert(QStringLiteral("activeFirmware"), active);
    save_settings();
    changed();
}

// ---------------------------------------------------------------- state for the UI

QVariantMap Launcher::brand() const { return console::brand(); }
QString Launcher::version() const { return QStringLiteral(LAUNCHER_VERSION); }
QString Launcher::platformName() const {
    return QSysInfo::prettyProductName() + QStringLiteral(" · ") + QSysInfo::currentCpuArchitecture();
}
bool Launcher::hostSupported() const { return console::host_supported(); }
QStringList Launcher::fileFilters() const { return console::file_filters(); }
QString Launcher::monoFamily() const {
    static const QString family = [] {
        const QStringList preferred{QStringLiteral("Cascadia Mono"), QStringLiteral("JetBrains Mono"), QStringLiteral("SF Mono"),
                                    QStringLiteral("Menlo"), QStringLiteral("Consolas"), QStringLiteral("DejaVu Sans Mono")};
        const QStringList available = QFontDatabase::families();
        for (const auto& name : preferred)
            if (available.contains(name)) return name;
        return QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
    }();
    return family;
}

int Launcher::gameCount() const {
    int n = 0;
    for (const auto& e : model_.entries()) n += e.kind == QLatin1String("game");
    return n;
}
int Launcher::readyCount() const {
    int n = 0;
    for (const auto& e : model_.entries()) n += e.kind == QLatin1String("game") && e.ready();
    return n;
}
int Launcher::preparedCount() const {
    int n = 0;
    for (const auto& e : model_.entries()) n += e.kind == QLatin1String("game") && e.preparedAt > 0;
    return n;
}
int Launcher::attentionCount() const {
    int n = 0;
    for (const auto& e : model_.entries())
        n += e.kind == QLatin1String("game") && !e.ready() && e.status != QLatin1String("pending");
    return n;
}
int Launcher::favoriteCount() const {
    int n = 0;
    for (const auto& e : model_.entries()) n += e.kind == QLatin1String("game") && e.favorite;
    return n;
}

QVariantList Launcher::firmwareSlots() const {
    return console::firmware_slots(model_.entries(), settings_.value(QStringLiteral("activeFirmware")).toObject().toVariantMap(), content_root());
}

bool Launcher::firmwareReady() const {
    for (const auto& slot : firmwareSlots())
        if (!slot.toMap().value(QStringLiteral("ready")).toBool() && !slot.toMap().value(QStringLiteral("optional")).toBool())
            return false;
    return true;
}

QVariantMap Launcher::lastPlayed() const {
    const Entry* best = nullptr;
    for (const auto& e : model_.entries())
        if (e.kind == QLatin1String("game") && e.lastPlayed > 0 && (!best || e.lastPlayed > best->lastPlayed)) best = &e;
    return best ? best->toMap() : QVariantMap{};
}

QVariantMap Launcher::toolchain() const { return toolchain_.toMap(); }

QVariantMap Launcher::actions(const QString& id) const {
    const QString prepared = prepared_.value(id);
    const auto result = [&prepared](bool can_prepare, bool can_play, const QString& reason) {
        return QVariantMap{{QStringLiteral("canPrepare"), can_prepare}, {QStringLiteral("canPlay"), can_play},
                           {QStringLiteral("prepared"), prepared}, {QStringLiteral("reason"), reason}};
    };
    const auto blocked = [&result](const QString& reason) { return result(false, false, reason); };
    const Entry* e = model_.find(id);
    if (!e) return blocked(QStringLiteral("Not in the library"));
    if (jobRunning() && job_entry_ == id) return blocked(job_mode_ == QLatin1String("play") ? QStringLiteral("The session is running")
                                                                                             : QStringLiteral("Preparing now"));
    if (e->status == QLatin1String("pending")) return blocked(QStringLiteral("Still being identified"));
    if (e->status == QLatin1String("missing")) return blocked(QStringLiteral("The file is missing: reconnect its drive or remove the entry"));
    if (e->status == QLatin1String("invalid")) return blocked(QStringLiteral("The file was not recognized by the importer"));
    if (e->status == QLatin1String("unsupported")) return blocked(QStringLiteral("This file cannot be prepared on its own"));
    if (const QString never = console::unpreparable(*e); !never.isEmpty()) return blocked(never);
    if (!console::host_supported())
        return blocked(QStringLiteral("Preparation and sessions currently require Windows x64"));
    if (!toolchain_.checked || toolchain_checking_) return blocked(QStringLiteral("Checking tools…"));
    if (!toolchain_.toolsReady) return blocked(toolchain_.problem);
    if (jobRunning()) return blocked(QStringLiteral("Another job is running"));
    return result(true, true, {});
}

// ---------------------------------------------------------------- toolchain

void Launcher::checkToolchain() {
    if (toolchain_checking_) {
        toolchain_recheck_ = true;
        return;
    }
    toolchain_checking_ = true;
    emit toolchainChanged();
    emit activityChanged();
    pool_.start([this, root = root_] {
        const Toolchain result = detect_toolchain(root);
        QMetaObject::invokeMethod(this, [this, result] {
            toolchain_ = result;
            toolchain_checking_ = false;
            refresh_prepared();
            emit toolchainChanged();
            emit activityChanged();
            changed();
            if (toolchain_recheck_) {
                toolchain_recheck_ = false;
                checkToolchain();
                return;
            }
            // Entries that could not be identified without the CLI get another try.
            QStringList retry;
            for (const auto& e : model_.entries())
                if (e.status == QLatin1String("pending") || (e.status == QLatin1String("invalid") && e.details.isEmpty() &&
                                                             e.error.contains(QLatin1String("CLI"))))
                    retry << e.id;
            queue_probe(retry);
            pump_probes();
        }, Qt::QueuedConnection);
    });
}

// ---------------------------------------------------------------- saves

QVariantMap Launcher::saveData(const QString& id) const {
    const QString state = sessions_.state(id);
    qint64 size = 0, modified = 0;
    // Where the runtime's path rules put what a title saves (E:/UDATA, E:/TDATA, T: and U:).
    const QStringList folders{QStringLiteral("UDATA"), QStringLiteral("TDATA"), QStringLiteral("TitleData"), QStringLiteral("UserData")};
    for (const auto& name : state.isEmpty() ? QStringList{} : folders) {
        QDirIterator it(QDir(state).filePath(name), QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const auto file = it.nextFileInfo();
            size += file.size();
            modified = std::max(modified, file.lastModified().toMSecsSinceEpoch());
        }
    }
    return {{QStringLiteral("available"), modified > 0},
            {QStringLiteral("path"), QDir::toNativeSeparators(state)},
            {QStringLiteral("size"), static_cast<double>(size)},
            {QStringLiteral("modified"), static_cast<double>(modified)}};
}

bool Launcher::deletePreparation(const QString& id) {
    if (jobRunning()) return false;
    const bool removed = sessions_.remove(id);
    refresh_prepared(id);
    if (removed) emit notify(QStringLiteral("success"), QStringLiteral("Preparation deleted"), QStringLiteral("Its saves were kept for the next preparation."), {});
    else emit notify(QStringLiteral("error"), QStringLiteral("The preparation could not be deleted"), QDir::toNativeSeparators(sessions_.folder(id)), {});
    changed();
    schedule_save();
    return removed;
}

// ---------------------------------------------------------------- jobs

bool Launcher::prepare(const QString& id) { return start_job(id, QStringLiteral("prepare")); }

// Starts the published session; without a valid one, prepares first.
bool Launcher::play(const QString& id) {
    if (prepared_.value(id) == QLatin1String("ready")) return start_job(id, QStringLiteral("play"));
    return start_job(id, QStringLiteral("prepare"), true);
}

QString Launcher::jobLogs() const {
    const QString folder = sessions_.logs(job_entry_);
    return job_mode_ == QLatin1String("prepare") && !job_entry_.isEmpty() && QFileInfo(folder).isDir() ? folder : QString();
}

bool Launcher::start_job(const QString& id, const QString& mode, bool then_play) {
    const auto refuse = [this](const QString& reason, const QString& arg = {}) {
        if (arg.isEmpty()) emit notify(QStringLiteral("warning"), QStringLiteral("Cannot start"), reason, {});
        else emit notify(QStringLiteral("warning"), reason, {}, arg);
        return false;
    };
    const auto state = actions(id);
    const bool playing = mode == QLatin1String("play");
    const Entry* e = model_.find(id);
    if (!e || !state.value(playing ? QStringLiteral("canPlay") : QStringLiteral("canPrepare")).toBool())
        return refuse(state.value(QStringLiteral("reason")).toString());

    QStringList arguments;
    const bool dashboard = e->role == QLatin1String("dashboard");
    if (playing) {
        arguments = {QStringLiteral("run"), QDir::toNativeSeparators(sessions_.session(id))};
        if (const QString disc = trayDisc(); dashboard && !disc.isEmpty())
            arguments << QStringLiteral("--disc") << QDir::toNativeSeparators(sessions_.session(disc));
    } else {
        sessions_.discard(id); // left by an interrupted preparation
        const QString folder = sessions_.folder(id);
        if (!QDir().mkpath(folder) || QFileInfo::exists(sessions_.work(id)))
            return refuse(QStringLiteral("The preparation folder cannot be written"));
        const qint64 needed = content::media_bytes(e->path) + kBuildBytes, available = QStorageInfo(folder).bytesAvailable();
        if (available >= 0 && available < needed)
            return refuse(QStringLiteral("Not enough free space: preparing this title needs about %1"), formatSize(static_cast<double>(needed)));
        arguments = {QStringLiteral("prepare"), QDir::toNativeSeparators(e->path), QDir::toNativeSeparators(sessions_.work(id)),
                     QStringLiteral("--seconds"), QString::number(probeSeconds())};
    }

    auto* process = new QProcess(this);
    process_ = process;
    configure_child(*process);
    process->setWorkingDirectory(QFileInfo(toolchain_.cli).absolutePath());
    process->setProcessChannelMode(QProcess::MergedChannels);
    connect(process, &QProcess::readyReadStandardOutput, this, &Launcher::on_job_output);
    connect(process, &QProcess::finished, this, &Launcher::on_job_finished);
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart && process == process_) {
            job_last_error_ = QStringLiteral("The xbox-native CLI could not be started");
            on_job_finished(-1, QProcess::CrashExit);
        }
    });

    job_entry_ = id;
    job_title_ = e->displayTitle();
    job_mode_ = mode;
    job_state_ = QStringLiteral("running");
    job_stage_ = console::initial_stage(mode);
    job_message_.clear();
    job_last_error_.clear();
    job_module_ = 0;
    job_started_ = now_ms();
    job_finished_ = 0;
    job_stopping_ = job_drive_busy_ = job_disc_running_ = false;
    job_has_drive_ = playing && dashboard;
    job_disc_.clear();
    job_next_disc_ = job_has_drive_ ? trayDisc() : QString();
    job_then_play_ = then_play;
    job_buffer_.clear();
    job_visible_ = true;
    log_.clear();
    QStringList shown = arguments;
    for (auto& argument : shown)
        if (argument.contains(QLatin1Char(' '))) argument = QLatin1Char('"') + argument + QLatin1Char('"');
    log_.append(QStringLiteral("$ xbox-native ") + shown.join(QLatin1Char(' ')));

    if (playing) {
        Entry copy = *e;
        copy.lastPlayed = now_ms();
        ++copy.playCount;
        model_.upsert(copy);
        schedule_save();
    }
    process->start(toolchain_.cli, arguments);
    emit jobChanged();
    changed();
    return true;
}

void Launcher::on_job_output() {
    if (!process_) return;
    job_buffer_ += process_->readAllStandardOutput();
    bool updated = false;
    qsizetype newline;
    while ((newline = job_buffer_.indexOf('\n')) >= 0) {
        const QString line = decode(job_buffer_.left(newline)).remove(QLatin1Char('\r'));
        job_buffer_.remove(0, newline + 1);
        if (line.trimmed().isEmpty()) continue;
        log_.append(line);
        job_last_error_ = line; // the CLI ends with the reason when it fails
        updated |= follow_drive(line);
        QString stage = console::stage(line, job_mode_);
        if (stage.isEmpty()) continue;
        if (line == QLatin1String("parse")) ++job_module_;
        if (stage == QLatin1String("Running") && job_has_drive_)
            stage = job_disc_running_ ? QStringLiteral("Running the disc in the drive") : QStringLiteral("Running the dashboard");
        job_stage_ = stage;
        updated = true;
    }
    if (updated) emit jobChanged();
}

// src/aot/drive.py and handoff.py report the drive and the executable they start.
bool Launcher::follow_drive(const QString& line) {
    if (!job_has_drive_) return false;
    if (line.startsWith(QLatin1String("Console image: "))) {
        job_disc_running_ = line.contains(QLatin1String("\\Device\\CdRom0\\"), Qt::CaseInsensitive);
        return false;
    }
    const QString refused = QStringLiteral("Disc not inserted: ");
    if (line == QLatin1String("Drive: loaded")) {
        job_disc_ = job_next_disc_;
    } else if (line == QLatin1String("Drive: open")) {
        job_disc_.clear();
    } else if (line.startsWith(refused)) {
        job_next_disc_ = job_disc_;
        emit notify(QStringLiteral("error"), QStringLiteral("The disc was not inserted"), line.mid(refused.size()), {});
    } else {
        return false;
    }
    job_drive_busy_ = job_disc_ != job_next_disc_;
    return true;
}

bool Launcher::changeDisc(const QString& id) {
    if (!jobHasDrive() || job_drive_busy_ || id == job_disc_) return false;
    QByteArray request = "eject\n";
    if (!id.isEmpty()) {
        if (prepared_.value(id) != QLatin1String("ready")) return false;
        request = "insert " + QDir::toNativeSeparators(sessions_.session(id)).toUtf8() + '\n';
    }
    if (process_->write(request) != request.size()) return false;
    job_next_disc_ = id;
    job_drive_busy_ = true;
    emit jobChanged();
    return true;
}

void Launcher::on_job_finished(int code, QProcess::ExitStatus status) {
    if (!process_) return;
    if (process_->state() == QProcess::NotRunning) job_buffer_ += process_->readAllStandardOutput() + '\n';
    on_job_output();
    kill_timer_.stop();
    process_->deleteLater();
    process_ = nullptr;
    job_has_drive_ = job_drive_busy_ = false;
    log_.append(QStringLiteral("# exit code %1").arg(code));
    const bool ok = status == QProcess::NormalExit && code == 0;
    if (job_mode_ == QLatin1String("play")) {
        if (job_stopping_) return finish_job(QStringLiteral("stopped"), QStringLiteral("The session was closed"));
        if (ok) return finish_job(QStringLiteral("ok"), QStringLiteral("The session ended normally"));
        // src/aot/host.c: 32 and 33 report a jump to code that was not translated.
        if (code == 32 || code == 33)
            return finish_job(QStringLiteral("aot-miss"),
                              QStringLiteral("The session reached code that preparation did not discover. A longer probe (Settings) may include it when you prepare again."));
        return finish_job(QStringLiteral("failed"), job_last_error_.isEmpty() ? QStringLiteral("Exited with code %1").arg(code) : job_last_error_);
    }
    // Moving and deleting gigabytes stays off the UI thread; the job ends when it is done.
    job_publishing_ = true;
    job_stage_ = ok && !job_stopping_ ? QStringLiteral("Saving the preparation") : QStringLiteral("Removing the partial preparation");
    emit jobChanged();
    pool_.start([this, id = job_entry_, publish = ok && !job_stopping_, store = sessions_] {
        QString error;
        const bool published = publish && store.publish(id, &error);
        if (!published) store.discard(id);
        QMetaObject::invokeMethod(this, [this, publish, published, error] {
            job_publishing_ = false;
            if (published) return finish_job(QStringLiteral("ok"), QStringLiteral("Prepared for this computer"));
            if (job_stopping_) return finish_job(QStringLiteral("stopped"), QStringLiteral("Preparation was cancelled"));
            // The logs moved: name the failed step, not the deleted path.
            finish_job(QStringLiteral("failed"), publish ? error : job_last_error_.section(QStringLiteral("; see "), 0, 0));
        }, Qt::QueuedConnection);
    });
}

void Launcher::finish_job(const QString& result, const QString& message) {
    const bool playing = job_mode_ == QLatin1String("play");
    job_finished_ = now_ms();
    job_state_ = result == QLatin1String("ok") ? QStringLiteral("succeeded") : result;
    job_message_ = message;
    if (result == QLatin1String("ok")) job_stage_ = playing ? QStringLiteral("Session ended") : QStringLiteral("Prepared");
    refresh_prepared(job_entry_);
    if (const Entry* e = model_.find(job_entry_)) {
        Entry copy = *e;
        copy.lastResult = result;
        model_.upsert(copy);
        schedule_save();
    }
    emit notify(result == QLatin1String("ok") ? QStringLiteral("success")
                : result == QLatin1String("failed") ? QStringLiteral("error") : QStringLiteral("warning"), job_title_, job_message_, {});
    emit jobChanged();
    changed();
    if (result == QLatin1String("ok") && !playing && job_then_play_) play(job_entry_);
}

void Launcher::stopJob() {
    if (!process_ || job_stopping_) return; // a finished preparation is published to the end
    job_stopping_ = true;
    job_stage_ = QStringLiteral("Stopping…");
    emit jobChanged();
    // Compilers and probes have nothing to save; a session's window is asked to close first.
    kill_tree(job_mode_ != QLatin1String("play"));
    kill_timer_.start();
}

// Windows: taskkill without /F asks each window of the tree to close, so the
// title can finish writing its saves; /F follows after a grace period.
void Launcher::kill_tree(bool force) {
    if (!process_) return;
    const qint64 pid = process_->processId();
    if (pid <= 0) return;
#ifdef Q_OS_WIN
    QStringList arguments{QStringLiteral("/PID"), QString::number(pid), QStringLiteral("/T")};
    if (force) arguments << QStringLiteral("/F");
    QProcess killer;
    configure_child(killer);
    killer.start(QStringLiteral("taskkill"), arguments);
    killer.waitForFinished(5000);
    if (force && process_) process_->kill();
#else
    ::kill(-static_cast<pid_t>(pid), force ? SIGKILL : SIGTERM);
#endif
}

void Launcher::dismissJob() {
    if (jobRunning()) return;
    job_visible_ = false;
    emit jobChanged();
}

// ---------------------------------------------------------------- settings

QString Launcher::language() const { return settings_.value(QStringLiteral("language")).toString(QStringLiteral("auto")); }
void Launcher::setLanguage(const QString& v) {
    if (v == language()) return;
    settings_.insert(QStringLiteral("language"), v);
    save_settings();
    emit settingsChanged();
}
QString Launcher::libraryView() const { return settings_.value(QStringLiteral("libraryView")).toString(QStringLiteral("grid")); }
void Launcher::setLibraryView(const QString& v) {
    if (v == libraryView()) return;
    settings_.insert(QStringLiteral("libraryView"), v);
    save_settings();
    emit settingsChanged();
}
QString Launcher::librarySort() const { return settings_.value(QStringLiteral("librarySort")).toString(QStringLiteral("title")); }
void Launcher::setLibrarySort(const QString& v) {
    if (v == librarySort()) return;
    settings_.insert(QStringLiteral("librarySort"), v);
    save_settings();
    emit settingsChanged();
}
bool Launcher::reduceMotion() const { return settings_.value(QStringLiteral("reduceMotion")).toBool(false); }
void Launcher::setReduceMotion(bool v) {
    settings_.insert(QStringLiteral("reduceMotion"), v);
    save_settings();
    emit settingsChanged();
}
bool Launcher::downloadCovers() const {
    return settings_.value(QStringLiteral("downloadCovers")).toBool(true);
}
void Launcher::setDownloadCovers(bool enabled) {
    if (enabled == downloadCovers()) return;
    settings_.insert(QStringLiteral("downloadCovers"), enabled);
    save_settings();
    emit settingsChanged();
    QMetaObject::invokeMethod(covers_, [cache = covers_, enabled] { cache->setEnabled(enabled); });
    if (enabled) for (const auto& entry : model_.entries()) queue_cover(entry);
}
bool Launcher::scanOnStart() const { return settings_.value(QStringLiteral("scanOnStart")).toBool(true); }
void Launcher::setScanOnStart(bool v) {
    settings_.insert(QStringLiteral("scanOnStart"), v);
    save_settings();
    emit settingsChanged();
}
int Launcher::probeSeconds() const { return qBound(5, settings_.value(QStringLiteral("probeSeconds")).toInt(18), 60); }
void Launcher::setProbeSeconds(int v) {
    if (v == probeSeconds()) return;
    settings_.insert(QStringLiteral("probeSeconds"), v);
    save_settings();
    emit settingsChanged();
}
QString Launcher::trayDisc() const {
    const QString id = settings_.value(QStringLiteral("trayDisc")).toString();
    const Entry* e = model_.find(id);
    return e && e->kind == QLatin1String("game") && prepared_.value(id) == QLatin1String("ready") ? id : QString();
}
void Launcher::setTrayDisc(const QString& id) {
    settings_.insert(QStringLiteral("trayDisc"), id);
    save_settings();
    emit settingsChanged();
}
QVariantList Launcher::trayDiscs() const {
    QVariantList list;
    for (const auto& e : model_.entries()) {
        const QString file = QFileInfo(e.path).fileName().toLower();
        if (e.kind == QLatin1String("game") && prepared_.value(e.id) == QLatin1String("ready") &&
            (file.endsWith(QLatin1String(".iso")) || file == QLatin1String("default.xbe")))
            list.push_back(QVariantMap{{QStringLiteral("key"), e.id}, {QStringLiteral("label"), e.displayTitle()}});
    }
    return list;
}
QStringList Launcher::folders() const {
    QStringList list;
    for (const auto& value : settings_.value(QStringLiteral("folders")).toArray()) list << QDir::toNativeSeparators(value.toString());
    return list;
}

// ---------------------------------------------------------------- helpers

void Launcher::openFolder(const QString& path) const {
    // The README's content folders are created on request, inside the content root only.
    if (!QFileInfo::exists(path) && QDir::cleanPath(QDir::fromNativeSeparators(path)).startsWith(QDir::cleanPath(content_root()) + QLatin1Char('/')))
        QDir().mkpath(path);
    const QFileInfo info(path);
#ifdef Q_OS_WIN
    if (info.isFile()) {
        QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,"), QDir::toNativeSeparators(info.absoluteFilePath())});
        return;
    }
#endif
    QDesktopServices::openUrl(QUrl::fromLocalFile(info.isFile() ? info.absolutePath() : info.absoluteFilePath()));
}
void Launcher::openUrl(const QString& url) const { QDesktopServices::openUrl(QUrl(url)); }
void Launcher::openProjectFile(const QString& relative) const {
    QDesktopServices::openUrl(QUrl::fromLocalFile(QDir(root_).filePath(relative)));
}
void Launcher::copyText(const QString& text) const { QGuiApplication::clipboard()->setText(text); }

// ---------------------------------------------------------------- package

bool is_package(const QString& root) { return QFileInfo::exists(QDir(root).filePath(QStringLiteral("package.json"))); }

// XBOX_LAUNCHER_HOME keeps the UI tests' sessions out of the checkout's .local.
QString cli_data_dir(const QString& root) {
    const QString chosen = qEnvironmentVariable("XBOX_LAUNCHER_HOME");
    return chosen.isEmpty() ? QDir(root).filePath(QStringLiteral(".local")) : QDir(chosen).absolutePath();
}

QString Launcher::formatSize(double bytes) const {
    const QLocale locale = language() == QLatin1String("pt-BR") ? QLocale(QLocale::Portuguese, QLocale::Brazil) : QLocale();
    return locale.formattedDataSize(static_cast<qint64>(bytes), 1, QLocale::DataSizeTraditionalFormat);
}
QString Launcher::formatDate(double ms) const {
    if (ms <= 0) return {};
    const QLocale locale = language() == QLatin1String("pt-BR") ? QLocale(QLocale::Portuguese, QLocale::Brazil)
                         : language() == QLatin1String("en") ? QLocale(QLocale::English, QLocale::UnitedStates) : QLocale();
    return locale.toString(QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(ms)), QLocale::ShortFormat);
}
QString Launcher::formatDuration(double ms) const {
    const qint64 seconds = static_cast<qint64>(ms / 1000);
    return seconds >= 3600 ? QStringLiteral("%1:%2:%3").arg(seconds / 3600).arg(seconds / 60 % 60, 2, 10, QLatin1Char('0')).arg(seconds % 60, 2, 10, QLatin1Char('0'))
                           : QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
}
} // namespace nl
