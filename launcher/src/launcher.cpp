#include "launcher.hpp"

#include "console.hpp"

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSysInfo>

#include <algorithm>

#include <functional>

#ifndef Q_OS_WIN
#include <csignal>
#include <sys/types.h>
#endif

namespace nl {
namespace {
constexpr int kLibrarySchema = 1;
constexpr int kProbeBatch = 24;
constexpr int kScanLimit = 20000;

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

QJsonObject parse_json(const QByteArray& bytes) {
    const auto whole = QJsonDocument::fromJson(bytes.trimmed());
    if (whole.isObject()) return whole.object();
    const auto lines = bytes.trimmed().split('\n');
    return QJsonDocument::fromJson(lines.isEmpty() ? QByteArray() : lines.last()).object();
}

QString local_path(const QUrl& url) {
    if (url.isLocalFile()) return url.toLocalFile();
    return url.scheme().isEmpty() ? url.toString() : QString();
}
} // namespace

Launcher::Launcher(QString root, QString data_dir, QString python_override, QObject* parent)
    : QObject(parent), root_(std::move(root)), data_dir_(std::move(data_dir)), python_override_(std::move(python_override)) {
    packaged_ = is_package(root_);
    cli_data_ = cli_data_dir(root_);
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
    pool_.waitForDone();
    if (probe_) probe_->kill();
}

// ---------------------------------------------------------------- persistence

QString Launcher::data_file(const QString& name) const { return QDir(data_dir_).filePath(name); }

void Launcher::initialize() {
    QDir().mkpath(data_dir_);
    settings_ = read_json(data_file(QStringLiteral("settings.json")));
    emit settingsChanged(); // the window already exists with the defaults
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
    // First start: the project's own content folders, where the README puts files.
    if (!settings_.contains(QStringLiteral("folders"))) {
        QJsonArray folders;
        for (const auto& relative : seed_folders_ ? console::default_folders() : QStringList{}) {
            const QString folder = QDir(content_root()).filePath(relative);
            if (packaged_) QDir().mkpath(folder); // a package's empty content folders, outside the package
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
    if (process_ && job_mode_ == QLatin1String("play")) kill_tree(false);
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

// Bounded walk on a worker thread; the UI thread only applies results.
void Launcher::scan(const QStringList& paths, bool announce) {
    if (paths.isEmpty()) return;
    ++scans_;
    emit activityChanged();
    pool_.start([this, paths, announce] {
        QStringList found, rejected;
        for (const auto& path : paths) {
            const QStringList content = QFileInfo::exists(path) ? console::find_content(path, kScanLimit - found.size()) : QStringList{};
            if (content.isEmpty()) rejected << QDir::toNativeSeparators(path);
            for (const auto& item : content)
                if (!found.contains(item)) found << item;
        }
        QMetaObject::invokeMethod(this, [this, found, rejected, announce] {
            --scans_;
            emit activityChanged();
            add_paths(found, rejected, announce);
        }, Qt::QueuedConnection);
    });
}

void Launcher::add_paths(const QStringList& paths, const QStringList& rejected, bool announce) {
    QStringList queue;
    int added = 0, known = 0;
    for (const auto& path : paths) {
        const QFileInfo stamp(stamp_file(path));
        const QString id = entry_id(path);
        if (const Entry* existing = model_.find(id)) {
            ++known;
            if (existing->status == QLatin1String("missing") || existing->size != stamp.size() ||
                existing->modified != stamp.lastModified().toMSecsSinceEpoch())
                queue << id;
            continue;
        }
        Entry e;
        e.id = id;
        e.path = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
        e.kind = QFileInfo(path).isFile() ? QStringLiteral("firmware") : QStringLiteral("game");
        e.title = QFileInfo(path).fileName();
        e.added = now_ms();
        e.size = stamp.size();
        e.modified = stamp.lastModified().toMSecsSinceEpoch();
        model_.upsert(e);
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
                        rejected.isEmpty() ? QStringLiteral("No game folder or PS3UPDAT.PUP was found.") : rejected.join(QLatin1Char('\n')), {});
    }
    if (added > 0) {
        changed();
        schedule_save();
    }
    queue_probe(queue);
}

// Paths that vanished become "missing"; changed ones are identified again.
void Launcher::refresh_files() {
    QStringList queue;
    for (Entry e : model_.entries()) {
        const QFileInfo info(stamp_file(e.path));
        if (!info.isFile()) {
            if (e.status != QLatin1String("missing")) {
                e.status = QStringLiteral("missing");
                model_.upsert(e);
            }
            continue;
        }
        if (e.status == QLatin1String("pending") || e.status == QLatin1String("missing") || e.size != info.size() ||
            e.modified != info.lastModified().toMSecsSinceEpoch())
            queue << e.id;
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

QProcess* Launcher::cli_process(QStringList* arguments) {
    auto* process = new QProcess(this);
    configure_child(*process);
    auto env = toolchain_.environment;
    env.insert(QStringLiteral("PYTHONUNBUFFERED"), QStringLiteral("1"));
    env.insert(QStringLiteral("PYTHONIOENCODING"), QStringLiteral("utf-8"));
    env.insert(QStringLiteral("PYTHONDONTWRITEBYTECODE"), QStringLiteral("1"));
    if (packaged_) env.insert(QStringLiteral("PS3_NATIVE_DATA_DIR"), cli_data_);
    process->setProcessEnvironment(env);
    process->setWorkingDirectory(root_);
    arguments->prepend(QDir(root_).filePath(console::cli_script()));
    *arguments = toolchain_.python.mid(1) + *arguments;
    return process;
}

void Launcher::pump_probes() {
    if (probe_ || probe_queue_.isEmpty() || !toolchain_.checked) return;
    if (!toolchain_.pythonReady()) {
        // Identification needs the project's CLI; keep the entries and say why.
        const QStringList batch = probe_queue_;
        probe_queue_.clear();
        finish_probe_batch(batch, toolchain_.problem);
        return;
    }
    const QStringList batch = probe_queue_.mid(0, kProbeBatch);
    probe_queue_ = probe_queue_.mid(batch.size());
    QStringList arguments = QStringList{QStringLiteral("identify")} + batch;
    auto* process = cli_process(&arguments);
    probe_ = process;
    probe_buffer_.clear();
    probe_line_ = 0;
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process, batch] {
        probe_buffer_ += process->readAllStandardOutput();
        qsizetype newline;
        while ((newline = probe_buffer_.indexOf('\n')) >= 0) {
            const QString line = QString::fromUtf8(probe_buffer_.left(newline)).trimmed();
            probe_buffer_.remove(0, newline + 1);
            if (!line.isEmpty()) on_probe_line(line, batch, probe_line_++);
        }
    });
    auto timeout = new QTimer(process);
    timeout->setSingleShot(true);
    connect(timeout, &QTimer::timeout, process, &QProcess::kill);
    timeout->start(600000);
    connect(process, &QProcess::finished, this, [this, process, batch] {
        process->deleteLater();
        probe_buffer_ += process->readAllStandardOutput();
        for (const auto& line : QString::fromUtf8(probe_buffer_).split(QLatin1Char('\n')))
            if (!line.trimmed().isEmpty()) on_probe_line(line.trimmed(), batch, probe_line_++);
        probe_buffer_.clear();
        QString failure;
        for (const auto& line : QString::fromUtf8(process->readAllStandardError()).split(QLatin1Char('\n')))
            if (!line.trimmed().isEmpty() && !line.startsWith(QLatin1String("[ps3-native]"))) failure = line.trimmed();
        if (failure.startsWith(QLatin1String("ps3-native: "))) failure = failure.mid(12);
        finish_probe_batch(batch, failure.isEmpty() ? QStringLiteral("The importer did not report this file") : failure);
        probe_ = nullptr;
        pump_probes();
    });
    connect(process, &QProcess::errorOccurred, this, [this, process, batch](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        process->deleteLater();
        finish_probe_batch(batch, QStringLiteral("Python could not be started"));
        probe_ = nullptr;
        pump_probes();
    });
    process->start(toolchain_.python.first(), arguments);
}

// Entries of a batch that got no record: identification failed for a stated reason.
void Launcher::finish_probe_batch(const QStringList& batch, const QString& failure) {
    for (const auto& path : batch) {
        const QString id = entry_id(path);
        if (!probe_pending_.remove(id)) continue;
        if (const Entry* e = model_.find(id)) {
            Entry copy = *e;
            copy.status = QStringLiteral("invalid");
            copy.error = failure;
            model_.upsert(copy);
        }
    }
    emit activityChanged();
    changed();
    schedule_save();
}

// One JSON line per path, in order; the record's path names the entry when the CLI echoes it.
void Launcher::on_probe_line(const QString& line, const QStringList& batch, int index) {
    const auto record = QJsonDocument::fromJson(line.toUtf8()).object();
    if (record.isEmpty()) return;
    QString id = entry_id(record.value(QStringLiteral("path")).toString());
    if (!probe_pending_.contains(id) && index < batch.size()) id = entry_id(batch[index]);
    if (!probe_pending_.remove(id)) return;
    emit activityChanged();
    const Entry* found = model_.find(id);
    if (!found) return;
    Entry e = *found;
    apply_probe(e, record);
    const QFileInfo stamp(stamp_file(e.path));
    e.size = stamp.size();
    e.modified = stamp.lastModified().toMSecsSinceEpoch();
    model_.upsert(e);
    changed();
    schedule_save();
}

// ---------------------------------------------------------------- library edits

void Launcher::removeEntry(const QString& id) {
    if (process_ && job_entry_ == id) return;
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
    for (const auto& e : model_.entries()) n += e.kind == QLatin1String("game") && e.ready() && is_prepared(e);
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

bool Launcher::can_setup() const {
#ifdef Q_OS_WIN
    if (!console::host_supported() || !toolchain_.checked || toolchain_checking_ || process_ ||
        !toolchain_.pythonReady() || toolchain_.buildReady() || devEnvironment() == QLatin1String("inherit"))
        return false;
    for (const auto& tool : toolchain_.tools)
        if (!tool.found && tool.name != QLatin1String("MSVC / Windows SDK"))
            return false;
    return QFileInfo(QDir(root_).filePath(QStringLiteral("scripts/setup-build-tools.ps1"))).isFile();
#else
    return false;
#endif
}

QVariantMap Launcher::toolchain() const {
    auto result = toolchain_.toMap();
    result.insert(QStringLiteral("canSetup"), can_setup());
    result.insert(QStringLiteral("installing"), setting_up_);
    return result;
}

bool Launcher::is_prepared(const Entry& e) const { return preparation(e) == Preparation::Ready; }

// The CLI's prepared list is authoritative once read; before that, the launcher's own record.
// A complete build that the CLI reports as stale was made by another runtime revision.
Launcher::Preparation Launcher::preparation(const Entry& e) const {
    const auto prepared = cli_.value(QStringLiteral("prepared")).toMap();
    if (prepared.value(QStringLiteral("code")).toInt() != 0 || !prepared.value(QStringLiteral("done")).toBool())
        return e.preparedAt > 0 ? Preparation::Ready : Preparation::None;
    bool stale = false;
    for (const auto& item : prepared.value(QStringLiteral("data")).toMap().value(QStringLiteral("titles")).toList()) {
        const auto title = item.toMap();
        // The CLI names the game by its PS3_GAME-style folder; a disc entry is that folder's parent.
        const QFileInfo game(title.value(QStringLiteral("game")).toString());
        const QString folder = game.fileName().compare(QLatin1String("PS3_GAME"), Qt::CaseInsensitive) == 0 ? game.absolutePath()
                                                                                                         : game.absoluteFilePath();
        const bool same = entry_id(folder) == e.id ||
                          (!e.titleId.isEmpty() && title.value(QStringLiteral("title_id")).toString() == e.titleId);
        if (!same) continue;
        if (title.value(QStringLiteral("valid")).toBool()) return Preparation::Ready;
        stale = stale || !title.value(QStringLiteral("stale")).toString().isEmpty();
    }
    return stale ? Preparation::Stale : Preparation::None;
}

QVariantMap Launcher::actions(const QString& id) const {
    QVariantMap result{{QStringLiteral("canPrepare"), false}, {QStringLiteral("canPlay"), false}};
    const auto both = [&result](const QString& reason) {
        result.insert(QStringLiteral("reason"), reason);
        result.insert(QStringLiteral("playReason"), reason);
        return result;
    };
    const Entry* e = model_.find(id);
    if (!e) return both(QStringLiteral("Not in the library"));
    if (process_ && job_entry_ == id)
        return both(job_mode_ == QLatin1String("play") ? QStringLiteral("The session is running") : QStringLiteral("Preparing now"));
    if (e->status == QLatin1String("pending")) return both(QStringLiteral("Still being identified"));
    if (e->status == QLatin1String("missing")) return both(QStringLiteral("The folder is missing: reconnect its drive or remove the entry"));
    if (e->status == QLatin1String("invalid"))
        return both(e->error.isEmpty() ? QStringLiteral("The importer did not accept this file.") : e->error);
    if (e->status == QLatin1String("unsupported"))
        return both(e->error.isEmpty() ? QStringLiteral("This title revision has no verified preparation profile yet") : e->error);
    if (!console::host_supported())
        return both(QStringLiteral("Native preparation and sessions currently require Windows x64; this host's adapter is not implemented"));
    if (!toolchain_.checked || toolchain_checking_) return both(QStringLiteral("Checking tools…"));
    if (!toolchain_.pythonReady()) return both(toolchain_.problem);
    if (process_) return both(QStringLiteral("Another job is running"));
    const auto command = console::command(*e, QStringLiteral("prepare"), model_.entries(),
                                          settings_.value(QStringLiteral("activeFirmware")).toObject().toVariantMap(), settings_, root_);
    if (!command.error.isEmpty()) result.insert(QStringLiteral("reason"), command.error);
    else if (can_setup()) result.insert(QStringLiteral("canSetup"), true);
    else if (!toolchain_.buildReady()) result.insert(QStringLiteral("reason"), toolchain_.problem);
    else result.insert(QStringLiteral("canPrepare"), true);
    switch (preparation(*e)) {
    case Preparation::Ready: result.insert(QStringLiteral("canPlay"), true); break;
    case Preparation::Stale:
        result.insert(QStringLiteral("playReason"),
                      QStringLiteral("Prepared by an earlier version of ps3-native: prepare this game again"));
        break;
    case Preparation::None: result.insert(QStringLiteral("playReason"), QStringLiteral("Prepare this game first")); break;
    }
    return result;
}

// ---------------------------------------------------------------- toolchain

void Launcher::setupTools(const QString& entryId) {
#ifdef Q_OS_WIN
    if (!can_setup() || (!entryId.isEmpty() && !actions(entryId).value(QStringLiteral("canSetup")).toBool())) return;
    setting_up_ = toolchain_checking_ = true;
    emit toolchainChanged();
    emit activityChanged();
    changed();
    auto* setup = new QProcess(this);
    configure_child(*setup);
    const auto finish = [this, setup, entryId](int code) {
        setup->deleteLater();
        setting_up_ = toolchain_checking_ = false;
        if (code == 0) resume_entry_ = entryId;
        else emit notify(QStringLiteral("warning"), QStringLiteral("Missing preparation tools"),
                         code == 3010 ? QStringLiteral("Restart Windows before preparing the game.")
                                      : QStringLiteral("Setup was canceled or failed. Retry from Diagnostics."), {});
        checkToolchain();
    };
    connect(setup, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus status) {
        finish(status == QProcess::NormalExit ? code : -1);
    });
    connect(setup, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) finish(-1);
    });
    setup->start(QDir(qEnvironmentVariable("SystemRoot")).filePath(
                     QStringLiteral("System32/WindowsPowerShell/v1.0/powershell.exe")),
                 {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
                  QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"), QStringLiteral("-File"),
                  QDir(root_).filePath(QStringLiteral("scripts/setup-build-tools.ps1")), QStringLiteral("-Install")});
#else
    Q_UNUSED(entryId)
#endif
}

void Launcher::checkToolchain() {
    if (toolchain_checking_) {
        toolchain_recheck_ = true;
        return;
    }
    toolchain_checking_ = true;
    emit toolchainChanged();
    emit activityChanged();
    const QString python = python_override_.isEmpty() ? pythonPath() : python_override_;
    const QString dev = devEnvironment();
    pool_.start([this, python, dev] {
        Toolchain result = detect_toolchain(python, dev, console::build_tools(), root_);
        QMetaObject::invokeMethod(this, [this, result] {
            toolchain_ = result;
            toolchain_checking_ = false;
            emit toolchainChanged();
            emit activityChanged();
            changed();
            if (toolchain_recheck_) {
                toolchain_recheck_ = false;
                checkToolchain();
                return;
            }
            if (!resume_entry_.isEmpty()) {
                const auto id = resume_entry_;
                resume_entry_.clear();
                if (toolchain_.buildReady()) prepare(id);
                else emit notify(QStringLiteral("warning"), QStringLiteral("Missing preparation tools"),
                                 QStringLiteral("Setup was canceled or failed. Retry from Diagnostics."), {});
            }
            if (cli_.contains(QStringLiteral("doctor"))) query(QStringLiteral("doctor"));
            query(QStringLiteral("prepared"));
            // Entries that could not be identified without Python get another try.
            QStringList retry;
            for (const auto& e : model_.entries())
                if (e.status == QLatin1String("pending") || (e.status == QLatin1String("invalid") && e.error.contains(QLatin1String("Python"))))
                    retry << e.id;
            for (const auto& id : retry) probe_pending_.remove(id);
            probe_queue_.clear();
            queue_probe(retry);
        }, Qt::QueuedConnection);
    });
}

void Launcher::setPythonPath(const QUrl& file) {
    settings_.insert(QStringLiteral("pythonPath"), QDir::toNativeSeparators(local_path(file)));
    save_settings();
    emit settingsChanged();
    checkToolchain();
}

void Launcher::clearPythonPath() {
    settings_.remove(QStringLiteral("pythonPath"));
    save_settings();
    emit settingsChanged();
    checkToolchain();
}

// ---------------------------------------------------------------- management queries

void Launcher::run_cli(QStringList arguments, std::function<void(int, const QJsonObject&, const QString&)> done) {
    auto* process = cli_process(&arguments);
    ++queries_running_;
    emit activityChanged();
    const auto finish = [this, process, done](int code, const QString& failure) {
        process->deleteLater();
        --queries_running_;
        emit activityChanged();
        const QJsonObject json = parse_json(process->readAllStandardOutput());
        QString error = json.value(QStringLiteral("blocker")).toString(json.value(QStringLiteral("error")).toString(failure));
        for (const auto& line : QString::fromUtf8(process->readAllStandardError()).split(QLatin1Char('\n')))
            if (error.isEmpty() && code != 0 && !line.trimmed().isEmpty() && !line.startsWith(QLatin1String("[ps3-native]")))
                error = line.trimmed();
        if (error.startsWith(QLatin1String("ps3-native: "))) error = error.mid(12);
        if (code != 0 && error.isEmpty()) error = QStringLiteral("Exited with code %1").arg(code);
        done(code, json, code == 0 ? QString() : error);
    };
    connect(process, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus status) {
        finish(status == QProcess::NormalExit ? code : -1, {});
    });
    connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) finish(-1, QStringLiteral("Python could not be started"));
    });
    auto timeout = new QTimer(process);
    timeout->setSingleShot(true);
    connect(timeout, &QTimer::timeout, process, &QProcess::kill);
    timeout->start(600000);
    process->start(toolchain_.python.first(), arguments);
}

