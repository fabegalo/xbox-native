#pragma once
// What is specific to the original Xbox: branding, the system files page and the
// progress lines of the project's CLI. Everything else in the launcher is neutral.
#include "entry.hpp"

#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

namespace nl::console {
QVariantMap brand();
QStringList default_folders(); // relative to the content root, scanned when present
QStringList file_filters();    // file dialog filters (English; the UI translates them)

// The dashboard the user selected, or the newest ready one.
const Entry* active_firmware(const QVector<Entry>& entries, const QVariantMap& active, const QString& role);
QVariantList firmware_slots(const QVector<Entry>& entries, const QVariantMap& active, const QString& root);

// Why this entry can never be prepared (English), or empty.
QString unpreparable(const Entry& entry);
// Progress label for one line of CLI output, or empty to keep the current one.
QString stage(const QString& line, const QString& mode);
QString initial_stage(const QString& mode);
// Preparation and sessions exist for Windows x64 only; other hosts keep the library.
bool host_supported();
} // namespace nl::console
