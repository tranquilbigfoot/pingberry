#include "Database.hpp"
#include "BackupCrypto.hpp"

#include <QFile>
#include <QDateTime>
#include <QDebug>
#include <QElapsedTimer>
#include <stdint.h>

Database::Database(QObject *parent)
    : QObject(parent)
    , mTransactionDepth(0)
{
    static int count = 0;
    mConnection = "matrixclient" + QString::number(++count);
}

Database::~Database()
{
    close();
    mDb = QSqlDatabase(); // removeDatabase() wants nothing to refer to it any more
    QSqlDatabase::removeDatabase(mConnection);
}

void Database::log(const QString &msg)
{
    qDebug() << "[DB]" << msg;
}

bool Database::open(const QString &path)
{
    close();
    if (!mDb.isValid())
        mDb = QSqlDatabase::addDatabase("QSQLITE", mConnection);
    mDb.setDatabaseName(path);

    if (!mDb.open()) {
        log("Failed to open database: " + mDb.lastError().text());
        return false;
    }

    log("Database opened at: " + path);
    return migrate();
}

QString Database::findRoomIn(const QString &path, const QString &text)
{
    QString found;
    if (!QFile::exists(path)) return found;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "other_account");
        db.setDatabaseName(path);
        if (db.open()) {
            QSqlQuery q(db);
            q.exec("SELECT room_id FROM rooms");
            while (found.isEmpty() && q.next()) {
                if (text.contains(q.value(0).toString()))
                    found = q.value(0).toString();
            }
            q.finish();
            db.close();
        }
    } // removeDatabase() wants nothing to refer to it any more
    QSqlDatabase::removeDatabase("other_account");
    return found;
}

void Database::close()
{
    if (mDb.isOpen())
        mDb.close();
    mTransactionDepth = 0;
}

bool Database::isOpen() const
{
    return mDb.isOpen();
}