void Launcher::query(const QString& command) {
    auto state = cli_.value(command).toMap();
    if (state.value(QStringLiteral("busy")).toBool()) return;
    if (!toolchain_.pythonReady()) {
        cli_.insert(command, QVariantMap{{QStringLiteral("done"), toolchain_.checked}, {QStringLiteral("code"), -1},
                                         {QStringLiteral("error"), toolchain_.checked ? toolchain_.problem : QStringLiteral("Checking tools…")}});
        emit cliChanged();
        return;
    }
    state.insert(QStringLiteral("busy"), true);
    cli_.insert(command, state);
    emit cliChanged();
    run_cli({command}, [this, command](int code, const QJsonObject& json, const QString& error) {
        cli_.insert(command, QVariantMap{{QStringLiteral("busy"), false}, {QStringLiteral("done"), true}, {QStringLiteral("code"), code},
                                         {QStringLiteral("data"), json.toVariantMap()}, {QStringLiteral("error"), error}});
        emit cliChanged();
        if (command == QLatin1String("prepared")) changed(); // play availability and counts
    });
}

void Launcher::runAction(const QStringList& arguments, const QStringList& refresh, const QString& success) {
    if (arguments.isEmpty()) return;
    if (process_ && (arguments.first() == QLatin1String("saves") || arguments.first() == QLatin1String("storage"))) {
        emit notify(QStringLiteral("warning"), QStringLiteral("Close the running session first"), {}, {});
        return;
    }
    if (!toolchain_.pythonReady()) {
        emit notify(QStringLiteral("error"), QStringLiteral("Cannot start"), toolchain_.problem, {});
        return;
    }
    run_cli(arguments, [this, refresh, success](int code, const QJsonObject&, const QString& error) {
        if (code == 0) emit notify(QStringLiteral("success"), success, {}, {});
        else emit notify(code == 3 ? QStringLiteral("warning") : QStringLiteral("error"), QStringLiteral("The action did not complete"), error, {});
        for (const auto& command : refresh) query(command);
    });
}

