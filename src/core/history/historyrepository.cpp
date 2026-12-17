// SPDX-License-Identifier: GPL-3.0-only
#include "historyrepository.h"
#include <sqlite3.h>
namespace history {
namespace {
constexpr int schemaVersion = 1;
struct Database {
    sqlite3 *handle = nullptr;
    QString error;
    explicit Database(const QString &path, bool writable = false) {
        int mode = writable ? SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE : SQLITE_OPEN_READONLY;
        if (sqlite3_open_v2(path.toUtf8(), &handle, mode, nullptr) != SQLITE_OK) {
            error = handle ? QString::fromUtf8(sqlite3_errmsg(handle)) : "无法打开历史库";
            return;
        }
        sqlite3_busy_timeout(handle, 100);
    }
    ~Database() {
        if (handle)
            sqlite3_close(handle);
    }
    bool exec(const QByteArray &sql) {
        if (!error.isEmpty() || !handle)
            return false;
        if (sqlite3_exec(handle, sql.constData(), nullptr, nullptr, nullptr) != SQLITE_OK) {
            error = QString::fromUtf8(sqlite3_errmsg(handle));
            return false;
        }
        return true;
    }
    void rollback() {
        if (handle)
            sqlite3_exec(handle, "ROLLBACK", nullptr, nullptr, nullptr);
    }
};
struct Query {
    Database &database;
    sqlite3_stmt *value = nullptr;
    Query(Database &db, const char *sql) : database(db) {
        if (db.handle && db.error.isEmpty() &&
            sqlite3_prepare_v2(db.handle, sql, -1, &value, nullptr) != SQLITE_OK)
            db.error = QString::fromUtf8(sqlite3_errmsg(db.handle));
    }
    ~Query() { sqlite3_finalize(value); }
    bool row() {
        if (!value)
            return false;
        int result = sqlite3_step(value);
        if (result != SQLITE_ROW && result != SQLITE_DONE)
            database.error = QString::fromUtf8(sqlite3_errmsg(database.handle));
        return result == SQLITE_ROW;
    }
    void text(int index, const QString &value_) {
        sqlite3_bind_text(value, index, value_.toUtf8(), -1, SQLITE_TRANSIENT);
    }
    void number(int index, qint64 value_) { sqlite3_bind_int64(value, index, value_); }
    void blob(int index, const QByteArray &bytes) {
        sqlite3_bind_blob(value, index, bytes.constData(), bytes.size(), SQLITE_TRANSIENT);
    }
};
QByteArray bytes(sqlite3_stmt *row, int index) {
    return QByteArray(static_cast<const char *>(sqlite3_column_blob(row, index)),
                      sqlite3_column_bytes(row, index));
}
QString text(sqlite3_stmt *row, int index) {
    return QString::fromUtf8(reinterpret_cast<const char *>(sqlite3_column_text(row, index)));
}
int version(Database &db) {
    Query query(db, "PRAGMA user_version");
    return query.row() ? sqlite3_column_int(query.value, 0) : -1;
}
bool schema(Database &db) {
    auto current = version(db);
    if (current > schemaVersion) {
        db.error = "历史库格式来自更新版本，已保留原文件。";
        return false;
    }
    if (current < 0)
        return false;
    if (current == 0) {
        db.exec("PRAGMA auto_vacuum=INCREMENTAL");
        if (!db.exec("BEGIN IMMEDIATE; CREATE TABLE IF NOT EXISTS events(id INTEGER PRIMARY KEY,t "
                     "INTEGER,path TEXT,kind TEXT,b BLOB,a BLOB,available INTEGER); CREATE INDEX IF NOT "
                     "EXISTS events_t ON events(t); CREATE INDEX IF NOT EXISTS events_path_id ON "
                     "events(path,id); CREATE TABLE IF NOT EXISTS baseline(path TEXT PRIMARY KEY,digest "
                     "BLOB,body BLOB); CREATE TABLE IF NOT EXISTS baseline_meta(id TEXT); INSERT INTO "
                     "baseline_meta SELECT lower(hex(randomblob(16))) WHERE NOT EXISTS(SELECT 1 FROM "
                     "baseline_meta) AND EXISTS(SELECT 1 FROM baseline); PRAGMA user_version=1; COMMIT")) {
            db.rollback();
            return false;
        }
        int vacuum = 0;
        {
            Query mode(db, "PRAGMA auto_vacuum");
            if (mode.row())
                vacuum = sqlite3_column_int(mode.value, 0);
        }
        if (vacuum == 0) {
            QElapsedTimer deadline;
            deadline.start();
            sqlite3_progress_handler(
                db.handle, 1000,
                [](void *value) -> int { return static_cast<QElapsedTimer *>(value)->elapsed() > 2000; },
                &deadline);
            // VACUUM is transactional; interruption preserves the migrated database and reusable free pages.
            sqlite3_exec(db.handle, "PRAGMA auto_vacuum=INCREMENTAL; VACUUM", nullptr, nullptr, nullptr);
            sqlite3_progress_handler(db.handle, 0, nullptr, nullptr);
        }
        // Readers do not block the normal writer after migration. Fault tests can select DELETE explicitly.
        db.exec("PRAGMA journal_mode=WAL; PRAGMA wal_autocheckpoint=256");
        if (!db.error.isEmpty())
            return false;
    }
    return db.exec("PRAGMA max_page_count=131072; PRAGMA journal_size_limit=16777216");
}
} // namespace
WriteResult Repository::publish(const QList<Event> &events,
                                const std::optional<BaselineFiles> &capture) const {
    WriteResult result;
    Database db(filename, true);
    if (!schema(db)) {
        result.error = db.error;
        return result;
    }
    if (QFileInfo(filename + "-wal").size() > 256 * 1024 * 1024) {
        result.error = "历史库日志达到磁盘预算，等待其他读取事务释放。";
        return result;
    }
    if (!db.exec("BEGIN IMMEDIATE")) {
        result.error = db.error;
        return result;
    }
    Query insert(db, "INSERT INTO events(t,path,kind,b,a,available) VALUES(?,?,?,?,?,?)");
    bool successful = insert.value;
    qsizetype transactionBytes = 0;
    for (const auto &event : events) {
        if (!successful)
            break;
        sqlite3_reset(insert.value);
        sqlite3_clear_bindings(insert.value);
        insert.number(1, QDateTime::currentSecsSinceEpoch());
        insert.text(2, event.path);
        insert.text(3, event.kind);
        bool available = (!event.before.exists || !event.before.bytes.isNull()) &&
                         (!event.after.exists || !event.after.bytes.isNull());
        auto payload = event.before.bytes.size() + event.after.bytes.size();
        available &= transactionBytes + payload <= 16 * 1024 * 1024;
        if (available) {
            transactionBytes += payload;
            if (event.before.exists)
                insert.blob(4, event.before.bytes);
            if (event.after.exists)
                insert.blob(5, event.after.bytes);
        }
        sqlite3_bind_int(insert.value, 6, available);
        successful = sqlite3_step(insert.value) == SQLITE_DONE;
    }
    QString candidate;
    if (successful && capture) {
        successful = db.exec("DELETE FROM baseline; DELETE FROM baseline_meta");
        Query put(db, "INSERT INTO baseline VALUES(?,?,?)");
        successful &= put.value != nullptr;
        for (auto it = capture->cbegin(); successful && it != capture->cend(); ++it) {
            sqlite3_reset(put.value);
            sqlite3_clear_bindings(put.value);
            put.text(1, it.key());
            put.blob(2, it->revision);
            if (!it->bytes.isNull())
                put.blob(3, it->bytes);
            successful = sqlite3_step(put.value) == SQLITE_DONE;
        }
        candidate = QUuid::createUuid().toString(QUuid::WithoutBraces);
        Query meta(db, "INSERT INTO baseline_meta VALUES(?)");
        if (!meta.value)
            successful = false;
        else {
            meta.text(1, candidate);
            successful &= sqlite3_step(meta.value) == SQLITE_DONE;
        }
    }
    if (successful) {
        Query expired(db, "DELETE FROM events WHERE t<=?");
        if (!expired.value)
            successful = false;
        else {
            expired.number(1, QDateTime::currentSecsSinceEpoch() - policy.retentionSeconds);
            successful = sqlite3_step(expired.value) == SQLITE_DONE;
        }
    }
    qint64 cutoff = 0;
    if (successful) {
        Query budget(db,
                     "SELECT id,coalesce(length(b),0)+coalesce(length(a),0) FROM events ORDER BY id DESC");
        qint64 bytes = 0;
        int count = 0;
        while (budget.row()) {
            bytes += sqlite3_column_int64(budget.value, 1);
            if (++count > policy.maximumEvents || bytes > policy.payloadBytes) {
                cutoff = sqlite3_column_int64(budget.value, 0);
                break;
            }
        }
    }
    if (cutoff && successful) {
        Query trim(db, "DELETE FROM events WHERE id<=?");
        if (!trim.value)
            successful = false;
        else {
            trim.number(1, cutoff);
            successful = sqlite3_step(trim.value) == SQLITE_DONE;
        }
    }
    if (successful)
        successful = db.exec("COMMIT");
    if (!successful) {
        if (db.error.isEmpty())
            db.error = QString::fromUtf8(sqlite3_errmsg(db.handle));
        db.rollback();
        result.error = "历史或快照未提交：" + db.error;
        return result;
    }
    result.capturedId = candidate;
    // Bounded maintenance; free pages are reclaimed incrementally, not a full VACUUM on every scan.
    db.exec("PRAGMA wal_checkpoint(PASSIVE)");
    db.exec("PRAGMA incremental_vacuum(128)");
    return result;
}
Baseline Repository::baseline() const {
    Baseline result;
    Database db(filename);
    if (::history::version(db) > schemaVersion || !db.exec("BEGIN")) {
        result.error = db.error;
        return result;
    }
    Query token(db, "SELECT id FROM baseline_meta");
    if (!token.row())
        return result;
    result.id = text(token.value, 0);
    Query rows(db, "SELECT path,digest FROM baseline");
    while (rows.row())
        result.files.insert(text(rows.value, 0), {bytes(rows.value, 1), {}});
    result.error = db.error;
    return result;
}
QByteArray Repository::original(const QString &id, const QString &path, bool &ok) const {
    ok = false;
    Database db(filename);
    if (::history::version(db) > schemaVersion || !db.exec("BEGIN"))
        return {};
    Query token(db, "SELECT id FROM baseline_meta");
    if (!token.row() || text(token.value, 0) != id)
        return {};
    Query row(db, "SELECT body FROM baseline WHERE path=?");
    if (!row.value)
        return {};
    row.text(1, path);
    if (!row.row() || sqlite3_column_type(row.value, 0) == SQLITE_NULL)
        return {};
    ok = true;
    return bytes(row.value, 0);
}
QList<Record> Repository::page(const QString &path, qint64 before) const {
    Database db(filename);
    QList<Record> result;
    if (::history::version(db) > schemaVersion)
        return result;
    auto sql =
        path.isEmpty()
            ? "SELECT id,path,kind,t FROM events WHERE t>? AND id<? ORDER BY id DESC LIMIT 200"
            : "SELECT id,path,kind,t FROM events WHERE t>? AND id<? AND path=? ORDER BY id DESC LIMIT 200";
    Query query(db, sql);
    if (!query.value)
        return result;
    query.number(1, QDateTime::currentSecsSinceEpoch() - policy.retentionSeconds);
    query.number(2, before);
    if (!path.isEmpty())
        query.text(3, path);
    while (query.row())
        result << Record{sqlite3_column_int64(query.value, 0), text(query.value, 1), text(query.value, 2),
                         sqlite3_column_int64(query.value, 3)};
    return result;
}
Version Repository::version(qint64 id) const {
    Database db(filename);
    Version result;
    if (::history::version(db) > schemaVersion) {
        result.error = "历史库格式来自更新版本";
        return result;
    }
    Query query(db, "SELECT b,a,available FROM events WHERE id=? AND t>?");
    if (!query.value) {
        result.error = db.error;
        return result;
    }
    query.number(1, id);
    query.number(2, QDateTime::currentSecsSinceEpoch() - policy.retentionSeconds);
    if (query.row())
        result = {bytes(query.value, 0), bytes(query.value, 1), bool(sqlite3_column_int(query.value, 2)), {}};
    return result;
}
} // namespace history