bool Database::migrate()
{
    QSqlQuery q(mDb);

    // Enable WAL mode for better concurrent performance
    q.exec("PRAGMA journal_mode=WAL");
    q.exec("PRAGMA foreign_keys=ON");

    // Version table to track schema migrations
    q.exec("CREATE TABLE IF NOT EXISTS schema_version ("
           "  version INTEGER PRIMARY KEY"
           ")");

    int currentVersion = 0;
    if (q.exec("SELECT version FROM schema_version ORDER BY version DESC LIMIT 1") && q.next())
        currentVersion = q.value(0).toInt();

    QString sqlite;
    if (q.exec("SELECT sqlite_version()") && q.next())
        sqlite = q.value(0).toString();
    q.finish(); // SQLite drops no index while a query is still open

    mStatus = "schema " + QString::number(currentVersion) + ", SQLite " + sqlite;
    log(mStatus);

    // Version 1 - base schema
    if (currentVersion < 1) {
        log("Migrating to schema v1...");

        bool ok = true;

        ok &= q.exec("CREATE TABLE IF NOT EXISTS rooms ("
                     "  room_id      TEXT PRIMARY KEY,"
                     "  display_name TEXT NOT NULL DEFAULT '',"
                     "  updated_at   INTEGER NOT NULL DEFAULT 0"
                     ")");

        ok &= q.exec("CREATE TABLE IF NOT EXISTS room_members ("
                     "  room_id  TEXT NOT NULL,"
                     "  user_id  TEXT NOT NULL,"
                     "  PRIMARY KEY (room_id, user_id),"
                     "  FOREIGN KEY (room_id) REFERENCES rooms(room_id)"
                     ")");

        ok &= q.exec("CREATE TABLE IF NOT EXISTS messages ("
                     "  event_id   TEXT PRIMARY KEY,"
                     "  room_id    TEXT NOT NULL,"
                     "  sender     TEXT NOT NULL,"
                     "  body       TEXT NOT NULL,"
                     "  timestamp  INTEGER NOT NULL DEFAULT 0,"
                     "  msg_type   TEXT NOT NULL DEFAULT 'm.text',"
                     "  FOREIGN KEY (room_id) REFERENCES rooms(room_id)"
                     ")");

        ok &= q.exec("CREATE INDEX IF NOT EXISTS idx_messages_room "
                     "ON messages(room_id, timestamp)");

        ok &= q.exec("CREATE TABLE IF NOT EXISTS sync_state ("
                     "  key   TEXT PRIMARY KEY,"
                     "  value TEXT NOT NULL"
                     ")");

        // E2EE tables - created now so we don't need to migrate later
        ok &= q.exec("CREATE TABLE IF NOT EXISTS own_device_keys ("
                     "  device_id       TEXT PRIMARY KEY,"
                     "  ed25519_pub     TEXT NOT NULL,"
                     "  curve25519_pub  TEXT NOT NULL,"
                     "  ed25519_priv    TEXT NOT NULL,"
                     "  curve25519_priv TEXT NOT NULL,"
                     "  created_at      INTEGER NOT NULL DEFAULT 0"
                     ")");

        ok &= q.exec("CREATE TABLE IF NOT EXISTS olm_sessions ("
                     "  session_id   TEXT PRIMARY KEY,"
                     "  device_key   TEXT NOT NULL,"
                     "  session_data TEXT NOT NULL,"
                     "  updated_at   INTEGER NOT NULL DEFAULT 0"
                     ")");

        ok &= q.exec("CREATE INDEX IF NOT EXISTS idx_olm_device "
                     "ON olm_sessions(device_key)");

        ok &= q.exec("CREATE TABLE IF NOT EXISTS megolm_inbound_sessions ("
                     "  session_id   TEXT NOT NULL,"
                     "  room_id      TEXT NOT NULL,"
                     "  sender_key   TEXT NOT NULL,"
                     "  session_data TEXT NOT NULL,"
                     "  updated_at   INTEGER NOT NULL DEFAULT 0,"
                     "  PRIMARY KEY (session_id, sender_key)"
                     ")");

        ok &= q.exec("CREATE TABLE IF NOT EXISTS megolm_outbound_sessions ("
                     "  room_id      TEXT PRIMARY KEY,"
                     "  session_id   TEXT NOT NULL,"
                     "  session_data TEXT NOT NULL,"
                     "  message_index INTEGER NOT NULL DEFAULT 0,"
                     "  created_at   INTEGER NOT NULL DEFAULT 0"
                     ")");

        ok &= q.exec("CREATE TABLE IF NOT EXISTS device_keys ("
                     "  user_id       TEXT NOT NULL,"
                     "  device_id     TEXT NOT NULL,"
                     "  ed25519_key   TEXT NOT NULL,"
                     "  curve25519_key TEXT NOT NULL,"
                     "  updated_at    INTEGER NOT NULL DEFAULT 0,"
                     "  PRIMARY KEY (user_id, device_id)"
                     ")");

        if (!ok) {
            log("Migration v1 failed: " + q.lastError().text());
            return false;
        }

        q.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(1)");
        log("Migration to v1 complete");
    }

    if (currentVersion < 2) {
        log("Migrating to schema v2...");
        QSqlQuery q2(mDb);
        bool ok = true;
        ok &= q2.exec("ALTER TABLE messages ADD COLUMN algorithm  TEXT");
        ok &= q2.exec("ALTER TABLE messages ADD COLUMN sender_key TEXT");
        ok &= q2.exec("ALTER TABLE messages ADD COLUMN session_id TEXT");
        ok &= q2.exec("ALTER TABLE messages ADD COLUMN ciphertext TEXT");

        if (!ok) {
            log("Migration v2 failed: " + q2.lastError().text());
            return false;
        }

        q2.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(2)");
        log("Migration to v2 complete");
    }

    // Version 3 - Multimedia support (msg_type, url)
    if (currentVersion < 3) {
        log("Migrating to schema v3...");
        QSqlQuery q3(mDb);
        
        // Execute each ALTER separately and ignore "duplicate column" errors
        q3.exec("ALTER TABLE messages ADD COLUMN msg_type TEXT DEFAULT 'm.text'");
        q3.exec("ALTER TABLE messages ADD COLUMN url      TEXT");

        // Set version 3 regardless (if they already exist, we are good)
        q3.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(3)");
        log("Migration to v3 complete (resilient)");
    }

    // Version 4 - Audio duration support
    if (currentVersion < 4) {
        log("Migrating to schema v4...");
        QSqlQuery q4(mDb);
        q4.exec("ALTER TABLE messages ADD COLUMN duration INTEGER DEFAULT 0");
        q4.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(4)");
        log("Migration to v4 complete");
    }

    // Version 5 - Read receipts support
    if (currentVersion < 5) {
        log("Migrating to schema v5...");
        QSqlQuery q5(mDb);
        q5.exec("ALTER TABLE messages ADD COLUMN read_by_others INTEGER DEFAULT 0");
        q5.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(5)");
        log("Migration to v5 complete");
    }

    // Version 6 - Megolm session origin, needed for key backup
    if (currentVersion < 6) {
        log("Migrating to schema v6...");
        QSqlQuery q6(mDb);
        q6.exec("ALTER TABLE megolm_inbound_sessions ADD COLUMN claimed_ed25519  TEXT");
        q6.exec("ALTER TABLE megolm_inbound_sessions ADD COLUMN forwarding_chain TEXT");
        q6.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(6)");
        log("Migration to v6 complete");
    }

    // Version 7 - Outbound room keys made by older versions came from a
    // predictable generator. Drop them so the next message creates a new one.
    if (currentVersion < 7) {
        log("Migrating to schema v7...");
        QSqlQuery q7(mDb);
        if (!q7.exec("DELETE FROM megolm_outbound_sessions")) {
            log("Migration v7 failed: " + q7.lastError().text());
            return false;
        }
        q7.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(7)");
        log("Migration to v7 complete");
    }

    // Version 8 - Room avatars. NULL = not looked up yet, '' = has none
    if (currentVersion < 8) {
        log("Migrating to schema v8...");
        QSqlQuery q8(mDb);
        q8.exec("ALTER TABLE rooms ADD COLUMN avatar_url TEXT");
        q8.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(8)");
        log("Migration to v8 complete");
    }

    // Version 9 - Invites
    if (currentVersion < 9) {
        log("Migrating to schema v9...");
        QSqlQuery q9(mDb);
        if (!q9.exec("CREATE TABLE IF NOT EXISTS invites ("
                     "  room_id     TEXT PRIMARY KEY,"
                     "  name        TEXT NOT NULL,"
                     "  inviter     TEXT NOT NULL,"
                     "  is_direct   INTEGER NOT NULL DEFAULT 0,"
                     "  received_at INTEGER NOT NULL DEFAULT 0"
                     ")")) {
            log("Migration v9 failed: " + q9.lastError().text());
            return false;
        }
        q9.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(9)");
        log("Migration to v9 complete");
    }

    // Version 10 - Display names, and whether devices are verified. -1 = not
    // checked yet
    if (currentVersion < 10) {
        log("Migrating to schema v10...");
        QSqlQuery q10(mDb);
        q10.exec("ALTER TABLE device_keys ADD COLUMN verified INTEGER NOT NULL DEFAULT -1");
        if (!q10.exec("CREATE TABLE IF NOT EXISTS member_names ("
                      "  room_id TEXT NOT NULL,"
                      "  user_id TEXT NOT NULL,"
                      "  name    TEXT NOT NULL,"
                      "  PRIMARY KEY (room_id, user_id)"
                      ")")) {
            log("Migration v10 failed: " + q10.lastError().text());
            return false;
        }
        q10.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(10)");
        log("Migration to v10 complete");
    }

    // Version 11 - Reactions
    if (currentVersion < 11) {
        log("Migrating to schema v11...");
        QSqlQuery q11(mDb);
        if (!q11.exec("CREATE TABLE IF NOT EXISTS reactions ("
                      "  event_id  TEXT PRIMARY KEY,"
                      "  room_id   TEXT NOT NULL,"
                      "  target_id TEXT NOT NULL,"
                      "  sender    TEXT NOT NULL,"
                      "  reaction  TEXT NOT NULL,"
                      "  timestamp INTEGER NOT NULL DEFAULT 0"
                      ")") ||
            !q11.exec("CREATE INDEX IF NOT EXISTS idx_reactions_target ON reactions(target_id)")) {
            log("Migration v11 failed: " + q11.lastError().text());
            return false;
        }
        q11.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(11)");
        log("Migration to v11 complete");
    }

    // Version 12 - Edits. original_body is only set while a message shows an edit
    if (currentVersion < 12) {
        log("Migrating to schema v12...");
        QSqlQuery q12(mDb);
        q12.exec("ALTER TABLE messages ADD COLUMN original_body TEXT");
        if (!q12.exec("CREATE TABLE IF NOT EXISTS edits ("
                      "  event_id  TEXT PRIMARY KEY,"
                      "  room_id   TEXT NOT NULL,"
                      "  target_id TEXT NOT NULL,"
                      "  sender    TEXT NOT NULL,"
                      "  body      TEXT,"
                      "  encrypted INTEGER NOT NULL DEFAULT 0,"
                      "  timestamp INTEGER NOT NULL DEFAULT 0"
                      ")") ||
            !q12.exec("CREATE INDEX IF NOT EXISTS idx_edits_target ON edits(target_id)")) {
            log("Migration v12 failed: " + q12.lastError().text());
            return false;
        }
        q12.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(12)");
        log("Migration to v12 complete");
    }

    // Version 13 - Spaces
    if (currentVersion < 13) {
        log("Migrating to schema v13...");
        QSqlQuery q13(mDb);
        q13.exec("ALTER TABLE rooms ADD COLUMN is_space INTEGER NOT NULL DEFAULT 0");
        q13.exec("ALTER TABLE invites ADD COLUMN is_space INTEGER NOT NULL DEFAULT 0");
        if (!q13.exec("CREATE TABLE IF NOT EXISTS space_children ("
                      "  space_id TEXT NOT NULL,"
                      "  child_id TEXT NOT NULL,"
                      "  PRIMARY KEY (space_id, child_id)"
                      ")")) {
            log("Migration v13 failed: " + q13.lastError().text());
            return false;
        }
        q13.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(13)");
        log("Migration to v13 complete");
    }

    // Version 14 - Replies and threads
    if (currentVersion < 14) {
        log("Migrating to schema v14...");
        QSqlQuery q14(mDb);
        if (!q14.exec("CREATE TABLE IF NOT EXISTS relations ("
                      "  event_id    TEXT PRIMARY KEY,"
                      "  room_id     TEXT NOT NULL,"
                      "  reply_to    TEXT NOT NULL,"
                      "  thread_root TEXT NOT NULL"
                      ")") ||
            !q14.exec("CREATE INDEX IF NOT EXISTS idx_relations_thread ON relations(thread_root)")) {
            log("Migration v14 failed: " + q14.lastError().text());
            return false;
        }
        q14.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(14)");
        log("Migration to v14 complete");
    }

    // Version 15 - Previews of videos
    if (currentVersion < 15) {
        log("Migrating to schema v15...");
        QSqlQuery q15(mDb);
        q15.exec("ALTER TABLE messages ADD COLUMN thumb_url TEXT");
        q15.exec("ALTER TABLE messages ADD COLUMN thumb_info TEXT");
        q15.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(15)");
        log("Migration to v15 complete");
    }

    // Version 16 - Pictures of people. NULL = not looked up yet, '' = has none
    if (currentVersion < 16) {
        log("Migrating to schema v16...");
        QSqlQuery q16(mDb);
        q16.exec("ALTER TABLE member_names ADD COLUMN avatar_url TEXT");
        q16.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(16)");
        log("Migration to v16 complete");
    }

    // Version 17 - New keys for all chats, as the old ones were also given to our
    // own devices that are not verified
    if (currentVersion < 17) {
        log("Migrating to schema v17...");
        clearOutboundMegolmSessions();
        QSqlQuery q17(mDb);
        q17.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(17)");
        log("Migration to v17 complete");
    }

    // Version 18 - Indexes for what was looked up by reading every message
    if (currentVersion < 18) {
        log("Migrating to schema v18...");
        QSqlQuery q18(mDb);
        q18.exec("CREATE INDEX IF NOT EXISTS idx_messages_session ON messages(session_id)");
        q18.exec("CREATE INDEX IF NOT EXISTS idx_messages_url ON messages(url)");
        q18.exec("CREATE INDEX IF NOT EXISTS idx_messages_thumb ON messages(thumb_url)");
        q18.exec("CREATE INDEX IF NOT EXISTS idx_member_names ON member_names(room_id, name)");
        q18.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(18)");
        log("Migration to v18 complete");
    }

    // Version 19 - Which key backup a message key is saved in. The backup is read once
    // more, to find out about the ones we have.
    if (currentVersion < 19) {
        log("Migrating to schema v19...");
        QSqlQuery q19(mDb);
        q19.exec("ALTER TABLE megolm_inbound_sessions ADD COLUMN backup_version TEXT NOT NULL DEFAULT ''");
        q19.exec("CREATE INDEX IF NOT EXISTS idx_megolm_backup ON megolm_inbound_sessions(backup_version)");
        q19.exec("DELETE FROM sync_state WHERE key='backup_state'");
        q19.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(19)");
        log("Migration to v19 complete");
    }

    // Version 20 - Formatted text, of messages and of edits. shown_edit is the edit that
    // the text of a message is from.
    if (currentVersion < 20) {
        log("Migrating to schema v20...");
        QSqlQuery q20(mDb);
        if (!q20.exec("CREATE TABLE IF NOT EXISTS formats ("
                      "  event_id  TEXT PRIMARY KEY,"
                      "  room_id   TEXT NOT NULL,"
                      "  html      TEXT NOT NULL,"
                      "  encrypted INTEGER NOT NULL DEFAULT 0"
                      ")")) {
            log("Migration v20 failed: " + q20.lastError().text());
            return false;
        }
        q20.exec("ALTER TABLE messages ADD COLUMN shown_edit TEXT");
        q20.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(20)");
        log("Migration to v20 complete");
    }

    // Version 21 - People who are blocked
    if (currentVersion < 21) {
        log("Migrating to schema v21...");
        QSqlQuery q21(mDb);
        if (!q21.exec("CREATE TABLE IF NOT EXISTS blocked_users (user_id TEXT PRIMARY KEY)")) {
            log("Migration v21 failed: " + q21.lastError().text());
            return false;
        }
        q21.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(21)");
        log("Migration to v21 complete");
    }

    // Version 22 - Who has read how far
    if (currentVersion < 22) {
        log("Migrating to schema v22...");
        QSqlQuery q22(mDb);
        if (!q22.exec("CREATE TABLE IF NOT EXISTS receipts ("
                      "  room_id  TEXT NOT NULL,"
                      "  user_id  TEXT NOT NULL,"
                      "  thread   TEXT NOT NULL,"
                      "  event_id TEXT NOT NULL,"
                      "  up_to    INTEGER NOT NULL DEFAULT 0,"
                      "  read_at  INTEGER NOT NULL DEFAULT 0,"
                      "  PRIMARY KEY(room_id, user_id, thread)"
                      ")")) {
            log("Migration v22 failed: " + q22.lastError().text());
            return false;
        }
        q22.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(22)");
        log("Migration to v22 complete");
    }

    // Version 23 - The signing keys of other people. New keys for all chats, as the old ones
    // were also given to devices that their owners haven't verified.
    if (currentVersion < 23) {
        log("Migrating to schema v23...");
        QSqlQuery q23(mDb);
        if (!q23.exec("CREATE TABLE IF NOT EXISTS identities ("
                      "  user_id          TEXT PRIMARY KEY,"
                      "  master_key       TEXT NOT NULL,"
                      "  changed          INTEGER NOT NULL DEFAULT 0,"
                      "  unreachable_seen INTEGER NOT NULL DEFAULT 0"
                      ")")) {
            log("Migration v23 failed: " + q23.lastError().text());
            return false;
        }
        clearOutboundMegolmSessions();
        q23.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(23)");
        log("Migration to v23 complete");
    }

    // Version 24 - The index of the messages has the order of queryMessages(), with the event ID.
    // SQLite before 2014, as in the SDK, otherwise sorts a whole chat to show the newest messages.
    // The one of a phone with 10.3.3 (3.8.7.1) hardly gains from it.
    if (currentVersion < 24) {
        log("Migrating to schema v24...");
        QElapsedTimer timer;
        timer.start();
        QSqlQuery q24(mDb);
        if (q24.exec("CREATE INDEX IF NOT EXISTS idx_messages_page ON messages(room_id, timestamp, event_id)") &&
            q24.exec("DROP INDEX IF EXISTS idx_messages_room")) {
            q24.exec("INSERT OR REPLACE INTO schema_version(version) VALUES(24)");
            mStatus += ", migrated to 24 in " + QString::number(timer.elapsed()) + " ms";
            log("Migration to v24 complete");
        } else {
            // Everything works without it, only slower, as on a full phone. The next start tries again.
            mStatus += ", migration to 24 failed: " + q24.lastError().text();
            log("Migration v24 failed: " + q24.lastError().text());
        }
    }

    return true;
}

// ---------------------------------------------------------------------------
// Rooms
// ---------------------------------------------------------------------------

bool Database::saveRoom(const QString &roomId, const QString &displayName)
{
    QSqlQuery q(mDb);
    q.prepare("INSERT OR IGNORE INTO rooms(room_id, display_name, updated_at) "
              "VALUES(:id, :name, :ts)");
    q.bindValue(":id",   roomId);
    q.bindValue(":name", displayName);
    q.bindValue(":ts",   QDateTime::currentMSecsSinceEpoch());
    if (!q.exec()) {
        log("saveRoom error: " + q.lastError().text());
        return false;
    }
    return q.numRowsAffected() > 0;
}

void Database::updateRoomName(const QString &roomId, const QString &displayName)
{
    QSqlQuery q(mDb);
    q.prepare("UPDATE rooms SET display_name=:name, updated_at=:ts WHERE room_id=:id");
    q.bindValue(":name", displayName);
    q.bindValue(":ts",   QDateTime::currentMSecsSinceEpoch());
    q.bindValue(":id",   roomId);
    if (!q.exec())
        log("updateRoomName error: " + q.lastError().text());
}