// ---------------------------------------------------------------- jobs

QString Launcher::modulesDir(const QString& id) const {
    return QDir::toNativeSeparators(settings_.value(QStringLiteral("modules")).toObject().value(id).toString());
}

void Launcher::setModulesDir(const QString& id, const QUrl& folder) {
    auto modules = settings_.value(QStringLiteral("modules")).toObject();
    const QString path = local_path(folder);
    if (path.isEmpty()) modules.remove(id);
    else modules.insert(id, QDir::cleanPath(path));
    settings_.insert(QStringLiteral("modules"), modules);
    save_settings();
    changed();
}

bool Launcher::prepare(const QString& id) { return start_job(id, QStringLiteral("prepare")); }
bool Launcher::play(const QString& id) { return start_job(id, QStringLiteral("play")); }

bool Launcher::start_job(const QString& id, const QString& mode) {
    const auto state = actions(id);
    const bool playing = mode == QLatin1String("play");
    const Entry* e = model_.find(id);
    if (!e || !state.value(playing ? QStringLiteral("canPlay") : QStringLiteral("canPrepare")).toBool()) {
        emit notify(QStringLiteral("warning"), QStringLiteral("Cannot start"),
                    state.value(playing ? QStringLiteral("playReason") : QStringLiteral("reason")).toString(), {});
        return false;
    }
    const auto command = console::command(*e, mode, model_.entries(),
                                          settings_.value(QStringLiteral("activeFirmware")).toObject().toVariantMap(), settings_, root_);
    QStringList arguments = command.arguments.mid(1); // cli_process adds the script
    auto* process = cli_process(&arguments);
    process_ = process;
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process] { job_stdout_ += process->readAllStandardOutput(); });
    connect(process, &QProcess::readyReadStandardError, this, &Launcher::on_job_stderr);
    connect(process, &QProcess::finished, this, &Launcher::on_job_finished);
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart && process == process_) {
            job_last_error_ = QStringLiteral("Python could not be started");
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
    job_progress_ = -1;
    job_started_ = now_ms();
    job_finished_ = 0;
    job_stopping_ = job_session_started_ = false;
    job_stdout_.clear();
    job_stderr_.clear();
    job_visible_ = true;
    log_.clear();
    QStringList shown = command.arguments;
    for (auto& argument : shown) argument = QDir::toNativeSeparators(argument);
    log_.append(QStringLiteral("$ python ") + shown.join(QLatin1Char(' ')));
    if (toolchain_.environmentSource != QLatin1String("inherited"))
        log_.append(QStringLiteral("# developer environment: ") + toolchain_.environmentSource);

    if (playing) {
        Entry copy = *e;
        copy.lastPlayed = now_ms();
        ++copy.playCount;
        model_.upsert(copy);
        schedule_save();
    }
    process->start(toolchain_.python.first(), arguments);
    emit jobChanged();
    changed();
    return true;
}

