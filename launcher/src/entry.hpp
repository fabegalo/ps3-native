#pragma once
// One library entry: a game folder (disc root or HDD game folder) or a PS3UPDAT.PUP,
// referenced where it is. The launcher stores what the project's CLI (identify)
// reported about it; nothing is copied.
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

namespace nl {
struct Entry {
    QString id;          // stable: derived from the normalized path
    QString path;
    QString kind{QStringLiteral("game")}; // game | firmware
    QString title;
    QString customTitle;
    QString titleId;
    QString appVersion;
    QString category;
    QString firmwareVersion;
    QString status{QStringLiteral("pending")}; // pending | ready | unsupported | invalid | missing
    QString error;       // identify's reason (English)
    QString sha256;
    QString cover;       // ICON0.PNG reported by identify, if any
    QVariantMap profile; // {id, title, evidence, limitations}, empty without a verified profile
    // Last preparation blocker: decrypted original modules the user must supply.
    QString blocker;
    QVariantList missing; // [{name, sha256, kind, hint}]
    bool favorite{};
    qint64 added{};
    qint64 lastPlayed{};
    qint64 preparedAt{};
    qint64 size{};       // of the stamp file (PARAM.SFO or the PUP), for change detection
    qint64 modified{};
    int playCount{};
    QString lastResult;  // ok | blocked | failed | stopped

    [[nodiscard]] QString displayTitle() const { return customTitle.isEmpty() ? title : customTitle; }
    [[nodiscard]] bool ready() const { return status == QLatin1String("ready"); }
    [[nodiscard]] QVariantMap toMap() const;
};

QString entry_id(const QString& path);
QString normalized_path(const QString& path);
// The file whose size and time tell whether an entry changed: PARAM.SFO of a game folder,
// or the entry's own file; empty when it does not exist.
QString stamp_file(const QString& path);
QJsonObject to_json(const Entry& entry);
Entry entry_from_json(const QJsonObject& object);
// Applies one identify record. Keeps user data (favorite, title, history, preparation).
void apply_probe(Entry& entry, const QJsonObject& record);
} // namespace nl