bool Database::setSpace(const QString &roomId)
{
    QSqlQuery q(mDb);
    q.prepare("UPDATE rooms SET is_space=1 WHERE room_id=:id");
    q.bindValue(":id", roomId);
    if (!q.exec()) {
        log("setSpace error: " + q.lastError().text());
        return false;
    }
    return q.numRowsAffected() > 0;
}

QStringList Database::loadSpaces()
{
    QStringList spaces;
    QSqlQuery q(mDb);
    q.exec("SELECT room_id FROM rooms WHERE is_space=1");
    while (q.next())
        spaces << q.value(0).toString();
    return spaces;
}

void Database::saveSpaceChild(const QString &spaceId, const QString &childId, bool present)
{
    QSqlQuery q(mDb);
    if (present)
        q.prepare("INSERT OR IGNORE INTO space_children(space_id, child_id) VALUES(:sid, :cid)");
    else
        q.prepare("DELETE FROM space_children WHERE space_id=:sid AND child_id=:cid");
    q.bindValue(":sid", spaceId);
    q.bindValue(":cid", childId);
    if (!q.exec())
        log("saveSpaceChild error: " + q.lastError().text());
}

QStringList Database::loadSpaceChildren(const QString &spaceId)
{
    QStringList children;
    QSqlQuery q(mDb);
    q.prepare("SELECT child_id FROM space_children WHERE space_id=:sid");
    q.bindValue(":sid", spaceId);
    q.exec();
    while (q.next())
        children << q.value(0).toString();
    return children;
}

bool Database::deleteRoom(const QString &roomId)
{
    // The room last, as the others refer to it
    QStringList tables;
    tables << "messages" << "room_members" << "member_names" << "reactions"
           << "edits" << "relations" << "formats" << "receipts" << "megolm_outbound_sessions" << "rooms";

    beginTransaction();
    int deleted = 0;
    foreach (const QString &table, tables) {
        QSqlQuery q(mDb);
        q.prepare("DELETE FROM " + table + " WHERE room_id=:id");
        q.bindValue(":id", roomId);
        if (!q.exec()) {
            log("deleteRoom error: " + q.lastError().text());
            rollbackTransaction();
            return false;
        }
        deleted = q.numRowsAffected();
    }
    QSqlQuery children(mDb);
    children.prepare("DELETE FROM space_children WHERE space_id=:id");
    children.bindValue(":id", roomId);
    children.exec();
    // So that everything is loaded again after joining again
    QStringList flags;
    flags << "history:" << "preview:" << "unread:" << "latest_event:" << "read_event:"
          << "history_from:" << "older_token:" << "members:" << "named:" << "replaced:" << "pinned:" << "marked:" << "tag:" << "receipts:" << "mute:" << "draft:";
    foreach (const QString &flag, flags) {
        QSqlQuery q(mDb);
        q.prepare("DELETE FROM sync_state WHERE key=:key");
        q.bindValue(":key", flag + roomId);
        q.exec();
    }
    foreach (const QString &thread, loadSyncStates("draft:" + roomId + " ").keys())
        removeSyncState("draft:" + roomId + " " + thread);
    commitTransaction();
    return deleted > 0; // the row in rooms
}

QStringList Database::loadMediaUrls(const QString &roomId)
{
    QStringList urls;
    QSqlQuery q(mDb);
    q.prepare("SELECT url, thumb_url FROM messages WHERE room_id=:id AND url<>''");
    q.bindValue(":id", roomId);
    q.exec();
    while (q.next()) {
        urls << q.value(0).toString();
        if (!q.value(1).toString().isEmpty())
            urls << q.value(1).toString();
    }
    return urls;
}

QStringList Database::loadSentMediaUrls(const QString &ownId)
{
    QStringList urls;
    QSqlQuery q(mDb);
    q.prepare("SELECT url, thumb_url FROM messages WHERE sender=:own AND url<>'' "
              "AND (ciphertext IS NULL OR ciphertext='')");
    q.bindValue(":own", ownId);
    q.exec();
    while (q.next()) {
        urls << q.value(0).toString();
        if (!q.value(1).toString().isEmpty())
            urls << q.value(1).toString();
    }
    return urls;
}

static const char *NOT_BLOCKED = "AND sender NOT IN (SELECT user_id FROM blocked_users) ";

int Database::countNewerMessages(const QString &roomId, const QString &ownId,
                                 const QString &eventId, qint64 time)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT COUNT(*) FROM messages WHERE room_id=:rid AND sender<>:own "
              "AND body<>'' AND msg_type NOT IN ('m.status','m.edit','m.deleted') "
              + QString(NOT_BLOCKED) +
              "AND timestamp>COALESCE("
              "(SELECT timestamp FROM messages WHERE event_id=:eid), :ts)");
    q.bindValue(":rid", roomId);
    q.bindValue(":own", ownId);
    q.bindValue(":eid", eventId);
    q.bindValue(":ts",  time);
    q.exec();
    return q.next() ? q.value(0).toInt() : 0;
}

QString Database::latestEventId(const QString &roomId)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT event_id FROM messages WHERE room_id=:rid ORDER BY timestamp DESC LIMIT 1");
    q.bindValue(":rid", roomId);
    q.exec();
    return q.next() ? q.value(0).toString() : QString();
}

void Database::saveInvite(const QString &roomId, const QString &name,
                          const QString &inviter, bool direct, bool space)
{
    QSqlQuery q(mDb);
    q.prepare("INSERT OR REPLACE INTO invites(room_id, name, inviter, is_direct, is_space, received_at) "
              "VALUES(:id, :name, :inviter, :direct, :space, :ts)");
    q.bindValue(":id",      roomId);
    q.bindValue(":name",    name);
    q.bindValue(":inviter", inviter);
    q.bindValue(":direct",  direct ? 1 : 0);
    q.bindValue(":space",   space ? 1 : 0);
    q.bindValue(":ts",      QDateTime::currentMSecsSinceEpoch());
    if (!q.exec())
        log("saveInvite error: " + q.lastError().text());
}

QVariantList Database::loadInvites()
{
    QVariantList invites;
    QSqlQuery q(mDb);
    q.exec("SELECT room_id, name, inviter, is_direct, is_space FROM invites ORDER BY received_at DESC");
    while (q.next()) {
        QVariantMap invite;
        invite["roomId"]  = q.value(0).toString();
        invite["name"]    = q.value(1).toString();
        invite["inviter"] = q.value(2).toString();
        invite["direct"]  = q.value(3).toInt() != 0;
        invite["space"]   = q.value(4).toInt() != 0;
        invites.append(invite);
    }
    return invites;
}

QVariantMap Database::loadInvite(const QString &roomId)
{
    foreach (const QVariant &v, loadInvites()) {
        if (v.toMap()["roomId"].toString() == roomId) return v.toMap();
    }
    return QVariantMap();
}

bool Database::removeInvite(const QString &roomId)
{
    QSqlQuery q(mDb);
    q.prepare("DELETE FROM invites WHERE room_id=:id");
    q.bindValue(":id", roomId);
    return q.exec() && q.numRowsAffected() > 0;
}

void Database::saveRoomAvatar(const QString &roomId, const QString &avatarUrl)
{
    QSqlQuery q(mDb);
    q.prepare("UPDATE rooms SET avatar_url=:url WHERE room_id=:id");
    // A null QString would be stored as NULL, which means "not looked up"
    q.bindValue(":url", avatarUrl.isEmpty() ? QString("") : avatarUrl);
    q.bindValue(":id",  roomId);
    if (!q.exec())
        log("saveRoomAvatar error: " + q.lastError().text());
}

void Database::saveBlocked(const QStringList &userIds)
{
    beginTransaction();
    QSqlQuery q(mDb);
    q.exec("DELETE FROM blocked_users");
    q.prepare("INSERT OR IGNORE INTO blocked_users(user_id) VALUES(:uid)");
    foreach (const QString &userId, userIds) {
        q.bindValue(":uid", userId);
        if (!q.exec())
            log("saveBlocked error: " + q.lastError().text());
    }
    commitTransaction();
}

QStringList Database::loadBlocked()
{
    QStringList userIds;
    QSqlQuery q(mDb);
    q.exec("SELECT user_id FROM blocked_users ORDER BY user_id");
    while (q.next())
        userIds << q.value(0).toString();
    return userIds;
}

// where is empty, or a condition on r.room_id=:id
QVariantList Database::queryRooms(const QString &where, const QString &roomId)
{
    QVariantList rooms;
    QSqlQuery q(mDb);
    q.prepare("SELECT r.room_id, r.display_name, r.avatar_url, "
              "m.body, m.msg_type, m.sender, m.timestamp, m.read_by_others "
              "FROM rooms r LEFT JOIN messages m ON m.event_id="
              "(SELECT event_id FROM messages WHERE room_id=r.room_id "
              " AND body<>'' AND msg_type NOT IN ('m.status','m.edit') "
              + QString(NOT_BLOCKED) +
              "ORDER BY timestamp DESC LIMIT 1) "
              + where +
              " ORDER BY COALESCE(m.timestamp, 0) DESC, r.display_name");
    if (!where.isEmpty())
        q.bindValue(":id", roomId);
    if (!q.exec())
        log("queryRooms error: " + q.lastError().text());
    while (q.next()) {
        QVariantMap room;
        room["roomId"]      = q.value(0).toString();
        room["displayName"] = q.value(1).toString();
        if (!q.value(2).isNull())
            room["avatarUrl"] = q.value(2).toString();
        room["lastBody"]    = withoutQuote(q.value(3).toString());
        room["lastType"]    = q.value(4).toString();
        room["lastSender"]  = q.value(5).toString();
        room["lastTime"]    = q.value(6).toLongLong();
        room["lastRead"]    = q.value(7).toInt() == 1; // by someone else
        rooms.append(room);
    }
    return rooms;
}

QVariantList Database::loadRooms()
{
    return queryRooms(QString(), QString());
}

QVariantMap Database::loadRoom(const QString &roomId)
{
    QVariantList rooms = queryRooms("WHERE r.room_id=:id", roomId);
    return rooms.isEmpty() ? QVariantMap() : rooms.first().toMap();
}

void Database::saveRoomMember(const QString &roomId, const QString &userId)
{
    QSqlQuery q(mDb);
    q.prepare("INSERT OR IGNORE INTO room_members(room_id, user_id) VALUES(:rid, :uid)");
    q.bindValue(":rid", roomId);
    q.bindValue(":uid", userId);
    q.exec();
}

QStringList Database::loadRoomMembers(const QString &roomId)
{
    QStringList members;
    QSqlQuery q(mDb);
    q.prepare("SELECT user_id FROM room_members WHERE room_id=:rid");
    q.bindValue(":rid", roomId);
    q.exec();
    while (q.next())
        members.append(q.value(0).toString());
    return members;
}

