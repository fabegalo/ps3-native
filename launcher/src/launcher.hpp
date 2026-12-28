#pragma once
// The backend exposed to QML as the Launcher singleton. It keeps a library of
// references (originals are never copied or modified), identifies them with the
// project's CLI (cli.py identify), reads the CLI's management queries (saves,
// trophies, storage, ...) and runs one long CLI job at a time: offline preparation
// or a native session. It never decodes or executes guest code.
#include "entry_model.hpp"
#include "log_model.hpp"
#include "toolchain.hpp"

#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <memory>

namespace nl {
// A release package (package-manifest.json in the launcher's root) keeps user data
// outside itself; PS3_NATIVE_DATA_DIR overrides. Development checkouts use <root>/.local.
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
    Q_PROPERTY(QString updateChannel READ updateChannel WRITE setUpdateChannel NOTIFY settingsChanged)
    Q_PROPERTY(QVariantMap updateInfo READ updateInfo NOTIFY updateChanged)
    Q_PROPERTY(bool updateChecking READ updateChecking NOTIFY updateChanged)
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
    // Management queries: {<command>: {busy, done, code, data, error}}.
    Q_PROPERTY(QVariantMap cli READ cli NOTIFY cliChanged)
    // Job: one preparation or session at a time.
    Q_PROPERTY(bool jobVisible READ jobVisible NOTIFY jobChanged)
    Q_PROPERTY(bool jobRunning READ jobRunning NOTIFY jobChanged)
    Q_PROPERTY(QString jobEntryId READ jobEntryId NOTIFY jobChanged)
    Q_PROPERTY(QString jobTitle READ jobTitle NOTIFY jobChanged)
    Q_PROPERTY(QString jobMode READ jobMode NOTIFY jobChanged)
    Q_PROPERTY(QString jobState READ jobState NOTIFY jobChanged)
    Q_PROPERTY(QString jobStage READ jobStage NOTIFY jobChanged)
    Q_PROPERTY(QString jobMessage READ jobMessage NOTIFY jobChanged)
    Q_PROPERTY(double jobProgress READ jobProgress NOTIFY jobChanged)
    Q_PROPERTY(double jobStartedAt READ jobStartedAt NOTIFY jobChanged)
    Q_PROPERTY(double jobFinishedAt READ jobFinishedAt NOTIFY jobChanged)
    // Settings
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY settingsChanged)
    Q_PROPERTY(QString libraryView READ libraryView WRITE setLibraryView NOTIFY settingsChanged)
    Q_PROPERTY(QString librarySort READ librarySort WRITE setLibrarySort NOTIFY settingsChanged)
    Q_PROPERTY(bool reduceMotion READ reduceMotion WRITE setReduceMotion NOTIFY settingsChanged)
    Q_PROPERTY(bool scanOnStart READ scanOnStart WRITE setScanOnStart NOTIFY settingsChanged)
    Q_PROPERTY(QString pythonPath READ pythonPath NOTIFY settingsChanged)
    Q_PROPERTY(QString devEnvironment READ devEnvironment WRITE setDevEnvironment NOTIFY settingsChanged)
    Q_PROPERTY(QStringList folders READ folders NOTIFY settingsChanged)
    Q_PROPERTY(bool vsync READ vsync WRITE setVsync NOTIFY settingsChanged)
    // 0: the CLI's default; otherwise 10-500 ms, passed to play as --audio-buffer-ms.
    Q_PROPERTY(int audioBufferMs READ audioBufferMs WRITE setAudioBufferMs NOTIFY settingsChanged)
    // "" (the session's default), "cross" or "circle", passed to play as --enter-button.
    Q_PROPERTY(QString enterButton READ enterButton WRITE setEnterButton NOTIFY settingsChanged)

