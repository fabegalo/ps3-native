#pragma once
// What differs between consoles: content, firmware roles and how the project's
// CLI is invoked. Everything else in the launcher is console-neutral.
#include "entry.hpp"

#include <QJsonObject>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

namespace nl::console {
QVariantMap brand();
// The CLI every command goes through, relative to the project root.
QString cli_script();
// Game folders (disc roots, HDD game folders) and system update files at or below path;
// a folder that is a game is not searched further. Runs on a worker thread.
QStringList find_content(const QString& path, int limit);
// Whether a path is something identify accepts (a game folder, PARAM.SFO or a .PUP).
QString content_root_of(const QString& path); // the entry path for path, or empty
QStringList default_folders(); // relative to the content root, scanned when present
// Executables preparation needs on PATH.
QStringList build_tools();
QStringList file_filters();    // file dialog filters (English; the UI translates them)

// Firmware the user selected, or the first ready one.
const Entry* active_firmware(const QVector<Entry>& entries, const QVariantMap& active);
QVariantList firmware_slots(const QVector<Entry>& entries, const QVariantMap& active, const QString& root);

struct Command {
    QStringList arguments; // after the Python interpreter
    QString error;         // why the entry cannot be prepared or started (English)
};
// mode: "prepare" or "play".
Command command(const Entry& entry, const QString& mode, const QVector<Entry>& entries, const QVariantMap& active,
                const QJsonObject& settings, const QString& root);
// Stage published by the CLI on stderr ("[ps3-native] stage=<id> progress=<p> -> <message>").
struct Stage {
    bool matched{};
    QString id;
    QString label;   // English, translated by the UI
    double progress{-1};
};
Stage stage(const QString& line);
QString initial_stage(const QString& mode);
// Native sessions need a host adapter; the CLI implements Windows x64 first.
bool host_supported();
} // namespace nl::console