void Database::removeRoomMember(const QString &roomId, const QString &userId)
{
    QSqlQuery q(mDb);
    q.prepare("DELETE FROM room_members WHERE room_id=:rid AND user_id=:uid");
    q.bindValue(":rid", roomId);
    q.bindValue(":uid", userId);
    q.exec();
}

void Database::clearRoomMembers(const QString &roomId)
{
    QSqlQuery q(mDb);
    q.prepare("DELETE FROM room_members WHERE room_id=:rid");
    q.bindValue(":rid", roomId);
    q.exec();
}

void Database::saveMember(const QString &roomId, const QString &userId, const QString &name,
                          const QString &avatarUrl)
{
    QSqlQuery q(mDb);
    q.prepare("INSERT OR REPLACE INTO member_names(room_id, user_id, name, avatar_url) "
              "VALUES(:rid, :uid, :name, :url)");
    q.bindValue(":rid",  roomId);
    q.bindValue(":uid",  userId);
    q.bindValue(":name", name.isNull() ? QString("") : name);
    q.bindValue(":url",  avatarUrl.isNull() ? QString("") : avatarUrl);
    if (!q.exec())
        log("saveMember error: " + q.lastError().text());
}

QString Database::loadMemberAvatar(const QString &roomId, const QString &userId)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT avatar_url FROM member_names WHERE room_id=:rid AND user_id=:uid "
              "AND avatar_url IS NOT NULL");
    q.bindValue(":rid", roomId);
    q.bindValue(":uid", userId);
    q.exec();
    if (!q.next()) return QString();
    QString url = q.value(0).toString();
    return url.isEmpty() ? QString("") : url;
}

QString Database::latestAvatar(const QString &userId)
{
    QSqlQuery q(mDb);
    // Saving replaces the row, so the newest has the highest rowid
    q.prepare("SELECT avatar_url FROM member_names WHERE user_id=:uid AND avatar_url<>'' "
              "ORDER BY rowid DESC LIMIT 1");
    q.bindValue(":uid", userId);
    q.exec();
    return q.next() ? q.value(0).toString() : QString();
}

QString Database::loadMemberName(const QString &roomId, const QString &userId, bool *shared)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT name FROM member_names WHERE room_id=:rid AND user_id=:uid");
    q.bindValue(":rid", roomId);
    q.bindValue(":uid", userId);
    q.exec();
    if (!q.next()) return QString();
    QString name = q.value(0).toString();
    if (name.isEmpty()) return QString("");

    if (shared) {
        q.prepare("SELECT 1 FROM member_names WHERE room_id=:rid AND name=:name "
                  "AND user_id<>:uid LIMIT 1");
        q.bindValue(":rid",  roomId);
        q.bindValue(":name", name);
        q.bindValue(":uid",  userId);
        q.exec();
        *shared = q.next();
    }
    return name;
}

void Database::saveReaction(const QString &roomId, const QString &eventId,
                            const QString &targetId, const QString &sender,
                            const QString &key, qint64 timestamp)
{
    QSqlQuery q(mDb);
    q.prepare("INSERT OR IGNORE INTO reactions"
              "(event_id, room_id, target_id, sender, reaction, timestamp) "
              "VALUES(:eid, :rid, :tid, :sender, :key, :ts)");
    q.bindValue(":eid",    eventId);
    q.bindValue(":rid",    roomId);
    q.bindValue(":tid",    targetId);
    q.bindValue(":sender", sender);
    q.bindValue(":key",    key);
    q.bindValue(":ts",     timestamp);
    if (!q.exec())
        log("saveReaction error: " + q.lastError().text());
}

QString Database::removeReaction(const QString &roomId, const QString &eventId)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT target_id FROM reactions WHERE event_id=:eid AND room_id=:rid");
    q.bindValue(":eid", eventId);
    q.bindValue(":rid", roomId);
    q.exec();
    if (!q.next()) return QString();
    QString targetId = q.value(0).toString();
    q.prepare("DELETE FROM reactions WHERE event_id=:eid");
    q.bindValue(":eid", eventId);
    q.exec();
    return targetId;
}

QVariantList Database::loadReactions(const QString &roomId, const QString &targetId)
{
    QVariantList reactions;
    QSqlQuery q(mDb);
    q.prepare("SELECT event_id, sender, reaction FROM reactions "
              "WHERE target_id=:tid AND room_id=:rid " + QString(NOT_BLOCKED) + "ORDER BY timestamp, event_id");
    q.bindValue(":tid", targetId);
    q.bindValue(":rid", roomId);
    q.exec();
    while (q.next()) {
        QVariantMap r;
        r["eventId"] = q.value(0).toString();
        r["sender"]  = q.value(1).toString();
        r["key"]     = q.value(2).toString();
        reactions.append(r);
    }
    return reactions;
}

void Database::saveEdit(const QString &roomId, const QString &eventId, const QString &targetId,
                        const QString &sender, const QString &body, qint64 timestamp,
                        bool encrypted)
{
    QSqlQuery q(mDb);
    // A locked one must not replace the same one unlocked
    q.prepare(QString(body.isNull() ? "INSERT OR IGNORE" : "INSERT OR REPLACE") +
              " INTO edits(event_id, room_id, target_id, sender, body, encrypted, timestamp) "
              "VALUES(:eid, :rid, :tid, :sender, :body, :enc, :ts)");
    q.bindValue(":eid",    eventId);
    q.bindValue(":rid",    roomId);
    q.bindValue(":tid",    targetId);
    q.bindValue(":sender", sender);
    q.bindValue(":body",   body.isNull() ? QVariant(QVariant::String) : QVariant(body));
    q.bindValue(":enc",    encrypted ? 1 : 0);
    q.bindValue(":ts",     timestamp);
    if (!q.exec())
        log("saveEdit error: " + q.lastError().text());
}

QString Database::loadEditTarget(const QString &roomId, const QString &eventId)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT target_id FROM edits WHERE event_id=:eid AND room_id=:rid");
    q.bindValue(":eid", eventId);
    q.bindValue(":rid", roomId);
    q.exec();
    return q.next() ? q.value(0).toString() : QString();
}

QString Database::removeEdit(const QString &roomId, const QString &eventId)
{
    QString targetId = loadEditTarget(roomId, eventId);
    if (targetId.isEmpty()) return targetId;
    QSqlQuery q(mDb);
    q.prepare("DELETE FROM edits WHERE event_id=:eid");
    q.bindValue(":eid", eventId);
    q.exec();
    q.prepare("DELETE FROM messages WHERE event_id=:eid AND msg_type='m.edit'");
    q.bindValue(":eid", eventId);
    q.exec();
    q.prepare("DELETE FROM formats WHERE event_id=:eid");
    q.bindValue(":eid", eventId);
    q.exec();
    return targetId;
}

void Database::hideEdit(const QString &eventId, bool locked)
{
    QSqlQuery q(mDb);
    q.prepare(locked ? "UPDATE messages SET msg_type='m.edit' WHERE event_id=:eid"
                     : "UPDATE messages SET msg_type='m.edit', body='', ciphertext='' WHERE event_id=:eid");
    q.bindValue(":eid", eventId);
    if (!q.exec())
        log("hideEdit error: " + q.lastError().text());
}

bool Database::applyEdits(const QString &roomId, const QString &eventId, const QString &ownId,
                          bool roomEncrypted)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT sender, algorithm, body, original_body, shown_edit FROM messages WHERE event_id=:eid "
              "AND room_id=:rid AND msg_type NOT IN ('m.status','m.edit','m.deleted')");
    q.bindValue(":eid", eventId);
    q.bindValue(":rid", roomId);
    q.exec();
    if (!q.next()) return false;
    QString sender = q.value(0).toString();
    QString body   = q.value(2).toString();
    bool edited    = !q.value(3).isNull();
    QString shown  = q.value(4).toString();
    // An unencrypted edit of an encrypted message could come from the server.
    // What we sent from here is stored without an algorithm.
    bool encrypted = !q.value(1).toString().isEmpty() || (sender == ownId && roomEncrypted);

    q.prepare("SELECT body, event_id FROM edits WHERE target_id=:tid AND room_id=:rid AND sender=:sender "
              "AND body IS NOT NULL AND encrypted>=:enc ORDER BY timestamp DESC, event_id DESC LIMIT 1");
    q.bindValue(":tid",    eventId);
    q.bindValue(":rid",    roomId);
    q.bindValue(":sender", sender);
    q.bindValue(":enc",    encrypted ? 1 : 0);
    q.exec();
    if (q.next()) {
        QString newBody = q.value(0).toString();
        QString editId  = q.value(1).toString();
        if (edited && newBody == body && editId == shown) return false;
        q.prepare("UPDATE messages SET original_body=COALESCE(original_body, body), body=:body, "
                  "shown_edit=:edit WHERE event_id=:eid");
        q.bindValue(":body", newBody);
        q.bindValue(":edit", editId);
    } else {
        if (!edited) return false;
        q.prepare("UPDATE messages SET body=original_body, original_body=NULL, shown_edit=NULL WHERE event_id=:eid");
    }
    q.bindValue(":eid", eventId);
    if (!q.exec()) {
        log("applyEdits error: " + q.lastError().text());
        return false;
    }
    return true;
}

bool Database::markDeleted(const QString &roomId, const QString &eventId, QString &url)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT url FROM messages WHERE event_id=:eid AND room_id=:rid "
              "AND msg_type NOT IN ('m.status','m.edit','m.deleted')");
    q.bindValue(":eid", eventId);
    q.bindValue(":rid", roomId);
    q.exec();
    if (!q.next()) return false;
    url = q.value(0).toString();

    q.prepare("UPDATE messages SET body='Message deleted', msg_type='m.deleted', url='', duration=0, "
              "algorithm='', sender_key='', session_id='', ciphertext='', original_body=NULL, "
              "thumb_url=NULL, thumb_info=NULL, shown_edit=NULL "
              "WHERE event_id=:eid");
    q.bindValue(":eid", eventId);
    if (!q.exec()) {
        log("markDeleted error: " + q.lastError().text());
        return false;
    }
    q.prepare("DELETE FROM formats WHERE event_id=:eid "
              "OR event_id IN (SELECT event_id FROM edits WHERE target_id=:target)");
    q.bindValue(":eid",    eventId);
    q.bindValue(":target", eventId);
    q.exec();
    q.prepare("DELETE FROM edits WHERE target_id=:eid");
    q.bindValue(":eid", eventId);
    q.exec();
    q.prepare("DELETE FROM reactions WHERE target_id=:eid");
    q.bindValue(":eid", eventId);
    q.exec();
    q.prepare("DELETE FROM relations WHERE event_id=:eid");
    q.bindValue(":eid", eventId);
    q.exec();
    return true;
}

void Database::saveThumbnail(const QString &eventId, const QString &url, const QString &info)
{
    QSqlQuery q(mDb);
    q.prepare("UPDATE messages SET thumb_url=:url, thumb_info=:info WHERE event_id=:eid");
    q.bindValue(":url",  url);
    q.bindValue(":info", info);
    q.bindValue(":eid",  eventId);
    if (!q.exec())
        log("saveThumbnail error: " + q.lastError().text());
}

