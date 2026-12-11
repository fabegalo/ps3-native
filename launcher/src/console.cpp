// PlayStation 3 titles and the system update, driven through src/ps3native/cli.py:
// identify, prepare-title and play. Games are folders (a disc root holding
// PS3_GAME/PARAM.SFO, or an HDD game folder holding PARAM.SFO); preparation needs the
// user's PS3UPDAT.PUP and, when the CLI asks for them, decrypted original modules.
#include "console.hpp"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>

namespace nl::console {
namespace {
const QString kPup = QStringLiteral("pup");

bool is_pup(const QFileInfo& info) { return info.isFile() && info.suffix().compare(QLatin1String("pup"), Qt::CaseInsensitive) == 0; }

QString game_root(const QFileInfo& dir) {
    const QDir d(dir.absoluteFilePath());
    if (QFileInfo(d.filePath(QStringLiteral("PS3_GAME/PARAM.SFO"))).isFile()) return QDir::cleanPath(d.absolutePath());
    if (QFileInfo(d.filePath(QStringLiteral("PARAM.SFO"))).isFile()) {
        // The PS3_GAME folder itself stands for its disc.
        if (dir.fileName().compare(QLatin1String("PS3_GAME"), Qt::CaseInsensitive) == 0) return QDir::cleanPath(dir.absolutePath());
        return QDir::cleanPath(d.absolutePath());
    }
    return {};
}
} // namespace

QString cli_script() { return QStringLiteral("src/ps3native/cli.py"); }

QString content_root_of(const QString& path) {
    const QFileInfo info(path);
    if (is_pup(info)) return QDir::cleanPath(info.absoluteFilePath());
    if (info.isFile() && info.fileName().compare(QLatin1String("PARAM.SFO"), Qt::CaseInsensitive) == 0)
        return game_root(QFileInfo(info.absolutePath()));
    if (info.isDir()) return game_root(info);
    return {};
}

QStringList find_content(const QString& path, int limit) {
    if (const QString root = content_root_of(path); !root.isEmpty()) return {root};
    QStringList found;
    QStringList level{QFileInfo(path).absoluteFilePath()};
    // Bounded breadth-first walk; game folders are not entered (their trees are large).
    for (int depth = 0; depth < 8 && !level.isEmpty() && found.size() < limit; ++depth) {
        QStringList next;
        for (const auto& dir : level) {
            const auto children = QDir(dir).entryInfoList(QDir::Dirs | QDir::Files | QDir::Readable | QDir::NoDotAndDotDot | QDir::NoSymLinks);
            for (const auto& child : children) {
                if (found.size() >= limit) break;
                if (child.isFile()) {
                    if (is_pup(child)) found << QDir::cleanPath(child.absoluteFilePath());
                    continue;
                }
                if (const QString root = game_root(child); !root.isEmpty()) {
                    if (!found.contains(root)) found << root;
                    continue;
                }
                next << child.absoluteFilePath();
            }
        }
        level = next;
    }
    return found;
}

QVariantMap brand() {
    return {{QStringLiteral("id"), QStringLiteral("ps3")},
            {QStringLiteral("name"), QStringLiteral("ps3-native")},
            {QStringLiteral("system"), QStringLiteral("PlayStation 3 · PC management launcher")},
            {QStringLiteral("tagline"), QStringLiteral("Your own PS3 games, prepared offline into native PC code.")},
            {QStringLiteral("firmwarePage"), QStringLiteral("Firmware")},
            {QStringLiteral("emptyHint"),
             QStringLiteral("Add a disc folder (with PS3_GAME), an HDD game folder or a folder of them. "
                            "Drag and drop works too.")},
            {QStringLiteral("searchHint"), QStringLiteral("Search title, title ID or folder")},
            {QStringLiteral("repository"), QStringLiteral("https://github.com/fabegalo/ps3-native")},
            {QStringLiteral("bannerAspect"), 4.4},
            {QStringLiteral("cpu"), QStringLiteral("Cell PPU · SPU · RSX")}};
}

QStringList default_folders() { return {QStringLiteral("content/games"), QStringLiteral("firmware")}; }

QStringList build_tools() {
#ifdef Q_OS_WIN
    return {QStringLiteral("cmake"), QStringLiteral("ninja"), QStringLiteral("clang-cl")};
#else
    return {QStringLiteral("cmake"), QStringLiteral("ninja"), QStringLiteral("clang++")};
#endif
}
QStringList file_filters() {
    return {QStringLiteral("PS3 system update or PARAM.SFO (*.PUP *.pup PARAM.SFO)"), QStringLiteral("All files (*)")};
}

const Entry* active_firmware(const QVector<Entry>& entries, const QVariantMap& active) {
    const QString chosen = active.value(kPup).toString();
    const Entry* first = nullptr;
    for (const auto& e : entries) {
        if (e.kind != QLatin1String("firmware") || !e.ready()) continue;
        if (e.id == chosen) return &e;
        if (!first || e.firmwareVersion > first->firmwareVersion) first = &e;
    }
    return first;
}

QVariantList firmware_slots(const QVector<Entry>& entries, const QVariantMap& active, const QString& root) {
    const Entry* pup = active_firmware(entries, active);
    int count = 0;
    for (const auto& e : entries) count += e.kind == QLatin1String("firmware");
    return {QVariantMap{
        {QStringLiteral("role"), kPup},
        {QStringLiteral("title"), QStringLiteral("PS3 system update")},
        {QStringLiteral("icon"), QStringLiteral("chip")},
        {QStringLiteral("description"),
         QStringLiteral("Your own PS3UPDAT.PUP. The launcher identifies it (version and SHA-256) and preparation reads "
                        "the system modules a title depends on from it. The PUP is identified, not executed.")},
        {QStringLiteral("expected"), QStringLiteral("PS3UPDAT.PUP")},
        {QStringLiteral("requiredFor"), QStringLiteral("Preparing games")},
        {QStringLiteral("folder"), QDir::toNativeSeparators(QDir(root).filePath(QStringLiteral("firmware")))},
        {QStringLiteral("ready"), pup != nullptr},
        {QStringLiteral("optional"), false},
        {QStringLiteral("activeId"), pup ? pup->id : QString()},
        {QStringLiteral("activePath"), pup ? QDir::toNativeSeparators(pup->path) : QString()},
        {QStringLiteral("count"), count},
    }};
}

Command command(const Entry& entry, const QString& mode, const QVector<Entry>& entries, const QVariantMap& active,
                const QJsonObject& settings, const QString& root) {
    if (entry.kind != QLatin1String("game") || !entry.ready()) return {{}, QStringLiteral("This game cannot be prepared")};
    QStringList args{QDir(root).filePath(cli_script())};
    if (mode == QLatin1String("prepare")) {
        const Entry* pup = active_firmware(entries, active);
        if (!pup) return {{}, QStringLiteral("Add your PS3UPDAT.PUP on the Firmware page first")};
        const QString modules = settings.value(QStringLiteral("modules")).toObject().value(entry.id).toString();
        if (modules.isEmpty()) return {{}, QStringLiteral("Choose this game's decrypted modules folder first")};
        args << QStringLiteral("prepare-title") << entry.path << QStringLiteral("--modules") << modules
             << QStringLiteral("--firmware") << pup->path;
    } else {
        args << QStringLiteral("play") << entry.path << QStringLiteral("--vsync")
             << (settings.value(QStringLiteral("vsync")).toBool(true) ? QStringLiteral("on") : QStringLiteral("off"));
        const int buffer = settings.value(QStringLiteral("audioBufferMs")).toInt();
        if (buffer >= 10 && buffer <= 500) args << QStringLiteral("--audio-buffer-ms") << QString::number(buffer);
        const QString enter = settings.value(QStringLiteral("enterButton")).toString();
        if (enter == QLatin1String("cross") || enter == QLatin1String("circle")) args << QStringLiteral("--enter-button") << enter;
    }
    return {args, {}};
}

QString initial_stage(const QString& mode) {
    return mode == QLatin1String("play") ? QStringLiteral("Starting the native session") : QStringLiteral("Starting preparation");
}

Stage stage(const QString& line) {
    static const QRegularExpression pattern(QStringLiteral(R"(^\[ps3-native\] stage=(\S+)(?: progress=(\S+))?(?: -> (.*))?$)"));
    const auto match = pattern.match(line);
    if (!match.hasMatch()) return {};
    static const QHash<QString, QString> labels{
        {QStringLiteral("verify-original"), QStringLiteral("Verifying the original")},
        {QStringLiteral("index-modules"), QStringLiteral("Indexing the original modules")},
        {QStringLiteral("ppu-aot"), QStringLiteral("Translating PPU code")},
        {QStringLiteral("spu-aot"), QStringLiteral("Translating SPU code")},
        {QStringLiteral("firmware-aot"), QStringLiteral("Translating firmware modules")},
        {QStringLiteral("configure"), QStringLiteral("Configuring the native build")},
        {QStringLiteral("compile"), QStringLiteral("Compiling the native module")},
        {QStringLiteral("bind"), QStringLiteral("Binding the prepared title")},
        {QStringLiteral("running"), QStringLiteral("Running")},
    };
    Stage s;
    s.matched = true;
    s.id = match.captured(1);
    s.label = labels.value(s.id, match.captured(3).trimmed());
    if (s.label.isEmpty()) s.label = s.id;
    bool ok = false;
    const double p = match.captured(2).toDouble(&ok);
    s.progress = ok && p >= 0 && p <= 1 ? p : -1;
    return s;
}

bool host_supported() {
#if defined(Q_OS_WIN) && (defined(Q_PROCESSOR_X86_64))
    return true;
#else
    return false;
#endif
}
} // namespace nl::console