// stderr carries "[ps3-native] stage=..." lines, forwarded Ninja "[n/m]" lines and errors.
void Launcher::on_job_stderr() {
    if (!process_) return;
    job_stderr_ += process_->readAllStandardError();
    bool updated = false;
    static const QRegularExpression ninja(QStringLiteral(R"(^\[(\d+)/(\d+)\])"));
    qsizetype newline;
    while ((newline = job_stderr_.indexOf('\n')) >= 0) {
        QString line = QString::fromUtf8(job_stderr_.left(newline));
        job_stderr_.remove(0, newline + 1);
        line.remove(QLatin1Char('\r'));
        if (line.isEmpty()) continue;
        log_.append(line);
        if (const auto s = console::stage(line); s.matched) {
            if (s.label != job_stage_) job_progress_ = -1;
            job_stage_ = s.label;
            if (s.progress >= 0) job_progress_ = s.progress;
            if (s.id == QLatin1String("running")) job_session_started_ = true;
            updated = true;
        } else if (const auto match = ninja.match(line); match.hasMatch()) {
            const double total = match.captured(2).toDouble();
            if (total > 0) job_progress_ = match.captured(1).toDouble() / total;
            updated = true;
        } else {
            job_last_error_ = line.startsWith(QLatin1String("ps3-native: ")) ? line.mid(12) : line;
        }
    }
    if (updated) emit jobChanged();
}