void Database::savePhotoBlur(const QString &eventId, const QString &blur)
{
    QSqlQuery q(mDb);
    q.prepare("UPDATE messages SET thumb_info=:info WHERE event_id=:eid AND msg_type='m.image'");
    q.bindValue(":info", blur);
    q.bindValue(":eid",  eventId);
    if (!q.exec())
        log("savePhotoBlur error: " + q.lastError().text());
}

QString Database::loadPhotoBlur(const QString &url)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT thumb_info FROM messages WHERE url=:url AND msg_type='m.image' AND thumb_info<>'' LIMIT 1");
    q.bindValue(":url", url);
    q.exec();
    return q.next() ? q.value(0).toString() : QString();
}

QString Database::loadThumbnailInfo(const QString &url)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT thumb_info FROM messages WHERE msg_type='m.video' AND thumb_url=:url LIMIT 1");
    q.bindValue(":url", url);
    q.exec();
    return q.next() ? q.value(0).toString() : QString();
}

bool Database::saveRelation(const QString &roomId, const QString &eventId, const QString &replyTo,
                            const QString &threadRoot)
{
    if (eventId.isEmpty() || (replyTo.isEmpty() && threadRoot.isEmpty())) return false;
    QSqlQuery q(mDb);
    q.prepare("INSERT OR IGNORE INTO relations(event_id, room_id, reply_to, thread_root) "
              "VALUES(:eid, :rid, :reply, :root)");
    q.bindValue(":eid",   eventId);
    q.bindValue(":rid",   roomId);
    // A null QString would be stored as NULL
    q.bindValue(":reply", replyTo.isEmpty() ? QString("") : replyTo);
    q.bindValue(":root",  threadRoot.isEmpty() ? QString("") : threadRoot);
    if (!q.exec()) {
        log("saveRelation error: " + q.lastError().text());
        return false;
    }
    return q.numRowsAffected() > 0;
}

int Database::threadSize(const QString &rootId)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT COUNT(*) FROM relations x JOIN messages m ON m.event_id=x.event_id "
              "WHERE x.thread_root=:root AND m.body<>''");
    q.bindValue(":root", rootId);
    q.exec();
    return q.next() ? q.value(0).toInt() : 0;
}

QVariantList Database::newInThreads(const QString &roomId, const QString &ownId, int count)
{
    QVariantList found;
    QSqlQuery q(mDb);
    q.prepare("SELECT x.thread_root, m.event_id FROM (SELECT event_id, timestamp FROM messages "
              "WHERE room_id=:rid AND sender<>:own AND body<>'' AND msg_type NOT IN ('m.status','m.edit') "
              + QString(NOT_BLOCKED) + "ORDER BY timestamp DESC LIMIT :count) m JOIN relations x ON x.event_id=m.event_id "
              "WHERE x.thread_root<>'' ORDER BY m.timestamp ASC");
    q.bindValue(":rid",   roomId);
    q.bindValue(":own",   ownId);
    q.bindValue(":count", count);
    if (!q.exec())
        log("newInThreads error: " + q.lastError().text());
    while (q.next()) {
        QVariantMap m;
        m["threadRoot"] = q.value(0).toString();
        m["eventId"]    = q.value(1).toString();
        found << m;
    }
    return found;
}

QString Database::lastInThread(const QString &rootId)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT x.event_id FROM relations x JOIN messages m ON m.event_id=x.event_id "
              "WHERE x.thread_root=:root ORDER BY m.timestamp DESC LIMIT 1");
    q.bindValue(":root", rootId);
    q.exec();
    return q.next() ? q.value(0).toString() : QString();
}

QVariantList Database::loadThread(const QString &roomId, const QString &rootId, int limit)
{
    QVariantList messages;
    QVariantMap first = loadMessage(roomId, rootId);
    if (!first.isEmpty()) messages << first;
    QVariantMap values;
    values[":rid"]   = roomId;
    values[":since"] = 0;
    values[":root"]  = rootId;
    return messages + queryMessages("AND event_id IN (SELECT event_id FROM relations "
                                    "WHERE thread_root=:root) ", values, limit);
}

QVariantList Database::loadAround(const QString &roomId, const QString &eventId, int count)
{
    QVariantMap message = loadMessage(roomId, eventId);
    if (message.isEmpty()) return QVariantList();
    QVariantMap values;
    values[":rid"]   = roomId;
    values[":since"] = 0;
    values[":at"]    = message["timestamp"];
    values[":same"]  = message["timestamp"];
    values[":eid"]   = eventId;
    QVariantList before = queryMessages("AND (timestamp<:at OR (timestamp=:same AND event_id<=:eid)) ",
                                        values, count + 1);
    // The limit of queryMessages() is for the newest, but here it has to be the oldest
    values[":room"]  = roomId;
    values[":count"] = count;
    return before + queryMessages("AND event_id IN (SELECT event_id FROM messages WHERE room_id=:room "
                                  "AND body<>'' AND msg_type<>'m.edit' "
                                  "AND (timestamp>:at OR (timestamp=:same AND event_id>:eid)) "
                                  "ORDER BY timestamp ASC, event_id ASC LIMIT :count) ", values, count);
}

QVariantList Database::searchMessages(const QString &roomId, const QString &text, int limit)
{
    QString pattern = text;
    pattern.replace("\\", "\\\\").replace("%", "\\%").replace("_", "\\_");
    QVariantMap values;
    values[":rid"]     = roomId;
    values[":since"]   = 0;
    values[":pattern"] = "%" + pattern + "%";
    // Messages without a key have a text about that instead
    values[":locked"]  = QString::fromUtf8("\xF0\x9F\x94\x92") + "%";
    QVariantList found = queryMessages("AND msg_type NOT IN ('m.status','m.deleted') "
                                       "AND body LIKE :pattern ESCAPE '\\' "
                                       "AND NOT (body LIKE :locked AND ciphertext<>'') ", values, limit);
    QVariantList newestFirst;
    foreach (const QVariant &v, found)
        newestFirst.prepend(v);
    return newestFirst;
}

QString Database::withoutQuote(const QString &body)
{
    if (!body.startsWith("> <") && !body.startsWith("> * <")) return body;
    QStringList lines = body.split('\n');
    while (!lines.isEmpty() && lines.first().startsWith(">"))
        lines.removeFirst();
    if (!lines.isEmpty() && lines.first().isEmpty())
        lines.removeFirst();
    QString text = lines.join("\n");
    return text.trimmed().isEmpty() ? body : text;
}

QVariantMap Database::loadMessage(const QString &roomId, const QString &eventId)
{
    QVariantMap values;
    values[":rid"]   = roomId;
    values[":since"] = 0;
    values[":eid"]   = eventId;
    QVariantList found = queryMessages("AND event_id=:eid ", values, 1, true);
    return found.isEmpty() ? QVariantMap() : found.first().toMap();
}

QVariantMap Database::loadMessageOrigin(const QString &eventId)
{
    QVariantMap m;
    QSqlQuery q(mDb);
    q.prepare("SELECT m.room_id, m.sender, m.algorithm, m.msg_type, "
              "(SELECT s.sender_key FROM megolm_inbound_sessions s "
              " WHERE s.session_id=m.session_id AND s.room_id=m.room_id LIMIT 1) "
              "FROM messages m WHERE m.event_id=:eid");
    q.bindValue(":eid", eventId);
    if (!q.exec())
        log("loadMessageOrigin error: " + q.lastError().text());
    if (q.next()) {
        m["roomId"]     = q.value(0).toString();
        m["sender"]     = q.value(1).toString();
        m["algorithm"]  = q.value(2).toString();
        m["msgType"]    = q.value(3).toString();
        m["sessionKey"] = q.value(4).toString();
    }
    return m;
}

// ---------------------------------------------------------------------------
// Messages
// ---------------------------------------------------------------------------

void Database::saveMessage(const QString &roomId,
                            const QString &eventId,
                            const QString &sender,
                            const QString &body,
                            qint64 timestamp,
                            const QString &msgType,
                            const QString &url,
                            int duration,
                            const QString &algorithm,
                            const QString &senderKey,
                            const QString &sessionId,
                            const QString &ciphertext)
{
    QSqlQuery q(mDb);
    q.prepare("INSERT OR IGNORE INTO messages(event_id, room_id, sender, body, timestamp, "
              "msg_type, url, duration, algorithm, sender_key, session_id, ciphertext) "
              "VALUES(:eid, :rid, :sender, :body, :ts, :mtype, :url, :dur, :algo, :skey, :sid, :ct)");
    q.bindValue(":eid",    eventId);
    q.bindValue(":rid",    roomId);
    q.bindValue(":sender", sender);
    q.bindValue(":body",   body);
    q.bindValue(":ts",     timestamp);
    q.bindValue(":mtype",  msgType);
    q.bindValue(":url",    url);
    q.bindValue(":dur",    duration);
    q.bindValue(":algo",   algorithm);
    q.bindValue(":skey",   senderKey);
    q.bindValue(":sid",    sessionId);
    q.bindValue(":ct",     ciphertext);
    if (!q.exec())
        log("saveMessage error: " + q.lastError().text());
}

bool Database::messageExists(const QString &eventId)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT 1 FROM messages WHERE event_id=:eid LIMIT 1");
    q.bindValue(":eid", eventId);
    q.exec();
    return q.next();
}

QVariantList Database::queryUndecryptedMessages(const QString &column, const QString &value)
{
    QVariantList messages;
    QSqlQuery q(mDb);
    // The lock emoji must go through fromUtf8(): Qt 4 reads plain string
    // literals as Latin-1, so it would never match inside the SQL text.
    q.prepare("SELECT event_id, room_id, sender_key, session_id, ciphertext, "
              "sender, timestamp, read_by_others FROM messages "
              "WHERE " + column + "=:val AND body LIKE :locked AND ciphertext<>'' "
              "ORDER BY timestamp ASC");
    q.bindValue(":val", value);
    q.bindValue(":locked", QString::fromUtf8("\xF0\x9F\x94\x92") + "%");
    if (!q.exec())
        log("queryUndecryptedMessages error: " + q.lastError().text());
    while (q.next()) {
        QVariantMap m;
        m["eventId"]      = q.value(0).toString();
        m["roomId"]       = q.value(1).toString();
        m["senderKey"]    = q.value(2).toString();
        m["sessionId"]    = q.value(3).toString();
        m["ciphertext"]   = q.value(4).toString();
        m["sender"]       = q.value(5).toString();
        m["timestamp"]    = q.value(6).toLongLong();
        m["readByOthers"] = q.value(7).toInt();
        messages.append(m);
    }
    return messages;
}

QVariantList Database::loadUndecryptedMessages(const QString &sessionId)
{
    return queryUndecryptedMessages("session_id", sessionId);
}

QVariantList Database::loadUndecryptedMessagesInRoom(const QString &roomId)
{
    return queryUndecryptedMessages("room_id", roomId);
}

