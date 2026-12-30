#pragma once
// The backend exposed to QML as the Launcher singleton. It keeps a library of
// references (originals are never copied or modified), identifies files with the
// project's own CLI and runs one CLI job at a time: offline preparation or a native
// session. It never decodes, translates or executes guest code itself.
#include "cover_cache.hpp"
#include "entry_model.hpp"
#include "log_model.hpp"
#include "sessions.hpp"
#include "toolchain.hpp"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <atomic>
#include <memory>

namespace nl {
// A Windows package (package.json beside the launcher) is extracted to a writable folder and,
// like a checkout, keeps its data (library, prepared sessions with their saves) in <root>/.local.
bool is_package(const QString& root);
QString cli_data_dir(const QString& root);

class Launcher : public QObject {
    Q_OBJECT
    Q_PROPERTY(nl::EntryFilterModel* games READ games CONSTANT)
    Q_PROPERTY(nl::EntryFilterModel* recentGames READ recentGames CONSTANT)
    Q_PROPERTY(nl::EntryFilterModel* firmware READ firmware CONSTANT)
    Q_PROPERTY(nl::LogModel* jobLog READ jobLog CONSTANT)
    Q_PROPERTY(QVariantMap brand READ brand CONSTANT)
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QString root READ root CONSTANT)
    Q_PROPERTY(QString dataDir READ dataDir CONSTANT)
    Q_PROPERTY(QString cliDataDir READ cliDataDir CONSTANT)
    Q_PROPERTY(bool packaged READ packaged CONSTANT)
    Q_PROPERTY(QString platformName READ platformName CONSTANT)
    Q_PROPERTY(bool hostSupported READ hostSupported CONSTANT)
    Q_PROPERTY(QStringList fileFilters READ fileFilters CONSTANT)
    Q_PROPERTY(QString monoFamily READ monoFamily CONSTANT)
    Q_PROPERTY(bool loaded READ loaded NOTIFY loadedChanged)
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    Q_PROPERTY(int pendingTasks READ pendingTasks NOTIFY activityChanged)
    Q_PROPERTY(int probeCount READ probeCount NOTIFY activityChanged)
    Q_PROPERTY(int scanCount READ scanCount NOTIFY activityChanged)
    Q_PROPERTY(int gameCount READ gameCount NOTIFY revisionChanged)
    Q_PROPERTY(int readyCount READ readyCount NOTIFY revisionChanged)
    Q_PROPERTY(int preparedCount READ preparedCount NOTIFY revisionChanged)
    Q_PROPERTY(int attentionCount READ attentionCount NOTIFY revisionChanged)
    Q_PROPERTY(int favoriteCount READ favoriteCount NOTIFY revisionChanged)
    Q_PROPERTY(QVariantList firmwareSlots READ firmwareSlots NOTIFY revisionChanged)
    Q_PROPERTY(bool firmwareReady READ firmwareReady NOTIFY revisionChanged)
    Q_PROPERTY(QVariantMap lastPlayed READ lastPlayed NOTIFY revisionChanged)
    Q_PROPERTY(QVariantMap toolchain READ toolchain NOTIFY toolchainChanged)
    Q_PROPERTY(bool toolchainChecking READ toolchainChecking NOTIFY toolchainChanged)
    // Job: one preparation or session at a time.
    Q_PROPERTY(bool jobVisible READ jobVisible NOTIFY jobChanged)
    Q_PROPERTY(bool jobRunning READ jobRunning NOTIFY jobChanged)
    Q_PROPERTY(QString jobEntryId READ jobEntryId NOTIFY jobChanged)
    Q_PROPERTY(QString jobTitle READ jobTitle NOTIFY jobChanged)
    Q_PROPERTY(QString jobMode READ jobMode NOTIFY jobChanged)
    Q_PROPERTY(QString jobState READ jobState NOTIFY jobChanged)
    Q_PROPERTY(QString jobStage READ jobStage NOTIFY jobChanged)
    Q_PROPERTY(QString jobMessage READ jobMessage NOTIFY jobChanged)
    // Executables of the title translated so far (1 = the main one).
    Q_PROPERTY(int jobModule READ jobModule NOTIFY jobChanged)
    Q_PROPERTY(QString jobLogs READ jobLogs NOTIFY jobChanged)
    // The console's drive while a dashboard session runs: the disc in it or going in, or empty.
    Q_PROPERTY(bool jobHasDrive READ jobHasDrive NOTIFY jobChanged)
    Q_PROPERTY(bool jobDriveBusy READ jobDriveBusy NOTIFY jobChanged)
    Q_PROPERTY(QString jobDisc READ jobDisc NOTIFY jobChanged)
    Q_PROPERTY(double jobStartedAt READ jobStartedAt NOTIFY jobChanged)
    Q_PROPERTY(double jobFinishedAt READ jobFinishedAt NOTIFY jobChanged)
    // Settings
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY settingsChanged)
    Q_PROPERTY(QString libraryView READ libraryView WRITE setLibraryView NOTIFY settingsChanged)
    Q_PROPERTY(QString librarySort READ librarySort WRITE setLibrarySort NOTIFY settingsChanged)
    Q_PROPERTY(bool reduceMotion READ reduceMotion WRITE setReduceMotion NOTIFY settingsChanged)
    Q_PROPERTY(bool downloadCovers READ downloadCovers WRITE setDownloadCovers NOTIFY settingsChanged)
    Q_PROPERTY(int coverCount READ coverCount NOTIFY activityChanged)
    Q_PROPERTY(bool scanOnStart READ scanOnStart WRITE setScanOnStart NOTIFY settingsChanged)
    Q_PROPERTY(int probeSeconds READ probeSeconds WRITE setProbeSeconds NOTIFY settingsChanged)
    Q_PROPERTY(QString trayDisc READ trayDisc WRITE setTrayDisc NOTIFY settingsChanged)
    Q_PROPERTY(QVariantList trayDiscs READ trayDiscs NOTIFY revisionChanged)
    Q_PROPERTY(QStringList folders READ folders NOTIFY settingsChanged)

