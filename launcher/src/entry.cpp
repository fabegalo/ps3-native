#include "entry.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QUrl>

namespace nl {
QString normalized_path(const QString& path) {
    QString clean = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
#ifdef Q_OS_WIN
    clean = clean.toLower();
#endif
    return clean;
}

QString entry_id(const QString& path) {
    return QString::fromLatin1(
        QCryptographicHash::hash(normalized_path(path).toUtf8(), QCryptographicHash::Sha1).toHex().left(16));
}

QString stamp_file(const QString& path) {
    const QFileInfo info(path);
    if (info.isFile()) return info.absoluteFilePath();
    if (!info.isDir()) return {};
    const QDir dir(info.absoluteFilePath());
    for (const auto& relative : {QStringLiteral("PS3_GAME/PARAM.SFO"), QStringLiteral("PARAM.SFO")})
        if (QFileInfo(dir.filePath(relative)).isFile()) return dir.filePath(relative);
    return {};
}

QVariantMap Entry::toMap() const {
    const QFileInfo info(path);
    return {
        {QStringLiteral("id"), id},
        {QStringLiteral("path"), QDir::toNativeSeparators(path)},
        {QStringLiteral("folder"), QDir::toNativeSeparators(info.isDir() ? info.absoluteFilePath() : info.absolutePath())},
        {QStringLiteral("fileName"), info.fileName()},
        {QStringLiteral("kind"), kind},
        {QStringLiteral("title"), displayTitle()},
        {QStringLiteral("titleId"), titleId},
        {QStringLiteral("appVersion"), appVersion},
        {QStringLiteral("category"), category},
        {QStringLiteral("firmwareVersion"), firmwareVersion},
        {QStringLiteral("status"), status},
        {QStringLiteral("error"), error},
        {QStringLiteral("sha256"), sha256},
        {QStringLiteral("cover"), cover},
        {QStringLiteral("profile"), profile},
        {QStringLiteral("blocker"), blocker},
        {QStringLiteral("missing"), missing},
        {QStringLiteral("favorite"), favorite},
        {QStringLiteral("added"), added},
        {QStringLiteral("lastPlayed"), lastPlayed},
        {QStringLiteral("preparedAt"), preparedAt},
        {QStringLiteral("size"), kind == QLatin1String("firmware") ? size : 0},
        {QStringLiteral("playCount"), playCount},
        {QStringLiteral("lastResult"), lastResult},
    };
}

QJsonObject to_json(const Entry& e) {
    QJsonObject o{
        {QStringLiteral("path"), e.path},           {QStringLiteral("kind"), e.kind},
        {QStringLiteral("title"), e.title},         {QStringLiteral("titleId"), e.titleId},
        {QStringLiteral("appVersion"), e.appVersion}, {QStringLiteral("category"), e.category},
        {QStringLiteral("firmwareVersion"), e.firmwareVersion}, {QStringLiteral("status"), e.status},
        {QStringLiteral("error"), e.error},         {QStringLiteral("sha256"), e.sha256},
        {QStringLiteral("cover"), e.cover},         {QStringLiteral("profile"), QJsonObject::fromVariantMap(e.profile)},
        {QStringLiteral("blocker"), e.blocker},     {QStringLiteral("missing"), QJsonArray::fromVariantList(e.missing)},
        {QStringLiteral("favorite"), e.favorite},   {QStringLiteral("added"), e.added},
        {QStringLiteral("lastPlayed"), e.lastPlayed}, {QStringLiteral("preparedAt"), e.preparedAt},
        {QStringLiteral("size"), e.size},           {QStringLiteral("modified"), e.modified},
        {QStringLiteral("playCount"), e.playCount}, {QStringLiteral("lastResult"), e.lastResult},
    };
    if (!e.customTitle.isEmpty()) o.insert(QStringLiteral("customTitle"), e.customTitle);
    return o;
}

Entry entry_from_json(const QJsonObject& o) {
    Entry e;
    e.path = o.value(QStringLiteral("path")).toString();
    e.id = entry_id(e.path);
    e.kind = o.value(QStringLiteral("kind")).toString(QStringLiteral("game"));
    e.title = o.value(QStringLiteral("title")).toString();
    e.customTitle = o.value(QStringLiteral("customTitle")).toString();
    e.titleId = o.value(QStringLiteral("titleId")).toString();
    e.appVersion = o.value(QStringLiteral("appVersion")).toString();
    e.category = o.value(QStringLiteral("category")).toString();
    e.firmwareVersion = o.value(QStringLiteral("firmwareVersion")).toString();
    e.status = o.value(QStringLiteral("status")).toString(QStringLiteral("pending"));
    e.error = o.value(QStringLiteral("error")).toString();
    e.sha256 = o.value(QStringLiteral("sha256")).toString();
    e.cover = o.value(QStringLiteral("cover")).toString();
    e.profile = o.value(QStringLiteral("profile")).toObject().toVariantMap();
    e.blocker = o.value(QStringLiteral("blocker")).toString();
    e.missing = o.value(QStringLiteral("missing")).toArray().toVariantList();
    e.favorite = o.value(QStringLiteral("favorite")).toBool();
    e.added = o.value(QStringLiteral("added")).toInteger();
    e.lastPlayed = o.value(QStringLiteral("lastPlayed")).toInteger();
    e.preparedAt = o.value(QStringLiteral("preparedAt")).toInteger();
    e.size = o.value(QStringLiteral("size")).toInteger();
    e.modified = o.value(QStringLiteral("modified")).toInteger();
    e.playCount = o.value(QStringLiteral("playCount")).toInt();
    e.lastResult = o.value(QStringLiteral("lastResult")).toString();
    if (e.title.isEmpty()) e.title = QFileInfo(e.path).fileName();
    return e;
}

void apply_probe(Entry& e, const QJsonObject& r) {
    const auto text = [&r](const char* key) {
        const auto value = r.value(QLatin1String(key));
        return value.isString() ? value.toString() : value.isDouble() ? QString::number(value.toDouble()) : QString();
    };
    const QString kind = text("kind");
    e.kind = kind == QLatin1String("firmware") ? kind : QStringLiteral("game");
    e.status = kind == QLatin1String("unknown") ? QStringLiteral("invalid") : text("status");
    if (e.status.isEmpty()) e.status = QStringLiteral("invalid");
    e.error = text("reason");
    if (e.status == QLatin1String("invalid") && e.error.isEmpty()) e.error = QStringLiteral("The importer did not accept this file.");
    e.title = text("title");
    if (e.title.isEmpty()) e.title = QFileInfo(e.path).fileName();
    e.titleId = text("title_id");
    e.appVersion = text("app_version");
    e.category = text("category");
    e.firmwareVersion = text("firmware_version");
    e.sha256 = text("sha256");
    e.profile = r.value(QStringLiteral("profile")).toObject().toVariantMap();
    const QString icon = text("icon");
    const QString icon_path = icon.isEmpty() ? QString() : QDir(e.path).absoluteFilePath(icon);
    e.cover = QFileInfo(icon_path).isFile() ? QUrl::fromLocalFile(icon_path).toString() : QString();
}
} // namespace nl