void Launcher::on_job_finished(int code, QProcess::ExitStatus status) {
    if (!process_) return;
    job_stderr_ += '\n';
    on_job_stderr();
    job_stdout_ += process_->readAllStandardOutput();
    kill_timer_.stop();
    process_->deleteLater();
    process_ = nullptr;
    job_finished_ = now_ms();
    for (const auto& line : QString::fromUtf8(job_stdout_).split(QLatin1Char('\n')))
        if (!line.trimmed().isEmpty()) log_.append(line.trimmed().length() > 400 ? line.trimmed().left(400) + QStringLiteral("…") : line.trimmed());
    const QJsonObject json = parse_json(job_stdout_);
    const bool playing = job_mode_ == QLatin1String("play");
    QString result;
    if (job_stopping_) {
        job_state_ = QStringLiteral("stopped");
        job_message_ = playing ? QStringLiteral("The session was closed") : QStringLiteral("Preparation was cancelled");
        result = QStringLiteral("stopped");
    } else if (status == QProcess::NormalExit && code == 0) {
        job_state_ = QStringLiteral("succeeded");
        job_message_ = playing ? QStringLiteral("The session ended normally") : QStringLiteral("Title prepared");
        job_stage_ = playing ? QStringLiteral("Session ended") : QStringLiteral("Prepared");
        job_progress_ = 1;
        result = QStringLiteral("ok");
    } else if (status == QProcess::NormalExit && code == 3) {
        job_state_ = QStringLiteral("blocked");
        job_message_ = json.value(QStringLiteral("blocker")).toString();
        if (job_message_.isEmpty()) job_message_ = job_last_error_.isEmpty() ? QStringLiteral("The CLI reported a blocker") : job_last_error_;
        result = QStringLiteral("blocked");
    } else {
        job_state_ = QStringLiteral("failed");
        job_message_ = json.value(QStringLiteral("error")).toString(job_last_error_);
        if (job_message_.isEmpty()) job_message_ = QStringLiteral("Exited with code %1").arg(code);
        result = QStringLiteral("failed");
    }
    log_.append(QStringLiteral("# exit code %1").arg(code));
    if (const Entry* e = model_.find(job_entry_)) {
        Entry copy = *e;
        copy.lastResult = result;
        if (!playing && result == QLatin1String("ok")) {
            copy.preparedAt = job_finished_;
            copy.blocker.clear();
            copy.missing.clear();
        } else if (!playing && result == QLatin1String("blocked")) {
            copy.blocker = job_message_;
            copy.missing = json.value(QStringLiteral("missing")).toArray().toVariantList();
        }
        model_.upsert(copy);
        schedule_save();
    }
    const QString level = result == QLatin1String("ok") ? QStringLiteral("success")
                        : result == QLatin1String("failed") ? QStringLiteral("error") : QStringLiteral("warning");
    emit notify(level, job_title_, job_message_, {});
    emit jobChanged();
    changed();
    if (!playing) query(QStringLiteral("prepared"));
}