public:
    Launcher(QString root, QString data_dir, QObject* parent = nullptr);
    ~Launcher() override;

    // First start adds the project's content folders unless disabled (tests).
    void setSeedFolders(bool enabled) { seed_folders_ = enabled; }
    void initialize();
    void flush();

    EntryFilterModel* games() { return games_.get(); }
    EntryFilterModel* recentGames() { return recent_.get(); }
    EntryFilterModel* firmware() { return firmware_.get(); }
    LogModel* jobLog() { return &log_; }
    QVariantMap brand() const;
    QString version() const;
    QString root() const { return root_; }
    QString dataDir() const { return data_dir_; }
    QString cliDataDir() const { return cli_data_; }
    bool packaged() const { return packaged_; }
    QString platformName() const;
    bool hostSupported() const;
    QStringList fileFilters() const;
    QString monoFamily() const;
    bool loaded() const { return loaded_; }
    int revision() const { return revision_; }
    int pendingTasks() const { return scans_ + coverCount() + probeCount() + (toolchain_checking_ ? 1 : 0); }
    int probeCount() const { return static_cast<int>(probe_pending_.size()); }
    int scanCount() const { return scans_; }
    int gameCount() const;
    int readyCount() const;
    int preparedCount() const;
    int attentionCount() const;
    int favoriteCount() const;
    QVariantList firmwareSlots() const;
    bool firmwareReady() const;
    QVariantMap lastPlayed() const;
    QVariantMap toolchain() const;
    bool toolchainChecking() const { return toolchain_checking_; }

    bool jobVisible() const { return job_visible_; }
    bool jobRunning() const { return process_ != nullptr || job_publishing_; }
    QString jobEntryId() const { return job_entry_; }
    QString jobTitle() const { return job_title_; }
    QString jobMode() const { return job_mode_; }
    QString jobState() const { return job_state_; }
    QString jobStage() const { return job_stage_; }
    QString jobMessage() const { return job_message_; }
    int jobModule() const { return job_module_; }
    QString jobLogs() const;
    bool jobHasDrive() const { return process_ != nullptr && job_has_drive_ && !job_stopping_; }
    bool jobDriveBusy() const { return job_drive_busy_; }
    QString jobDisc() const { return job_drive_busy_ ? job_next_disc_ : job_disc_; }
    double jobStartedAt() const { return static_cast<double>(job_started_); }
    double jobFinishedAt() const { return static_cast<double>(job_finished_); }

    QString language() const;
    void setLanguage(const QString& value);
    QString libraryView() const;
    void setLibraryView(const QString& value);
    QString librarySort() const;
    void setLibrarySort(const QString& value);
    bool reduceMotion() const;
    void setReduceMotion(bool value);
    bool downloadCovers() const;
    void setDownloadCovers(bool enabled);
    int coverCount() const { return static_cast<int>(cover_requests_.size()); }
    bool scanOnStart() const;
    void setScanOnStart(bool value);
    // Length of each discovery probe that preparation runs, in seconds (5 to 60).
    int probeSeconds() const;
    void setProbeSeconds(int value);
    // Prepared game already in the drive when the dashboard starts, or empty.
    QString trayDisc() const;
    void setTrayDisc(const QString& id);
    QVariantList trayDiscs() const;
    QStringList folders() const;

    Q_INVOKABLE void importUrls(const QList<QUrl>& urls);
    Q_INVOKABLE void importPaths(const QStringList& paths);
    Q_INVOKABLE void addFolder(const QUrl& folder);
    Q_INVOKABLE void removeFolder(const QString& folder);
    Q_INVOKABLE void rescan();
    Q_INVOKABLE void reidentify(const QString& id);
    Q_INVOKABLE void removeEntry(const QString& id);
    Q_INVOKABLE void setFavorite(const QString& id, bool favorite);
    Q_INVOKABLE void renameEntry(const QString& id, const QString& title);
    Q_INVOKABLE QVariantMap entry(const QString& id) const;
    Q_INVOKABLE void setActiveFirmware(const QString& role, const QString& id);
    // {canPrepare, canPlay, prepared, reason}. prepared: "" | "ready" | "stale";
    // reason explains a disabled action (English).
    Q_INVOKABLE QVariantMap actions(const QString& id) const;
    // Saves and console settings of the entry's session: {available, path, size, modified}.
    Q_INVOKABLE QVariantMap saveData(const QString& id) const;
    // Frees the prepared copy; its saves are kept for the next preparation.
    Q_INVOKABLE bool deletePreparation(const QString& id);
    Q_INVOKABLE bool prepare(const QString& id);
    Q_INVOKABLE bool play(const QString& id);
    // Puts a prepared disc in the running dashboard's drive; an empty id ejects. A
    // game that loses its disc closes and the dashboard opens, as on the console.
    Q_INVOKABLE bool changeDisc(const QString& id);
    Q_INVOKABLE void stopJob();
    Q_INVOKABLE void dismissJob();
    Q_INVOKABLE void checkToolchain();
    Q_INVOKABLE void openFolder(const QString& path) const;
    Q_INVOKABLE void openUrl(const QString& url) const;
    Q_INVOKABLE void openProjectFile(const QString& relative) const;
    Q_INVOKABLE void copyText(const QString& text) const;
    Q_INVOKABLE QString formatSize(double bytes) const;
    Q_INVOKABLE QString formatDate(double ms) const;
    Q_INVOKABLE QString formatDuration(double ms) const;