public:
    Launcher(QString root, QString data_dir, QString python_override, QObject* parent = nullptr);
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
    QString updateChannel() const;
    void setUpdateChannel(const QString& value);
    QVariantMap updateInfo() const { return update_info_; }
    bool updateChecking() const { return update_ != nullptr; }
    QString platformName() const;
    bool hostSupported() const;
    QStringList fileFilters() const;
    QString monoFamily() const;
    bool loaded() const { return loaded_; }
    int revision() const { return revision_; }
    int pendingTasks() const { return scans_ + probeCount() + (toolchain_checking_ ? 1 : 0) + queries_running_; }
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
    QVariantMap cli() const { return cli_; }

    bool jobVisible() const { return job_visible_; }
    bool jobRunning() const { return process_ != nullptr; }
    QString jobEntryId() const { return job_entry_; }
    QString jobTitle() const { return job_title_; }
    QString jobMode() const { return job_mode_; }
    QString jobState() const { return job_state_; }
    QString jobStage() const { return job_stage_; }
    QString jobMessage() const { return job_message_; }
    double jobProgress() const { return job_progress_; }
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
    bool scanOnStart() const;
    void setScanOnStart(bool value);
    QString pythonPath() const;
    QString devEnvironment() const;
    void setDevEnvironment(const QString& value);
    QStringList folders() const;
    bool vsync() const;
    void setVsync(bool value);
    int audioBufferMs() const;
    void setAudioBufferMs(int value);
    QString enterButton() const;
    void setEnterButton(const QString& value);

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
    // The decrypted original modules folder chosen for one game (passed as --modules).
    Q_INVOKABLE QString modulesDir(const QString& id) const;
    Q_INVOKABLE void setModulesDir(const QString& id, const QUrl& folder);
    // {canPrepare, reason, canPlay, playReason}: reasons explain a disabled action (English).
    Q_INVOKABLE QVariantMap actions(const QString& id) const;
    Q_INVOKABLE bool prepare(const QString& id);
    Q_INVOKABLE bool play(const QString& id);
    Q_INVOKABLE void stopJob();
    Q_INVOKABLE void dismissJob();
    // Runs `cli.py <command>` and stores its JSON under cli[command].
    Q_INVOKABLE void query(const QString& command);
    // Runs `cli.py <arguments...>` (an action such as `storage clear <id>`), reports the
    // outcome as a notification and then runs the `refresh` queries again.
    Q_INVOKABLE void runAction(const QStringList& arguments, const QStringList& refresh, const QString& success);
    Q_INVOKABLE void checkToolchain();
    Q_INVOKABLE void setupTools(const QString& entryId);
    Q_INVOKABLE void setPythonPath(const QUrl& file);
    Q_INVOKABLE void clearPythonPath();
    Q_INVOKABLE QString localPath(const QUrl& url) const;
    Q_INVOKABLE void openFolder(const QString& path) const;
    Q_INVOKABLE void openUrl(const QString& url) const;
    Q_INVOKABLE void openProjectFile(const QString& relative) const;
    Q_INVOKABLE void copyText(const QString& text) const;
    // Runs scripts/update.py (GitHub Releases, read-only); nothing is downloaded or installed.
    Q_INVOKABLE void checkUpdates();
    Q_INVOKABLE QString formatSize(double bytes) const;
    Q_INVOKABLE QString formatDate(double ms) const;
    Q_INVOKABLE QString formatDuration(double ms) const;

signals:
    void loadedChanged();
    void revisionChanged();
    void activityChanged();
    void toolchainChanged();
    void jobChanged();
    void updateChanged();
    void settingsChanged();
    void cliChanged();
    void entryRemoved(const QString& id);
    // level: info | success | warning | error. Texts are English; the UI translates.
    void notify(const QString& level, const QString& title, const QString& message, const QString& arg);

private:
    void changed();
    void schedule_save();
    void save_now();
    void save_settings();
    void scan(const QStringList& paths, bool announce);
    void add_paths(const QStringList& paths, const QStringList& rejected, bool announce);
    void queue_probe(const QStringList& ids);
    void pump_probes();
    void on_probe_line(const QString& line, const QStringList& batch, int index);
    void finish_probe_batch(const QStringList& batch, const QString& failure);
    void refresh_files();
    enum class Preparation { None, Stale, Ready };
    Preparation preparation(const Entry& entry) const;
    bool is_prepared(const Entry& entry) const;
    bool start_job(const QString& id, const QString& mode);
    void on_job_stderr();
    void on_job_finished(int code, QProcess::ExitStatus status);
    void kill_tree(bool force);
    // A CLI child with the launcher's environment (PS3_NATIVE_DATA_DIR in a package).
    QProcess* cli_process(QStringList* arguments);
    // Runs a short CLI command; done(code, stdout JSON, error text or empty).
    void run_cli(QStringList arguments, std::function<void(int, const QJsonObject&, const QString&)> done);
    QString data_file(const QString& name) const;
    // Content folders and the CLI's data: the checkout, or the user data folder of a package.
    QString content_root() const { return packaged_ ? cli_data_ : root_; }

    QString root_;
    QString data_dir_;
    QString python_override_;
    QString cli_data_;
    bool packaged_{};
    QPointer<QProcess> update_;
    QVariantMap update_info_;
    QVariantMap cli_;
    int queries_running_{};
    QJsonObject settings_;
    EntryListModel model_;
    std::unique_ptr<EntryFilterModel> games_;
    std::unique_ptr<EntryFilterModel> recent_;
    std::unique_ptr<EntryFilterModel> firmware_;
    QThreadPool pool_;
    QTimer save_timer_;
    bool loaded_{};
    bool readonly_{};
    bool seed_folders_{true};
    int revision_{};
    int scans_{};
    // Identification queue: one identify process at a time, in batches of paths.
    QStringList probe_queue_;
    QSet<QString> probe_pending_; // entry ids queued or in flight
    QPointer<QProcess> probe_;
    QByteArray probe_buffer_;
    int probe_line_{};
    // Toolchain
    Toolchain toolchain_;
    bool toolchain_checking_{};
    bool toolchain_recheck_{};
    bool setting_up_{};
    QString resume_entry_;
    bool can_setup() const;
    // Job
    QPointer<QProcess> process_;
    QByteArray job_stdout_, job_stderr_;
    bool job_visible_{};
    bool job_stopping_{};
    bool job_session_started_{};
    QString job_entry_, job_title_, job_mode_, job_state_, job_stage_, job_message_, job_last_error_;
    double job_progress_{-1};
    qint64 job_started_{}, job_finished_{};
    QTimer kill_timer_;
    LogModel log_;
};
} // namespace nl
