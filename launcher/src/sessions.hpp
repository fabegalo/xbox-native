#pragma once
// Prepared sessions on disk, one folder per library entry:
//   <root>/<id>/session   published session (media copy, native code, state/ with saves)
//   <root>/<id>/work      output of a preparation in progress
//   <root>/<id>/previous  the session being replaced
//   <root>/<id>/saves     state/ of a session whose preparation was deleted
//   <root>/<id>/logs      logs of the last preparation
// A new preparation replaces a session only once it is complete, and takes over its state,
// so saves and console settings survive. Every step can be resumed after an interruption.
#include <QHash>
#include <QString>
#include <QVariantMap>

namespace nl {
class SessionStore {
public:
    explicit SessionStore(QString root) : root_(std::move(root)) {}
    [[nodiscard]] QString root() const { return root_; }
    [[nodiscard]] QString folder(const QString& id) const;
    [[nodiscard]] QString session(const QString& id) const;
    [[nodiscard]] QString work(const QString& id) const;
    [[nodiscard]] QString logs(const QString& id) const;
    [[nodiscard]] QString state(const QString& id) const; // where the saves are now, or empty

    // "" when nothing is prepared, "ready", or "stale" when the executable, the runtime
    // sources or the SDK differ from the ones in the receipt (the CLI would refuse it).
    [[nodiscard]] QString status(const QString& id, const QString& executable, const QHash<QString, QString>& contract,
                                 const QString& sdk) const;
    [[nodiscard]] qint64 preparedAt(const QString& id) const;

    bool recover(const QString& id) const;             // finish an interrupted publication
    bool publish(const QString& id, QString* error) const; // work/session becomes the session
    void discard(const QString& id) const;             // drop work, keep its logs
    bool remove(const QString& id) const;              // delete the preparation, keep the saves

private:
    void keep_logs(const QString& id) const;
    bool adopt_state(const QString& id) const;
    QString root_;
};
} // namespace nl
