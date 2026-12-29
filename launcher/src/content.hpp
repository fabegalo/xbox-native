#pragma once
// Finds and identifies Xbox content. Identification is the project's own CLI
// (inspect, identify, dashboard); files are only read. Blocking: for worker threads.
#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace nl::content {
// Candidate files under a folder: disc images, the main executable of each extracted
// game or dashboard (its other files are not listed), QCOW2 disks and ROM-sized .bin.
QStringList scan(const QString& folder, int limit);
bool scannable(const QString& file); // would a folder scan list this file?
// One record for apply_probe(). cli: the xbox-native executable, may be empty.
QJsonObject identify(const QString& path, const QString& cli);
// Bytes that preparation copies: the disc image, or the folder of an executable.
qint64 media_bytes(const QString& path);
} // namespace nl::content