QVariantMap Database::loadMessageByUrl(const QString &url)
{
    QVariantMap m;
    QSqlQuery q(mDb);
    q.prepare("SELECT room_id, sender_key, session_id, ciphertext FROM messages "
              "WHERE url=:url LIMIT 1");
    q.bindValue(":url", url);
    q.exec();
    if (q.next()) {
        m["roomId"]     = q.value(0).toString();
        m["senderKey"]  = q.value(1).toString();
        m["sessionId"]  = q.value(2).toString();
        m["ciphertext"] = q.value(3).toString();
    }
    return m;
}

void Database::updateDecryptedMessage(const QString &eventId, const QString &body,
                                      const QString &msgType, const QString &url,
                                      int duration)
{
    QSqlQuery q(mDb);
    q.prepare("UPDATE messages SET body=:body, msg_type=:mtype, url=:url, "
              "duration=:dur WHERE event_id=:eid");
    q.bindValue(":body",  body.isNull() ? QString("") : body); // without text, it isn't shown
    q.bindValue(":mtype", msgType);
    q.bindValue(":url",   url);
    q.bindValue(":dur",   duration);
    q.bindValue(":eid",   eventId);
    if (!q.exec())
        log("updateDecryptedMessage error: " + q.lastError().text());
}

void Database::saveFormat(const QString &roomId, const QString &eventId, const QString &html,
                          bool encrypted)
{
    QSqlQuery q(mDb);
    q.prepare("INSERT OR REPLACE INTO formats(event_id, room_id, html, encrypted) "
              "SELECT :eid, :rid, :html, :enc WHERE NOT EXISTS "
              "(SELECT 1 FROM formats WHERE event_id=:same AND encrypted>:less)");
    q.bindValue(":eid",  eventId);
    q.bindValue(":rid",  roomId);
    q.bindValue(":html", html.isNull() ? QString("") : html);
    q.bindValue(":enc",  encrypted ? 1 : 0);
    q.bindValue(":same", eventId);
    q.bindValue(":less", encrypted ? 1 : 0);
    if (!q.exec())
        log("saveFormat error: " + q.lastError().text());
}

void Database::updateOriginalBody(const QString &eventId, const QString &body)
{
    QSqlQuery q(mDb);
    q.prepare("UPDATE messages SET "
              "body=CASE WHEN original_body IS NULL THEN :body ELSE body END, "
              "original_body=CASE WHEN original_body IS NULL THEN NULL ELSE :original END "
              "WHERE event_id=:eid");
    q.bindValue(":body",     body);
    q.bindValue(":original", body);
    q.bindValue(":eid",      eventId);
    if (!q.exec())
        log("updateOriginalBody error: " + q.lastError().text());
}

void Database::markMessageRead(const QString &eventId)
{
    QSqlQuery q(mDb);
    q.prepare("UPDATE messages SET read_by_others=1 WHERE event_id=:eid");
    q.bindValue(":eid", eventId);
    if (!q.exec())
        log("markMessageRead error: " + q.lastError().text());
}

void Database::saveReceipt(const QString &roomId, const QString &userId, const QString &thread,
                           const QString &eventId, qint64 upTo, qint64 readAt)
{
    QString place = thread.isNull() ? QString("") : thread; // null would be stored as NULL
    QSqlQuery q(mDb);
    q.prepare("INSERT OR REPLACE INTO receipts(room_id, user_id, thread, event_id, up_to, read_at) "
              "SELECT :rid, :uid, :thread, :eid, :upto, :at WHERE NOT EXISTS "
              "(SELECT 1 FROM receipts WHERE room_id=:rid2 AND user_id=:uid2 AND thread=:thread2 "
              "AND read_at>:at2)");
    q.bindValue(":rid",     roomId);
    q.bindValue(":uid",     userId);
    q.bindValue(":thread",  place);
    q.bindValue(":eid",     eventId);
    q.bindValue(":upto",    upTo);
    q.bindValue(":at",      readAt);
    q.bindValue(":rid2",    roomId);
    q.bindValue(":uid2",    userId);
    q.bindValue(":thread2", place);
    q.bindValue(":at2",     readAt);
    if (!q.exec())
        log("saveReceipt error: " + q.lastError().text());
}

QList<Database::Receipt> Database::loadReceipts(const QString &roomId)
{
    QList<Receipt> receipts;
    QSqlQuery q(mDb);
    // What was read last may also be a reaction or an edit
    q.prepare("SELECT r.user_id, r.thread, COALESCE(m.timestamp, a.timestamp, e.timestamp, r.up_to), r.read_at "
              "FROM receipts r "
              "LEFT JOIN messages m ON m.event_id=r.event_id "
              "LEFT JOIN reactions a ON a.event_id=r.event_id "
              "LEFT JOIN edits e ON e.event_id=r.event_id "
              "WHERE r.room_id=:rid ORDER BY r.read_at DESC, r.user_id");
    q.bindValue(":rid", roomId);
    if (!q.exec())
        log("loadReceipts error: " + q.lastError().text());
    while (q.next()) {
        Receipt r;
        r.userId = q.value(0).toString();
        r.thread = q.value(1).toString();
        r.upTo   = q.value(2).toLongLong();
        r.readAt = q.value(3).toLongLong();
        receipts << r;
    }
    return receipts;
}

bool Database::loadMessagePlace(const QString &eventId, QString &sender, qint64 &timestamp,
                                QString &threadRoot)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT m.sender, m.timestamp, x.thread_root FROM messages m "
              "LEFT JOIN relations x ON x.event_id=m.event_id WHERE m.event_id=:eid");
    q.bindValue(":eid", eventId);
    q.exec();
    if (!q.next()) return false;
    sender     = q.value(0).toString();
    timestamp  = q.value(1).toLongLong();
    threadRoot = q.value(2).toString();
    return true;
}

void Database::clearAll()
{
    log("Wiping all session data from database...");
    QSqlQuery q(mDb);
    
    // Disable foreign keys so we can delete in any order without constraint violations
    q.exec("PRAGMA foreign_keys=OFF");
    
    QStringList tables;
    // Children first, then parents
    tables << "messages" << "room_members" << "rooms" << "sync_state" 
           << "device_keys" << "olm_sessions" << "megolm_inbound_sessions" 
           << "megolm_outbound_sessions" << "own_device_keys" << "invites" << "member_names"
           << "reactions" << "edits" << "relations" << "formats" << "space_children" << "blocked_users" << "receipts" << "identities";
           
    foreach (const QString &table, tables) {
        if (!q.exec("DELETE FROM " + table)) {
            log("Failed to clear table " + table + ": " + q.lastError().text());
        } else {
            log("Cleared table: " + table);
        }
    }
    
    // Re-enable foreign keys
    q.exec("PRAGMA foreign_keys=ON");
    
    log("Database wipe complete");
}

qint64 Database::getMaxTimestamp(const QString &roomId)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT MAX(timestamp) FROM messages WHERE room_id=:rid");
    q.bindValue(":rid", roomId);
    q.exec();
    if (q.next()) return q.value(0).toLongLong();
    return 0;
}


// Answers in a thread are only shown there, see loadThread()
static const char *NOT_IN_THREAD = "AND NOT EXISTS (SELECT 1 FROM relations t "
                                   "WHERE t.event_id=messages.event_id AND t.thread_root<>'') ";

QVariantList Database::loadMessages(const QString &roomId, int limit, qint64 since)
{
    QVariantMap values;
    values[":rid"]   = roomId;
    values[":since"] = since;
    return queryMessages(NOT_IN_THREAD, values, limit);
}

QVariantList Database::loadOlderMessages(const QString &roomId, qint64 beforeTime,
                                         const QString &beforeId, qint64 since, int limit)
{
    QVariantMap values;
    values[":rid"]    = roomId;
    values[":since"]  = since;
    values[":before"] = beforeTime;
    values[":same"]   = beforeTime;
    values[":upto"]   = beforeTime;
    values[":eid"]    = beforeId;
    // The OR alone would have SQLite start from the newest message each time
    return queryMessages(QString("AND timestamp<=:upto AND (timestamp<:before OR (timestamp=:same AND event_id<:eid)) ")
                         + NOT_IN_THREAD, values, limit);
}

QVariantMap Database::loadUnreadCounts()
{
    QVariantMap counts;
    QSqlQuery q(mDb);
    q.exec("SELECT key, value FROM sync_state WHERE key LIKE 'unread:%' AND value<>'0'");
    while (q.next())
        counts[q.value(0).toString().mid(7)] = q.value(1).toInt();
    // Marked as unread by the user
    q.exec("SELECT key FROM sync_state WHERE key LIKE 'marked:%' AND value='1'");
    while (q.next()) {
        QString roomId = q.value(0).toString().mid(7);
        if (!counts.contains(roomId)) counts[roomId] = 1;
    }
    return counts;
}

QVariantList Database::queryMessages(const QString &condition, const QVariantMap &values, int limit,
                                     bool blockedToo)
{
    QVariantList messages;
    QSqlQuery q(mDb);
    // Use a subquery to get the newest N messages, then sort them back to ASC for the UI
    q.prepare("SELECT m.event_id, m.sender, m.body, m.timestamp, m.msg_type, m.url, m.duration, m.algorithm, "
              "m.sender_key, m.session_id, m.ciphertext, m.read_by_others, m.original_body IS NOT NULL, "
              "x.reply_to, x.thread_root, m.thumb_url, f.html "
              "FROM (SELECT * FROM messages WHERE room_id=:rid AND body<>'' AND msg_type<>'m.edit' "
              "AND timestamp>=:since "
              + QString(blockedToo ? "" : NOT_BLOCKED) + condition +
              "ORDER BY timestamp DESC, event_id DESC LIMIT :lim) m "
              "LEFT JOIN relations x ON x.event_id=m.event_id "
              "LEFT JOIN formats f ON f.event_id=CASE WHEN m.original_body IS NULL THEN m.event_id ELSE m.shown_edit END "
              "AND f.encrypted>=CASE WHEN m.algorithm<>'' THEN 1 ELSE 0 END "
              "ORDER BY m.timestamp ASC, m.event_id ASC");
    for (QVariantMap::const_iterator it = values.constBegin(); it != values.constEnd(); ++it)
        q.bindValue(it.key(), it.value());
    q.bindValue(":lim", limit);
    q.exec();
    while (q.next()) {
        QVariantMap msg;
        msg["eventId"]    = q.value(0).toString();
        msg["sender"]     = q.value(1).toString();
        msg["body"]       = q.value(2).toString();
        msg["timestamp"]  = q.value(3).toLongLong();
        msg["msgType"]    = q.value(4).toString();
        msg["url"]        = q.value(5).toString();
        msg["duration"]   = q.value(6).toInt();
        msg["algorithm"]  = q.value(7).toString();
        msg["senderKey"]  = q.value(8).toString();
        msg["sessionId"]  = q.value(9).toString();
        msg["ciphertext"] = q.value(10).toString();
        msg["readByOthers"] = q.value(11).toInt();
        msg["edited"]     = q.value(12).toInt();
        msg["replyTo"]    = q.value(13).toString();
        msg["threadRoot"] = q.value(14).toString();
        msg["thumbnail"]  = q.value(15).toString();
        msg["formatted"]  = q.value(16).toString();
        if (!q.value(13).toString().isEmpty() || !q.value(14).toString().isEmpty())
            msg["body"]   = withoutQuote(msg["body"].toString());
        msg["roomId"]     = values[":rid"];
        messages.append(msg);
    }
    return messages;
}