void Launcher::stopJob() {
    if (!process_ || job_stopping_) return;
    job_stopping_ = true;
    job_stage_ = QStringLiteral("Stopping…");
    emit jobChanged();
    kill_tree(false);
    kill_timer_.start();
}

// Windows: taskkill without /F asks each window of the tree to close, so the
// session writes its saves; /F follows after a grace period.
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
    if (process_) return;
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
bool Launcher::vsync() const { return settings_.value(QStringLiteral("vsync")).toBool(true); }
void Launcher::setVsync(bool v) {
    if (v == vsync()) return;
    settings_.insert(QStringLiteral("vsync"), v);
    save_settings();
    emit settingsChanged();
}
QString Launcher::enterButton() const {
    const QString value = settings_.value(QStringLiteral("enterButton")).toString();
    return value == QLatin1String("cross") || value == QLatin1String("circle") ? value : QString();
}
void Launcher::setEnterButton(const QString& v) {
    if (v == enterButton() || !QStringList{QString(), QStringLiteral("cross"), QStringLiteral("circle")}.contains(v)) return;
    settings_.insert(QStringLiteral("enterButton"), v);
    save_settings();
    emit settingsChanged();
}
int Launcher::audioBufferMs() const {
    const int value = settings_.value(QStringLiteral("audioBufferMs")).toInt();
    return value >= 10 && value <= 500 ? value : 0;
}
void Launcher::setAudioBufferMs(int v) {
    if (v != 0) v = std::clamp(v, 10, 500);
    if (v == audioBufferMs()) return;
    settings_.insert(QStringLiteral("audioBufferMs"), v);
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
bool Launcher::scanOnStart() const { return settings_.value(QStringLiteral("scanOnStart")).toBool(true); }
void Launcher::setScanOnStart(bool v) {
    settings_.insert(QStringLiteral("scanOnStart"), v);
    save_settings();
    emit settingsChanged();
}
QString Launcher::pythonPath() const { return settings_.value(QStringLiteral("pythonPath")).toString(); }
QString Launcher::devEnvironment() const { return settings_.value(QStringLiteral("devEnvironment")).toString(QStringLiteral("auto")); }
void Launcher::setDevEnvironment(const QString& v) {
    if (v == devEnvironment()) return;
    settings_.insert(QStringLiteral("devEnvironment"), v);
    save_settings();
    emit settingsChanged();
    checkToolchain();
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
QString Launcher::localPath(const QUrl& url) const { return QDir::toNativeSeparators(local_path(url)); }
void Launcher::openUrl(const QString& url) const { QDesktopServices::openUrl(QUrl(url)); }
void Launcher::openProjectFile(const QString& relative) const {
    QDesktopServices::openUrl(QUrl::fromLocalFile(QDir(root_).filePath(relative)));
}
void Launcher::copyText(const QString& text) const { QGuiApplication::clipboard()->setText(text); }

// ---------------------------------------------------------------- package and updates

bool is_package(const QString& root) { return QFileInfo::exists(QDir(root).filePath(QStringLiteral("package-manifest.json"))); }

QString cli_data_dir(const QString& root) {
    const QString chosen = qEnvironmentVariable("PS3_NATIVE_DATA_DIR");
    if (!chosen.isEmpty()) return QDir(chosen).absolutePath();
    if (is_package(root))
        return QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)).filePath(QStringLiteral("ps3-native"));
    return QDir(root).filePath(QStringLiteral(".local"));
}