signals:
    void loadedChanged();
    void revisionChanged();
    void activityChanged();
    void toolchainChanged();
    void jobChanged();
    void settingsChanged();
    void entryRemoved(const QString& id);
    // level: info | success | warning | error. Texts are English; the UI translates.
    void notify(const QString& level, const QString& title, const QString& message, const QString& arg);

private:
    void changed();
    void schedule_save();
    void save_now();
    void save_settings();
    void scan(const QStringList& paths, bool announce);
    void add_files(const QStringList& files, const QStringList& rejected, bool announce);
    void queue_probe(const QStringList& ids);
    void pump_probes();
    void apply_record(const QString& path, const QJsonObject& record);
    void refresh_files();
    void queue_cover(const Entry& entry);
    void refresh_prepared(const QString& id = {});
    bool start_job(const QString& id, const QString& mode, bool then_play = false);
    void finish_job(const QString& result, const QString& message);
    void on_job_output();
    bool follow_drive(const QString& line);
    void on_job_finished(int code, QProcess::ExitStatus status);
    void kill_tree(bool force);
    QString data_file(const QString& name) const;
    // Content folders sit in the checkout or the extracted package folder.
    QString content_root() const { return root_; }

    QString root_;
    QString data_dir_;
    QString cli_data_;
    bool packaged_{};
    QJsonObject settings_;
    EntryListModel model_;
    std::unique_ptr<EntryFilterModel> games_;
    std::unique_ptr<EntryFilterModel> recent_;
    std::unique_ptr<EntryFilterModel> firmware_;
    QThreadPool pool_;
    QThread cover_thread_;
    CoverCache* covers_{};
    QHash<QString, QSet<QString>> cover_requests_; // catalogue key -> interested library rows
    QTimer save_timer_;
    bool loaded_{};
    bool readonly_{};
    bool seed_folders_{true};
    int revision_{};
    int scans_{};
    // Identification queue: the CLI reads one file at a time on a worker thread.
    QStringList probe_queue_;
    QSet<QString> probe_pending_; // entry ids queued or in flight
    QSet<QString> transient_;     // explicitly imported files: dropped again if unrecognized
    bool probing_{};
    std::shared_ptr<std::atomic<bool>> closing_{std::make_shared<std::atomic<bool>>(false)};
    // Prepared sessions
    SessionStore sessions_;
    QHash<QString, QString> prepared_; // entry id -> "ready" | "stale"
    // Toolchain
    Toolchain toolchain_;
    bool toolchain_checking_{};
    bool toolchain_recheck_{};
    // Job
    QPointer<QProcess> process_;
    QByteArray job_buffer_;
    bool job_visible_{};
    bool job_stopping_{};
    bool job_then_play_{};
    bool job_publishing_{};
    int job_module_{};
    bool job_has_drive_{}, job_drive_busy_{}, job_disc_running_{};
    QString job_disc_, job_next_disc_; // in the drive, and asked for
    QString job_entry_, job_title_, job_mode_, job_state_, job_stage_, job_message_, job_last_error_;
    qint64 job_started_{}, job_finished_{};
    QTimer kill_timer_;
    LogModel log_;
};
} // namespace nl