// ---------------------------------------------------------------------------
// Sync token
// ---------------------------------------------------------------------------

void Database::saveSyncToken(const QString &token)
{
    QSqlQuery q(mDb);
    q.prepare("INSERT OR REPLACE INTO sync_state(key, value) VALUES('sync_token', :token)");
    q.bindValue(":token", token);
    if (!q.exec())
        log("saveSyncToken error: " + q.lastError().text());
}

QString Database::loadSyncToken()
{
    QSqlQuery q(mDb);
    q.exec("SELECT value FROM sync_state WHERE key='sync_token'");
    if (q.next())
        return q.value(0).toString();
    return QString();
}

void Database::saveSyncState(const QString &key, const QString &value)
{
    QSqlQuery q(mDb);
    q.prepare("INSERT OR REPLACE INTO sync_state(key, value) VALUES(:key, :val)");
    q.bindValue(":key", key);
    q.bindValue(":val", value.isNull() ? QString("") : value); // it would be stored as NULL
    if (!q.exec())
        log("saveSyncState error: " + q.lastError().text());
}

QString Database::loadSyncState(const QString &key)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT value FROM sync_state WHERE key=:key");
    q.bindValue(":key", key);
    q.exec();
    if (q.next())
        return q.value(0).toString();
    return QString();
}

void Database::removeSyncState(const QString &key)
{
    QSqlQuery q(mDb);
    q.prepare("DELETE FROM sync_state WHERE key=:key");
    q.bindValue(":key", key);
    if (!q.exec())
        log("removeSyncState error: " + q.lastError().text());
}

QMap<QString, QString> Database::loadSyncStates(const QString &prefix)
{
    QMap<QString, QString> found;
    QSqlQuery q(mDb);
    q.prepare("SELECT key, value FROM sync_state WHERE key>=:from AND key<:to");
    q.bindValue(":from", prefix);
    q.bindValue(":to",   prefix + QChar(0xFFFF));
    q.exec();
    while (q.next())
        found[q.value(0).toString().mid(prefix.size())] = q.value(1).toString();
    return found;
}

static std::string toBytes(const QByteArray &b)
{
    return std::string(b.constData(), b.size());
}

bool Database::hasOwnKeys()
{
    QSqlQuery q(mDb);
    q.exec("SELECT 1 FROM own_device_keys LIMIT 1");
    return q.next();
}

bool Database::keysOpenWith(const QByteArray &key)
{
    std::string plain;
    return BackupCrypto::unlock(toBytes(key), toBytes(loadOwnDeviceKeys().value("ed25519Priv").toString().toLatin1()), plain);
}

bool Database::relockKeys(const QByteArray &oldKey, const QByteArray &newKey, int *relocked, int *unreadable)
{
    *relocked = *unreadable = 0;
    if (mTransactionDepth > 0 || !mDb.transaction()) return false;
    mTransactionDepth = 1;

    // All of them are pickles, whatever their column is called
    static const char *PLACES[][2] = {
        { "own_device_keys",          "ed25519_priv" },
        { "olm_sessions",             "session_data" },
        { "megolm_inbound_sessions",  "session_data" },
        { "megolm_outbound_sessions", "session_data" }
    };
    std::string oldBytes = toBytes(oldKey), newBytes = toBytes(newKey);
    bool ok = oldKey != newKey && !newKey.isEmpty();
    for (int i = 0; ok && i < 4; i++) {
        QString table = PLACES[i][0], column = PLACES[i][1];
        QList<qint64> rows;
        QList<QByteArray> before;
        QSqlQuery all(mDb);
        ok = all.exec("SELECT rowid, " + column + " FROM " + table);
        while (ok && all.next()) {
            rows << all.value(0).toLongLong();
            before << all.value(1).toString().toLatin1();
        }
        all.finish();

        QSqlQuery save(mDb), check(mDb);
        ok = ok && save.prepare("UPDATE " + table + " SET " + column + "=:data WHERE rowid=:row") &&
             check.prepare("SELECT " + column + " FROM " + table + " WHERE rowid=:row");
        for (int r = 0; ok && r < rows.size(); r++) {
            std::string plain, again;
            if (!BackupCrypto::unlock(oldBytes, toBytes(before[r]), plain)) {
                // Without the first ones, this isn't the right key at all
                if (i == 0) ok = false;
                else ++*unreadable;
                continue;
            }
            std::string locked = BackupCrypto::lock(newBytes, plain);
            save.bindValue(":data", QString::fromLatin1(locked.data(), locked.size()));
            save.bindValue(":row", rows[r]);
            ok = !locked.empty() && save.exec() && save.numRowsAffected() == 1;
            // What is stored now has to open to the same as before
            check.bindValue(":row", rows[r]);
            ok = ok && check.exec() && check.next() &&
                 BackupCrypto::unlock(newBytes, toBytes(check.value(0).toString().toLatin1()), again) && again == plain;
            check.finish();
            if (ok) ++*relocked;
        }
    }
    if (ok) return commitTransaction();
    log("The keys could not be locked again: " + mDb.lastError().text());
    rollbackTransaction();
    return false;
}

bool Database::hasTrustedKeys()
{
    QSqlQuery q(mDb);
    q.exec("SELECT 1 FROM sync_state WHERE key LIKE 'trusted:%' AND value<>'' LIMIT 1");
    return q.next();
}

QStringList Database::loadEncryptedRooms()
{
    QStringList rooms;
    QSqlQuery q(mDb);
    q.exec("SELECT key FROM sync_state WHERE key LIKE 'encrypted_room:%'");
    while (q.next()) {
        QString key = q.value(0).toString();
        rooms.append(key.mid(15)); // strip "encrypted_room:" prefix
    }
    return rooms;
}

// ---------------------------------------------------------------------------
// E2EE - Own device keys
// ---------------------------------------------------------------------------

void Database::saveOwnDeviceKeys(const QString &deviceId,
                                  const QString &ed25519Pub,
                                  const QString &curve25519Pub,
                                  const QString &ed25519Priv,
                                  const QString &curve25519Priv)
{
    QSqlQuery q(mDb);
    q.prepare("INSERT OR REPLACE INTO own_device_keys "
              "(device_id, ed25519_pub, curve25519_pub, ed25519_priv, curve25519_priv, created_at) "
              "VALUES(:did, :e25519p, :c25519p, :e25519s, :c25519s, :ts)");
    q.bindValue(":did",    deviceId);
    q.bindValue(":e25519p", ed25519Pub);
    q.bindValue(":c25519p", curve25519Pub);
    q.bindValue(":e25519s", ed25519Priv);
    q.bindValue(":c25519s", curve25519Priv);
    q.bindValue(":ts",     QDateTime::currentMSecsSinceEpoch());
    if (!q.exec())
        log("saveOwnDeviceKeys error: " + q.lastError().text());
}

QVariantMap Database::loadOwnDeviceKeys()
{
    QVariantMap keys;
    QSqlQuery q(mDb);
    q.exec("SELECT device_id, ed25519_pub, curve25519_pub, ed25519_priv, curve25519_priv "
           "FROM own_device_keys LIMIT 1");
    if (q.next()) {
        keys["deviceId"]       = q.value(0).toString();
        keys["ed25519Pub"]     = q.value(1).toString();
        keys["curve25519Pub"]  = q.value(2).toString();
        keys["ed25519Priv"]    = q.value(3).toString();
        keys["curve25519Priv"] = q.value(4).toString();
    }
    return keys;
}

// ---------------------------------------------------------------------------
// E2EE - Megolm inbound sessions
// ---------------------------------------------------------------------------

void Database::saveMegolmInboundSession(const QString &roomId,
                                         const QString &senderKey,
                                         const QString &sessionId,
                                         const QString &sessionData,
                                         const QString &claimedEd25519,
                                         const QStringList &forwardingChain)
{
    QSqlQuery q(mDb);
    q.prepare("INSERT OR REPLACE INTO megolm_inbound_sessions "
              "(session_id, room_id, sender_key, session_data, updated_at, "
              " claimed_ed25519, forwarding_chain) "
              "VALUES(:sid, :rid, :skey, :data, :ts, :ed, :chain)");
    q.bindValue(":ed",    claimedEd25519);
    q.bindValue(":chain", forwardingChain.join(","));
    q.bindValue(":sid",  sessionId);
    q.bindValue(":rid",  roomId);
    q.bindValue(":skey", senderKey);
    q.bindValue(":data", sessionData);
    q.bindValue(":ts",   QDateTime::currentMSecsSinceEpoch());
    if (!q.exec())
        log("saveMegolmInboundSession error: " + q.lastError().text());
}

QString Database::loadMegolmInboundSession(const QString &roomId,
                                             const QString &senderKey,
                                             const QString &sessionId)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT session_data FROM megolm_inbound_sessions "
              "WHERE room_id=:rid AND sender_key=:skey AND session_id=:sid");
    q.bindValue(":rid",  roomId);
    q.bindValue(":skey", senderKey);
    q.bindValue(":sid",  sessionId);
    q.exec();
    if (q.next())
        return q.value(0).toString();
    return QString();
}

QString Database::findMegolmInboundSession(const QString &roomId,
                                           const QString &sessionId)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT session_data FROM megolm_inbound_sessions "
              "WHERE session_id=:sid AND room_id=:rid");
    q.bindValue(":sid", sessionId);
    q.bindValue(":rid", roomId);
    q.exec();
    if (q.next())
        return q.value(0).toString();
    return QString();
}

void Database::beginTransaction()
{
    if (mTransactionDepth++ > 0) return;
    if (!mDb.transaction())
        log("beginTransaction error: " + mDb.lastError().text());
}

bool Database::commitTransaction()
{
    if (--mTransactionDepth > 0) return true;
    if (mDb.commit()) return true;
    log("commitTransaction error: " + mDb.lastError().text());
    mDb.rollback(); // or the next transaction could not start
    return false;
}

void Database::rollbackTransaction()
{
    // Inside another transaction, that one decides
    if (--mTransactionDepth > 0) return;
    if (!mDb.rollback())
        log("rollbackTransaction error: " + mDb.lastError().text());
}

// Two ranges, as an index is no help with <>
static const char *NOT_IN_BACKUP = "(backup_version<:before OR backup_version>:after)";

int Database::countKeysToBackUp(const QString &version)
{
    QSqlQuery q(mDb);
    q.prepare(QString("SELECT COUNT(*) FROM megolm_inbound_sessions WHERE ") + NOT_IN_BACKUP);
    q.bindValue(":before", version);
    q.bindValue(":after",  version);
    if (!q.exec())
        log("countKeysToBackUp error: " + q.lastError().text());
    return q.next() ? q.value(0).toInt() : 0;
}