QString Launcher::updateChannel() const { return settings_.value(QStringLiteral("updateChannel")).toString(QStringLiteral("auto")); }
void Launcher::setUpdateChannel(const QString& v) {
    if (v == updateChannel() || !QStringList{QStringLiteral("auto"), QStringLiteral("stable"), QStringLiteral("beta"), QStringLiteral("alpha"),
                                         QStringLiteral("preview")}.contains(v)) return;
    settings_.insert(QStringLiteral("updateChannel"), v);
    save_settings();
    emit settingsChanged();
}

void Launcher::checkUpdates() {
    if (update_) return;
    if (!toolchain_.pythonReady()) {
        update_info_ = {{QStringLiteral("error"), toolchain_.problem}};
        emit updateChanged();
        return;
    }
    auto* process = new QProcess(this);
    update_ = process;
    configure_child(*process);
    process->setProcessEnvironment(toolchain_.environment);
    process->setWorkingDirectory(root_);
    connect(process, &QProcess::finished, this, [this, process] {
        process->deleteLater();
        const auto json = QJsonDocument::fromJson(process->readAllStandardOutput().trimmed().split('\n').last()).object();
        update_info_ = json.isEmpty() ? QVariantMap{{QStringLiteral("error"), QStringLiteral("The update check did not answer")}} : json.toVariantMap();
        update_info_.insert(QStringLiteral("checkedAt"), static_cast<double>(now_ms()));
        update_ = nullptr;
        emit updateChanged();
    });
    process->start(toolchain_.python.first(), toolchain_.python.mid(1) + QStringList{QDir(root_).filePath(QStringLiteral("scripts/update.py")),
                                                                                       QStringLiteral("--channel"), updateChannel()});
    emit updateChanged();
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