void Database::markBackedUp(const QString &roomId, const QString &sessionId, const QString &version,
                            qint64 savedAt)
{
    QSqlQuery q(mDb);
    // Not if a better one was stored in the meantime
    q.prepare(QString("UPDATE megolm_inbound_sessions SET backup_version=:ver "
                      "WHERE session_id=:sid AND room_id=:rid") +
              (savedAt > 0 ? " AND updated_at=:ts" : ""));
    q.bindValue(":ver", version);
    q.bindValue(":sid", sessionId);
    q.bindValue(":rid", roomId);
    if (savedAt > 0) q.bindValue(":ts", savedAt);
    if (!q.exec())
        log("markBackedUp error: " + q.lastError().text());
}

QVariantList Database::loadKeysToBackUp(const QString &version, int limit)
{
    return querySessions(QString("WHERE ") + NOT_IN_BACKUP + " LIMIT :lim", version, limit);
}

QVariantList Database::loadAllMegolmInboundSessions()
{
    return querySessions("", QString(), 0);
}

QVariantList Database::querySessions(const QString &condition, const QString &version, int limit)
{
    QVariantList sessions;
    QSqlQuery q(mDb);
    q.prepare("SELECT room_id, sender_key, session_id, claimed_ed25519, forwarding_chain, updated_at "
              "FROM megolm_inbound_sessions " + condition);
    if (!condition.isEmpty()) {
        q.bindValue(":before", version);
        q.bindValue(":after",  version);
        q.bindValue(":lim",    limit);
    }
    if (!q.exec())
        log("querySessions error: " + q.lastError().text());
    while (q.next()) {
        QVariantMap s;
        s["roomId"]     = q.value(0).toString();
        s["senderKey"]  = q.value(1).toString();
        s["sessionId"]  = q.value(2).toString();
        s["claimedEd25519"]  = q.value(3).toString();
        s["forwardingChain"] = q.value(4).toString().split(",", QString::SkipEmptyParts);
        s["savedAt"]         = q.value(5).toLongLong();
        sessions.append(s);
    }
    return sessions;
}

// ---------------------------------------------------------------------------
// E2EE - Olm sessions
// ---------------------------------------------------------------------------

void Database::saveOlmSession(const QString &deviceKey,
                               const QString &sessionId,
                               const QString &sessionData)
{
    QSqlQuery q(mDb);
    q.prepare("INSERT OR REPLACE INTO olm_sessions "
              "(session_id, device_key, session_data, updated_at) "
              "VALUES(:sid, :dkey, :data, :ts)");
    q.bindValue(":sid",  sessionId);
    q.bindValue(":dkey", deviceKey);
    q.bindValue(":data", sessionData);
    q.bindValue(":ts",   QDateTime::currentMSecsSinceEpoch());
    if (!q.exec())
        log("saveOlmSession error: " + q.lastError().text());
}

QVariantList Database::loadOlmSessions(const QString &deviceKey)
{
    QVariantList sessions;
    QSqlQuery q(mDb);
    q.prepare("SELECT session_id, session_data FROM olm_sessions "
              "WHERE device_key=:dkey ORDER BY updated_at DESC");
    q.bindValue(":dkey", deviceKey);
    q.exec();
    while (q.next()) {
        QVariantMap s;
        s["sessionId"]   = q.value(0).toString();
        s["sessionData"] = q.value(1).toString();
        sessions.append(s);
    }
    return sessions;
}

// ---------------------------------------------------------------------------
// E2EE - Outbound Megolm sessions
// ---------------------------------------------------------------------------

void Database::saveOutboundMegolmSession(const QString &roomId,
                                          const QString &sessionId,
                                          const QString &sessionData,
                                          uint32_t messageIndex)
{
    QSqlQuery q(mDb);
    q.prepare("INSERT OR REPLACE INTO megolm_outbound_sessions "
              "(room_id, session_id, session_data, message_index, created_at) "
              "VALUES(:rid, :sid, :data, :idx, COALESCE("
              "(SELECT created_at FROM megolm_outbound_sessions "
              " WHERE room_id=:rid2 AND session_id=:sid2), :ts))");
    q.bindValue(":rid2", roomId);
    q.bindValue(":sid2", sessionId);
    q.bindValue(":rid",  roomId);
    q.bindValue(":sid",  sessionId);
    q.bindValue(":data", sessionData);
    q.bindValue(":idx",  (uint)messageIndex);
    q.bindValue(":ts",   QDateTime::currentMSecsSinceEpoch());
    if (!q.exec())
        log("saveOutboundMegolmSession error: " + q.lastError().text());
}

QString Database::loadOutboundMegolmSession(const QString &roomId,
                                             QString &sessionIdOut)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT session_id, session_data FROM megolm_outbound_sessions "
              "WHERE room_id=:rid");
    q.bindValue(":rid", roomId);
    q.exec();
    if (q.next()) {
        sessionIdOut = q.value(0).toString();
        return q.value(1).toString();
    }
    return QString();
}

void Database::markOutboundSessionShared(const QString &roomId, const QString &sessionId)
{
    saveSyncState("room_key_shared:" + roomId, sessionId);
}

bool Database::outboundSessionUsable(const QString &roomId)
{
    // The spec's default rotation: 100 messages or one week
    QSqlQuery q(mDb);
    q.prepare("SELECT session_id FROM megolm_outbound_sessions "
              "WHERE room_id=:rid AND message_index<100 AND created_at>:oldest");
    q.bindValue(":rid",    roomId);
    q.bindValue(":oldest", QDateTime::currentMSecsSinceEpoch() - Q_INT64_C(604800000));
    q.exec();
    return q.next() &&
           q.value(0).toString() == loadSyncState("room_key_shared:" + roomId);
}

QString Database::loadOutboundSessionId(const QString &roomId)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT session_id FROM megolm_outbound_sessions WHERE room_id=:rid");
    q.bindValue(":rid", roomId);
    q.exec();
    if (q.next()) return q.value(0).toString();
    return QString();
}

void Database::clearOutboundMegolmSessions()
{
    QSqlQuery q(mDb);
    if (!q.exec("DELETE FROM megolm_outbound_sessions"))
        log("clearOutboundMegolmSessions error: " + q.lastError().text());
}

void Database::clearOutboundMegolmSession(const QString &roomId)
{
    QSqlQuery q(mDb);
    q.prepare("DELETE FROM megolm_outbound_sessions WHERE room_id=:rid");
    q.bindValue(":rid", roomId);
    q.exec();
}

// ---------------------------------------------------------------------------
// E2EE - Other users' device keys
// ---------------------------------------------------------------------------

void Database::saveDeviceKey(const QString &userId,
                              const QString &deviceId,
                              const QString &ed25519Key,
                              const QString &curve25519Key,
                              bool verified)
{
    QSqlQuery q(mDb);
    q.prepare("INSERT OR REPLACE INTO device_keys "
              "(user_id, device_id, ed25519_key, curve25519_key, updated_at, verified) "
              "VALUES(:uid, :did, :e25519, :c25519, :ts, :ver)");
    q.bindValue(":ver",   verified ? 1 : 0);
    q.bindValue(":uid",   userId);
    q.bindValue(":did",   deviceId);
    q.bindValue(":e25519", ed25519Key);
    q.bindValue(":c25519", curve25519Key);
    q.bindValue(":ts",    QDateTime::currentMSecsSinceEpoch());
    if (!q.exec())
        log("saveDeviceKey error: " + q.lastError().text());
}

int Database::deviceVerified(const QString &userId, const QString &curve25519Key)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT MAX(verified) FROM device_keys WHERE user_id=:uid AND curve25519_key=:key");
    q.bindValue(":uid", userId);
    q.bindValue(":key", curve25519Key);
    q.exec();
    return q.next() && !q.value(0).isNull() ? q.value(0).toInt() : -1;
}

QVariantList Database::loadDeviceKeys(const QString &userId)
{
    QVariantList devices;
    QSqlQuery q(mDb);
    q.prepare("SELECT device_id, ed25519_key, curve25519_key, verified "
              "FROM device_keys WHERE user_id=:uid");
    q.bindValue(":uid", userId);
    q.exec();
    while (q.next()) {
        QVariantMap d;
        d["deviceId"]      = q.value(0).toString();
        d["ed25519Key"]    = q.value(1).toString();
        d["curve25519Key"] = q.value(2).toString();
        d["verified"]      = q.value(3).toInt() == 1;
        devices.append(d);
    }
    return devices;
}

QString Database::loadIdentity(const QString &userId)
{
    QSqlQuery q(mDb);
    q.prepare("SELECT master_key FROM identities WHERE user_id=:uid");
    q.bindValue(":uid", userId);
    q.exec();
    return q.next() ? q.value(0).toString() : QString();
}

void Database::saveIdentity(const QString &userId, const QString &masterKey, bool changed)
{
    QSqlQuery q(mDb);
    q.prepare("INSERT OR REPLACE INTO identities(user_id, master_key, changed) VALUES(:uid, :key, :changed)");
    q.bindValue(":uid",     userId);
    q.bindValue(":key",     masterKey);
    q.bindValue(":changed", changed ? 1 : 0);
    if (!q.exec())
        log("saveIdentity error: " + q.lastError().text());
}

static QStringList readColumn(QSqlQuery &q)
{
    QStringList values;
    while (q.next())
        values << q.value(0).toString();
    return values;
}

QStringList Database::loadIdentityUsers()
{
    QSqlQuery q(mDb);
    q.exec("SELECT user_id FROM identities");
    return readColumn(q);
}

QStringList Database::loadChangedIdentities()
{
    QSqlQuery q(mDb);
    q.exec("SELECT user_id FROM identities WHERE changed=1 ORDER BY user_id");
    return readColumn(q);
}

QStringList Database::loadUnreachable()
{
    QSqlQuery q(mDb);
    q.exec("SELECT i.user_id FROM identities i WHERE i.unreachable_seen=0 "
           "AND EXISTS (SELECT 1 FROM device_keys d WHERE d.user_id=i.user_id) "
           "AND NOT EXISTS (SELECT 1 FROM device_keys d WHERE d.user_id=i.user_id AND d.verified=1) "
           "ORDER BY i.user_id");
    return readColumn(q);
}

void Database::noteIdentitySeen(const QString &userId)
{
    QSqlQuery q(mDb);
    q.prepare("UPDATE identities SET changed=0 WHERE user_id=:uid");
    q.bindValue(":uid", userId);
    q.exec();
}

void Database::noteUnreachableSeen(const QString &userId, bool seen)
{
    QSqlQuery q(mDb);
    q.prepare("UPDATE identities SET unreachable_seen=:seen WHERE user_id=:uid");
    q.bindValue(":seen", seen ? 1 : 0);
    q.bindValue(":uid",  userId);
    q.exec();
}

void Database::clearDeviceKeys(const QString &userId)
{
    QSqlQuery q(mDb);
    q.prepare("DELETE FROM device_keys WHERE user_id=:uid");
    q.bindValue(":uid", userId);
    q.exec();
}
