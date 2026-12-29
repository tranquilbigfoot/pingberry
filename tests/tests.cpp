// Tests of the core of the app, against tests/server.js. Run them with tools/test-linux.sh,
// which gives each a server and a home folder of its own.
#include "AccountFiles.hpp"
#include "CallLink.hpp"
#include "Database.hpp"
#include "Emoji.hpp"
#include "Tls.hpp"
#include "Turn.hpp"
#include <openssl/ssl.h>
#include <QElapsedTimer>
#include <QTcpSocket>
#include <unistd.h>
#include "FrameKeys.hpp"
#include "LockedPicture.hpp"
#include "LogFile.hpp"
#include "MatrixApi.hpp"
#include "MediaFile.hpp"
#include "PhotoScaler.hpp"

#include <QDirIterator>
#include <QImage>
#include <math.h>

#include <QtTest/QtTest>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QSettings>

static const QString SERVER = "http://192.168.80.1:8009";
static const QString PLAIN = "!plain:x", OTHER = "!other:x", SECRET = "!secret:x";
static const QString PHOTO = "/src/tools/demo/photo.png";

#define WAIT(condition, ms) \
    do { QElapsedTimer t_; t_.start(); while (!(condition) && t_.elapsed() < (ms)) QTest::qWait(20); QVERIFY(condition); } while (0)

class Tests : public QObject
{
    Q_OBJECT

    MatrixApi *api;
    QNetworkAccessManager control;

    QVariant ask(const QString &path, const QString &json = QString())
    {
        QNetworkRequest request(QUrl(SERVER + "/test/" + path));
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        QNetworkReply *reply = json.isEmpty() ? control.get(request) : control.post(request, json.toUtf8());
        QEventLoop loop;
        connect(reply, SIGNAL(finished()), &loop, SLOT(quit()));
        loop.exec();
        QScriptEngine engine;
        QVariant answer = engine.evaluate("(" + QString::fromUtf8(reply->readAll()) + ")").toVariant();
        reply->deleteLater();
        return answer;
    }
    void fault(const QString &match, const QString &mode, int times = 100, const QString &more = QString())
    {
        ask("fault", "{\"match\":\"" + match + "\",\"mode\":\"" + mode + "\",\"times\":" + QString::number(times) + more + "}");
    }
    void clearFaults() { ask("clear", "{}"); }
    QVariantList sent() { return ask("state").toMap()["sent"].toList(); }
    // When the app asked for this, in ms
    QList<double> times(const QString &path)
    {
        QList<double> found;
        foreach (const QVariant &v, ask("state").toMap()["requests"].toList())
            if (v.toMap()["path"].toString().contains(path)) found << v.toMap()["at"].toDouble();
        return found;
    }
    void restart()
    {
        delete api;
        api = new MatrixApi;
        api->restoreSession();
    }
    QString draftInList(const QString &roomId)
    {
        foreach (const QVariant &v, api->loadRooms())
            if (v.toMap()["roomId"].toString() == roomId) return v.toMap()["draft"].toString();
        return "no such room";
    }
    void change(const QString &roomId, const QString &type, const QString &key, const QString &content)
    {
        ask("event", "{\"room\":\"" + roomId + "\",\"type\":\"" + type + "\",\"key\":\"" + key + "\",\"content\":" + content + "}");
    }
    // The name and picture in the list
    QString look(const QString &roomId)
    {
        QVariantMap room = api->roomInfo(roomId);
        return room["displayName"].toString() + "|" + room["avatarUrl"].toString();
    }
    static QString in83(int value, int digits)
    {
        const QString all = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz#$%*+,-.:;=?@[]^_{|}~";
        QString text;
        for (; digits > 0; digits--, value /= 83) text.prepend(all.at(value % 83));
        return text;
    }
    // The chat from its end to its beginning, page by page, as someone scrolls up
    QStringList scrollUp(const QString &roomId)
    {
        QSignalSpy first(api, SIGNAL(messagesReceived(QString,QVariantList)));
        api->fetchMessages(roomId);
        for (int i = 0; i < 250 && first.isEmpty(); i++) QTest::qWait(20);
        if (first.isEmpty()) return QStringList("nothing came");
        QVariantList all = first.at(0).at(1).toList();
        for (int page = 0; page < 20; page++) {
            QSignalSpy older(api, SIGNAL(olderMessages(QString,QVariantList,bool)));
            QVariantMap top = all.first().toMap();
            api->loadOlderMessages(roomId, top["timestamp"].toDouble(), top["eventId"].toString());
            for (int i = 0; i < 250 && older.isEmpty(); i++) QTest::qWait(20);
            if (older.isEmpty()) return QStringList("an older page did not come");
            all = older.at(0).at(1).toList() + all;
            if (!older.at(0).at(2).toBool()) break;
        }
        QStringList texts;
        foreach (const QVariant &v, all) texts << v.toMap()["body"].toString();
        return texts;
    }

private slots:
    void init()
    {
        QByteArray home = "/tmp/home-" + QByteArray::number(qrand()) + "-" + QByteArray::number(QCoreApplication::applicationPid());
        QDir().mkpath(home);
        qputenv("HOME", home);
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, home + "/settings");
        if (qstrcmp(QTest::currentTestFunction(), "logPerBuild") == 0) {
            // What an older build left behind, which didn't note its version
            QFile log(QDir::homePath() + "/pingberry.log"), before(QDir::homePath() + "/pingberry.log.1");
            QVERIFY(log.open(QIODevice::WriteOnly) && before.open(QIODevice::WriteOnly));
            log.write("old build\n");
            before.write("older build\n");
        }
        LogFile::start("1");
        api = new MatrixApi;
        api->login(SERVER, "2c4e19f0", "password");
        WAIT(api->loadRooms().size() == 3 && times("/sync").size() >= 2, 8000);
        QVERIFY(api->keysReady());
    }
    void cleanup()
    {
        if (QTest::currentTestFailed()) printf("The end of the app's log:\n%s\n", LogFile::read().right(1800).constData());
        fflush(stdout);
        delete api;
        api = 0;
    }

    void sending()
    {
        QSignalSpy done(api, SIGNAL(messageSent(QString,QString,QString)));
        api->sendMessage(PLAIN, "hello", "t1");
        WAIT(done.size() == 1, 5000);
        QCOMPARE(sent().size(), 1);
        QCOMPARE(sent().at(0).toMap()["body"].toMap()["body"].toString(), QString("hello"));
    }

    void receiving()
    {
        QSignalSpy news(api, SIGNAL(newMessages(QString,QVariantList)));
        api->setCurrentRoom(OTHER);
        ask("message", "{\"room\":\"!other:x\",\"body\":\"news\"}");
        WAIT(api->roomInfo(OTHER)["lastMessage"].toString().contains("news") || news.size() > 0, 5000);
    }

    void failedThenAgain()
    {
        fault("/send/", "drop");
        QSignalSpy failed(api, SIGNAL(messageFailed(QString,QString,QString)));
        QSignalSpy done(api, SIGNAL(messageSent(QString,QString,QString)));
        api->sendMessage(PLAIN, "hello", "t1");
        WAIT(failed.size() == 1, 8000);
        QCOMPARE(failed.at(0).at(2).toString(), QString("No connection. Please try again when you are online."));
        QCOMPARE(api->failedMessages(PLAIN).size(), 1);
        QCOMPARE(api->failedMessages(PLAIN).at(0).toMap()["body"].toString(), QString("hello"));
        QCOMPARE(api->failedMessages(OTHER).size(), 0);
        clearFaults();
        QVERIFY(api->sendAgain("t1"));
        QVERIFY(!api->sendAgain("t1")); // tapped twice
        WAIT(done.size() == 1, 5000);
        QCOMPARE(sent().size(), 1);
        QCOMPARE(api->failedMessages(PLAIN).size(), 0);
    }

    // It arrived, but the answer did not
    void lostAnswer()
    {
        fault("/send/", "lost");
        QSignalSpy done(api, SIGNAL(messageSent(QString,QString,QString)));
        QSignalSpy failed(api, SIGNAL(messageFailed(QString,QString,QString)));
        api->sendMessage(PLAIN, "hello", "t1");
        WAIT(done.size() + failed.size() > 0, 8000);
        clearFaults();
        if (api->failedMessages(PLAIN).size()) api->sendAgain("t1");
        WAIT(done.size() > 0, 5000);
        QTest::qWait(500);
        QCOMPARE(sent().size(), 1);
        QCOMPARE(api->failedMessages(PLAIN).size(), 0);
    }

    void serverBusy()
    {
        fault("/send/", "status", 1, ",\"status\":429,\"body\":{\"errcode\":\"M_LIMIT_EXCEEDED\",\"error\":\"Too many\",\"retry_after_ms\":1500}");
        QSignalSpy failed(api, SIGNAL(messageFailed(QString,QString,QString)));
        QSignalSpy done(api, SIGNAL(messageSent(QString,QString,QString)));
        api->sendMessage(PLAIN, "hello", "t1");
        WAIT(done.size() == 1, 8000);
        QCOMPARE(failed.size(), 0);
        QList<double> tries = times("/send/");
        QCOMPARE(tries.size(), 2);
        QVERIFY(tries.at(1) - tries.at(0) >= 1450);
    }

    // The words of the server are shown for what is not about the connection
    void refused()
    {
        fault("/send/", "status", 1, ",\"status\":403,\"body\":{\"errcode\":\"M_FORBIDDEN\",\"error\":\"Not here\"}");
        QSignalSpy failed(api, SIGNAL(messageFailed(QString,QString,QString)));
        api->sendMessage(PLAIN, "hello", "t1");
        WAIT(failed.size() == 1, 5000);
        QVERIFY(!failed.at(0).at(2).toString().contains("No connection"));
    }

    void encryptedThenAgain()
    {
        fault("/send/", "drop");
        QSignalSpy failed(api, SIGNAL(messageFailed(QString,QString,QString)));
        QSignalSpy done(api, SIGNAL(messageSent(QString,QString,QString)));
        api->sendMessage(SECRET, "whisper", "t1");
        WAIT(failed.size() == 1, 10000);
        clearFaults();
        QVERIFY(api->sendAgain("t1"));
        WAIT(done.size() == 1, 8000);
        QCOMPARE(sent().size(), 1);
        QVariantMap message = sent().at(0).toMap();
        QCOMPARE(message["type"].toString(), QString("m.room.encrypted"));
        QVERIFY(!message["body"].toMap().contains("body"));
        QVERIFY(!message["body"].toMap()["ciphertext"].toString().isEmpty());
    }

    void photoThenAgain()
    {
        fault("media/v3/upload", "drop");
        QSignalSpy failed(api, SIGNAL(messageFailed(QString,QString,QString)));
        QSignalSpy done(api, SIGNAL(messageSent(QString,QString,QString)));
        api->uploadFile(PLAIN, PHOTO, "p1");
        WAIT(failed.size() == 1, 10000);
        QCOMPARE(api->failedMessages(PLAIN).size(), 1);
        clearFaults();
        QVERIFY(api->sendAgain("p1"));
        WAIT(done.size() == 1, 8000);
        QCOMPARE(sent().size(), 1);
        QCOMPARE(sent().at(0).toMap()["body"].toMap()["msgtype"].toString(), QString("m.image"));
    }

    void drafts()
    {
        QSignalSpy changed(api, SIGNAL(draftChanged(QString)));
        QVariantMap person;
        person["userId"] = "@friend:pingberry.online";
        person["text"]   = "Friend";
        api->saveDraft(PLAIN, "", QString::fromUtf8("half a \"thought\" 😀\nsecond line"), "$e00130", QVariantList() << person);
        api->saveDraft(PLAIN, "$e00001", "in the thread", "", QVariantList());
        QCOMPARE(changed.size(), 1); // the one of a thread is not in the list
        restart();
        QVariantMap draft = api->loadDraft(PLAIN, "");
        QCOMPARE(draft["text"].toString(), QString::fromUtf8("half a \"thought\" 😀\nsecond line"));
        QCOMPARE(draft["replyTo"].toString(), QString("$e00130"));
        QCOMPARE(draft["mentions"].toList().at(0).toMap()["userId"].toString(), person["userId"].toString());
        QCOMPARE(api->loadDraft(PLAIN, "$e00001")["text"].toString(), QString("in the thread"));
        QVERIFY(draftInList(PLAIN).startsWith("half a"));
        QCOMPARE(draftInList(OTHER), QString());
        QVERIFY(api->roomInfo(PLAIN)["draft"].toString().startsWith("half a"));
        api->saveDraft(PLAIN, "", "  \n", "", QVariantList());
        QVERIFY(api->loadDraft(PLAIN, "").isEmpty());
        QCOMPARE(draftInList(PLAIN), QString());
        QCOMPARE(api->loadDraft(PLAIN, "$e00001")["text"].toString(), QString("in the thread"));
    }

    void draftsGoWithTheRoom()
    {
        api->saveDraft("!elsewhere:x", "", "text", "", QVariantList());
        QVERIFY(api->loadDraft("!elsewhere:x", "").isEmpty()); // we are not in that room
        api->saveDraft(PLAIN, "", "one", "", QVariantList());
        api->saveDraft(PLAIN, "$e00001", "two", "", QVariantList());
        api->saveDraft(OTHER, "", "three", "", QVariantList());
        QSignalSpy left(api, SIGNAL(roomLeft(QString)));
        QVERIFY(QMetaObject::invokeMethod(api, "leaveRoom", Q_ARG(QString, PLAIN)));
        WAIT(left.size() == 1, 5000);
        QVERIFY(api->loadDraft(PLAIN, "").isEmpty());
        QVERIFY(api->loadDraft(PLAIN, "$e00001").isEmpty());
        QCOMPARE(api->loadDraft(OTHER, "")["text"].toString(), QString("three"));
    }

    void olderMessages()
    {
        QStringList expected;
        for (int i = 0; i < 130; i++) expected << "old " + QString::number(i);
        QCOMPARE(scrollUp(PLAIN).join("|"), expected.join("|"));
        restart(); // now they come from the phone
        QCOMPARE(scrollUp(PLAIN).join("|"), expected.join("|"));
    }

    void networkChange()
    {
        // Let the running request end, and the next one lead nowhere
        fault("/sync", "hang", 1);
        ask("message", "{\"room\":\"!other:x\",\"body\":\"first\"}");
        QTest::qWait(700);
        ask("message", "{\"room\":\"!other:x\",\"body\":\"second\"}");
        QTest::qWait(1500);
        int before = times("/sync").size();
        api->onNetworkChanged(true);
        WAIT(times("/sync").size() >= before + 2, 3000); // it got an answer and asked for more
    }

    // The program that receives while the app is closed starts, and its first request leads
    // nowhere. Takes 25 seconds.
    void firstSyncHangs()
    {
        const int number = AccountFiles::current().number();
        delete api;
        api = 0;
        ask("message", "{\"room\":\"!other:x\",\"body\":\"while closed\"}");
        fault("/sync", "hang", 1);
        api = new MatrixApi(0, number);
        api->setInBackground(true);
        QSignalSpy arrived(api, SIGNAL(messagesArrived(QString,QString,QString)));
        api->restoreSession();
        QVERIFY(api->keysReady());
        WAIT(arrived.size() == 1, 35000);
        QCOMPARE(arrived.at(0).at(0).toString(), OTHER);
    }

    // A muted chat stays quiet in that program, even if the server doesn't send the rules
    void mutesAreKept()
    {
        const int number = AccountFiles::current().number();
        api->setNotificationMode(PLAIN, "none");
        delete api;
        api = 0;
        ask("message", "{\"room\":\"!plain:x\",\"body\":\"muted\"}");
        ask("message", "{\"room\":\"!other:x\",\"body\":\"not muted\"}");
        fault("/pushrules", "hang");
        api = new MatrixApi(0, number);
        api->setInBackground(true);
        QSignalSpy arrived(api, SIGNAL(messagesArrived(QString,QString,QString)));
        api->restoreSession();
        QCOMPARE(api->notificationMode(PLAIN), QString("none"));
        WAIT(arrived.size() > 0, 8000);
        QTest::qWait(1000);
        QCOMPARE(arrived.size(), 1);
        QCOMPARE(arrived.at(0).at(0).toString(), OTHER);
        const QVariantMap last = ask("state").toMap()["requests"].toList().last().toMap();
        QVERIFY(last["path"].toString().endsWith("/sync") && last["filter"].toString().contains("\"presence\":{\"types\":[]}"));
    }

    // The OpenSSL here is newer than any on a phone. It must be left alone, as it would crash.
    void newerOpenSsl()
    {
        Tls::prepare();
        QVERIFY(Tls::has13());
        SSL_CTX *context = SSL_CTX_new(SSLv23_client_method());
        SSL *ssl = SSL_new(context);
        QVERIFY(ssl);
        SSL_free(ssl);
        SSL_CTX_free(context);
    }

    void retryPauses()
    {
        fault("/sync", "status", 100, ",\"status\":502");
        int before = times("/sync").size();
        ask("message", "{\"room\":\"!other:x\",\"body\":\"news\"}");
        WAIT(times("/sync").size() >= before + 3, 25000);
        QList<double> t = times("/sync").mid(before);
        double first = t.at(1) - t.at(0), second = t.at(2) - t.at(1);
        QVERIFY2(first > 4500 && first < 6500, qPrintable(QString::number(first)));
        QVERIFY2(second > 9500 && second < 11500, qPrintable(QString::number(second)));
        // Opening the app doesn't wait for the next try
        api->setInBackground(true);
        clearFaults();
        before = times("/sync").size();
        api->setInBackground(false);
        WAIT(times("/sync").size() > before, 2000);
    }

    // A message that was on its way when the network changed. Takes half a minute.
    void stuckMessage()
    {
        fault("/send/", "hang", 1);
        QSignalSpy failed(api, SIGNAL(messageFailed(QString,QString,QString)));
        QSignalSpy done(api, SIGNAL(messageSent(QString,QString,QString)));
        api->sendMessage(PLAIN, "hello", "t1");
        WAIT(times("/send/").size() == 1, 3000);
        api->onNetworkChanged(true);
        WAIT(failed.size() == 1, 34000);
        QVERIFY(api->sendAgain("t1"));
        WAIT(done.size() == 1, 5000);
        QCOMPARE(sent().size(), 1);
    }

    // The search for the server's real address gets no answer. Takes 15 seconds.
    void silentServer()
    {
        api->logout();
        QVERIFY(!api->keysReady());
        fault(".well-known", "hang");
        api->login(SERVER, "2c4e19f0", "password");
        WAIT(api->keysReady() && api->loadRooms().size() == 3, 20000);
    }

    void emptyValues()
    {
        Database db;
        QVERIFY(db.open(QDir::homePath() + "/values.db"));
        db.saveSyncState("name", "before");
        db.saveSyncState("name", QString());
        QCOMPARE(db.loadSyncState("name"), QString(""));
    }

    // The list of rooms has the same as asking for each
    void roomStates()
    {
        ask("message", "{\"room\":\"!other:x\",\"body\":\"new\"}");
        WAIT(api->unreadCount(OTHER) == 1, 5000);
        Database db;
        QVERIFY(db.open(QDir::homePath() + "/states.db"));
        api->muteUntil(PLAIN, QDateTime::currentMSecsSinceEpoch() + 3600000.0);
        int muted = 0;
        foreach (const QVariant &v, api->loadRooms()) {
            QVariantMap room = v.toMap();
            QString id = room["roomId"].toString();
            QCOMPARE(room["unread"].toInt(), api->unreadCount(id));
            QCOMPARE(room["marked"].toBool(), api->markedUnread(id));
            QCOMPARE(room["tag"].toString(), api->roomTag(id));
            QCOMPARE(room["muted"].toBool(), api->mutedUntil(id) > 0 || api->notificationMode(id) == "none");
            if (room["muted"].toBool()) muted++;
        }
        QCOMPARE(muted, 1);
        // An unlocked event without text
        db.saveMessage(PLAIN, "$locked", "@a:x", "locked", 5, "m.text", "", 0);
        db.updateDecryptedMessage("$locked", QString(), "m.text", "", 0);
        QCOMPARE(db.loadMessage(PLAIN, "$locked")["body"].toString(), QString(""));
    }

    // A room keeps its name and picture, whoever joins
    void groupNames()
    {
        const QString room = "!group:x", friendId = "@friend:pingberry.online";
        ask("room", "{\"room\":\"" + room + "\"}");
        change(room, "m.room.name", "", "{\"name\":\"Berry pickers\"}");
        WAIT(look(room) == "Berry pickers|", 5000);
        change(room, "m.room.member", friendId, "{\"membership\":\"join\",\"displayname\":\"Friend\",\"avatar_url\":\"mxc://x/friend\"}");
        WAIT(api->isDirectChat(room), 5000);
        QTest::qWait(500);
        QCOMPARE(look(room), QString("Berry pickers|"));
        // Another address is no new name
        change(room, "m.room.canonical_alias", "", "{\"alias\":\"#berries:x\"}");
        change(room, "m.room.member", "@anna:x", "{\"membership\":\"join\",\"displayname\":\"Anna\"}");
        WAIT(api->isGroupChat(room), 5000);
        QCOMPARE(look(room), QString("Berry pickers|"));
        change(room, "m.room.avatar", "", "{\"url\":\"mxc://x/berries\"}");
        WAIT(look(room) == "Berry pickers|mxc://x/berries", 5000);
        change(room, "m.room.name", "", "{\"name\":\"Jam makers\"}");
        WAIT(look(room) == "Jam makers|mxc://x/berries", 5000);
        change(room, "m.room.name", "", "{}");
        WAIT(look(room) == "#berries:x|mxc://x/berries", 5000);
    }

    // Without a name, it is called after the people in it
    void unnamedRooms()
    {
        const QString room = "!unnamed:x", friendId = "@friend:pingberry.online";
        ask("room", "{\"room\":\"" + room + "\"}");
        change(room, "m.room.member", friendId, "{\"membership\":\"join\",\"displayname\":\"Friend\",\"avatar_url\":\"mxc://x/friend\"}");
        WAIT(look(room) == "Friend|mxc://x/friend", 5000);
        change(room, "m.room.member", friendId, "{\"membership\":\"join\",\"displayname\":\"Fred\",\"avatar_url\":\"mxc://x/friend\"}");
        WAIT(look(room) == "Fred|mxc://x/friend", 5000);
        change(room, "m.room.member", "@anna:x", "{\"membership\":\"join\",\"displayname\":\"Anna\"}");
        WAIT(look(room) == "Anna, Fred|", 5000);
        change(room, "m.room.member", "@anna:x", "{\"membership\":\"leave\"}");
        WAIT(look(room) == "Fred|mxc://x/friend", 5000);
    }

    // A group that one other person has joined is among the rooms, unless the account says that
    // it is a direct chat
    void smallGroups()
    {
        const QString group = "!group:x", unnamed = "!unnamed:x", friendId = "@friend:pingberry.online";
        const QString joins = "{\"membership\":\"join\",\"displayname\":\"Friend\"}";
        ask("room", "{\"room\":\"" + group + "\"}");
        change(group, "m.room.name", "", "{\"name\":\"Berry pickers\"}");
        change(group, "m.room.member", friendId, joins);
        ask("room", "{\"room\":\"" + unnamed + "\"}");
        change(unnamed, "m.room.member", friendId, joins);
        WAIT(api->isDirectChat(group) && api->isDirectChat(unnamed), 5000);
        WAIT(!api->isDirectMessage(group), 5000);
        QVERIFY(api->isDirectMessage(unnamed)); // no name, so it can only be a direct one

        // Named by someone, but on the list
        QSignalSpy lists(api, SIGNAL(roomListChanged()));
        ask("direct", "{\"" + friendId + "\":[\"" + group + "\"]}");
        WAIT(api->isDirectMessage(group) && lists.size() > 0, 5000);
        lists.clear();
        ask("direct", "{}");
        WAIT(!api->isDirectMessage(group) && lists.size() > 0, 5000);

        // The name comes and goes
        lists.clear();
        change(unnamed, "m.room.name", "", "{\"name\":\"Jam makers\"}");
        WAIT(!api->isDirectMessage(unnamed) && lists.size() > 0, 5000);
        lists.clear();
        change(unnamed, "m.room.name", "", "{}");
        WAIT(api->isDirectMessage(unnamed) && lists.size() > 0, 5000);

        restart();
        QVERIFY(!api->isDirectMessage(group) && api->isDirectMessage(unnamed));

        // Writing to them must not open the group
        QSignalSpy ready(api, SIGNAL(newChatReady(QString)));
        api->startDirectChat(friendId);
        WAIT(ready.size() == 1, 5000);
        QVERIFY(ready.at(0).at(0).toString() != group);
    }

    // The list of direct chats is there from the first sync, or is asked for after an update
    void directList()
    {
        const QString friendId = "@friend:pingberry.online";
        QVERIFY(!api->isDirectMessage(PLAIN)); // has a name, and the account has no list
        ask("direct", "{\"" + friendId + "\":[\"!plain:x\"]}");
        WAIT(api->isDirectMessage(PLAIN), 5000);
        delete api;
        api = 0;
        QDirIterator files(QDir::homePath(), QStringList() << "*.db", QDir::Files, QDirIterator::Subdirectories);
        int changed = 0;
        while (files.hasNext()) {
            Database db;
            if (!db.open(files.next()) || db.loadRoom(PLAIN).isEmpty()) continue;
            db.saveSyncState("direct_rooms", "");
            db.saveSyncState("direct_loaded", "");
            changed++;
        }
        QCOMPARE(changed, 1);
        fault("account_data/m.direct", "status", 1);
        api = new MatrixApi;
        api->restoreSession();
        QTest::qWait(1000);
        QVERIFY(api->isDirectMessage(OTHER)); // as before, while there is no answer
        restart();
        WAIT(!api->isDirectMessage(OTHER), 5000);
        QVERIFY(api->isDirectMessage(PLAIN));

        api->logout();
        WAIT(!api->loggedIn(), 5000);
        api->login(SERVER, "2c4e19f0", "password");
        WAIT(api->loadRooms().size() == 3, 8000);
        QVERIFY(api->isDirectMessage(PLAIN) && !api->isDirectMessage(OTHER));
    }

    // Pictures of the list that the server has lost are not asked for at every start
    void missingPictures()
    {
        const QString gone = "mxc://x/gone", there = "mxc://x/there";
        fault("download/x/gone", "status", 100, ",\"status\":404");
        QSignalSpy arrived(api, SIGNAL(mediaDownloaded(QString,QString)));
        QCOMPARE(api->listPicture(gone), QString());
        api->listPicture(gone);
        api->listPicture(there);
        QCOMPARE(times("download/x/").size(), 0); // not while the list is being made
        WAIT(arrived.size() == 1 && times("download/x/gone").size() == 1, 5000);
        QVERIFY(api->listPicture(there).startsWith("file://"));
        QTest::qWait(1500);
        api->listPicture(gone);
        restart();
        api->listPicture(gone);
        QTest::qWait(500);
        QCOMPARE(times("download/x/gone").size(), 1);
        api->localMediaUrl(gone); // when someone opens it, it is tried
        WAIT(times("download/x/gone").size() == 2, 5000);
        // A server that has a problem now may have it later
        fault("download/x/busy", "status", 1, ",\"status\":500");
        api->listPicture("mxc://x/busy");
        WAIT(times("download/x/busy").size() == 1, 5000);
        QTest::qWait(300);
        api->listPicture("mxc://x/busy");
        WAIT(times("download/x/busy").size() == 2, 5000);
    }

    // Reactions of other apps, in the form that our fonts have
    void reactionForms()
    {
        const QString before = QDir::currentPath(), place = QDir::homePath() + "/files";
        QVERIFY(QDir().mkpath(place + "/app/native") && QFile::link("/src/assets", place + "/app/native/assets"));
        QDir::setCurrent(place);
        Emoji emoji;
        const QString joy = QString::fromUtf8("\xF0\x9F\x98\x82"), thumb = QString::fromUtf8("\xF0\x9F\x91\x8D"),
                      tone = QString::fromUtf8("\xF0\x9F\x8F\xBD"), heart = QString(QChar(0x2764)), picture = QString(QChar(0xFE0F));
        QCOMPARE(emoji.shown(joy), joy);
        QCOMPARE(emoji.shown(joy + picture), joy);
        QCOMPARE(emoji.shown(thumb + picture), thumb);
        QCOMPARE(emoji.shown(heart), heart + picture);
        QCOMPARE(emoji.shown(heart + picture), heart + picture);
        QCOMPARE(emoji.shown("1" + picture + QChar(0x20E3)), "1" + picture + QChar(0x20E3));
        QCOMPARE(emoji.shown(thumb + tone + picture), thumb + tone);
        QCOMPARE(emoji.shown("+1 yes"), QString("+1 yes"));
        // All that can be chosen stay as they are
        QFile list("/src/assets/emoji/list.txt");
        QVERIFY(list.open(QIODevice::ReadOnly));
        int count = 0;
        foreach (const QString &line, QString::fromUtf8(list.readAll()).split('\n', QString::SkipEmptyParts)) {
            if (line.startsWith("# ")) continue;
            QCOMPARE(emoji.shown(line), line);
            count++;
        }
        QVERIFY(count > 1800);
        QDir::setCurrent(before);
    }

    // Older builds called groups after the first who joined. That is put right at the next start.
    void wrongNames()
    {
        const QString room = "!group:x";
        ask("room", "{\"room\":\"" + room + "\"}");
        change(room, "m.room.name", "", "{\"name\":\"Berry pickers\"}");
        change(room, "m.room.member", "@anna:x", "{\"membership\":\"join\",\"displayname\":\"Anna\"}");
        change(room, "m.room.member", "@bert:x", "{\"membership\":\"join\",\"displayname\":\"Bert\"}");
        change(room, "m.room.avatar", "", "{\"url\":\"mxc://x/berries\"}");
        WAIT(api->isGroupChat(room) && look(room) == "Berry pickers|mxc://x/berries", 5000);
        delete api;
        api = 0;
        QDirIterator files(QDir::homePath(), QStringList() << "*.db", QDir::Files, QDirIterator::Subdirectories);
        int changed = 0;
        while (files.hasNext()) {
            Database db;
            if (!db.open(files.next()) || db.loadRoom(room).isEmpty()) continue;
            db.updateRoomName(room, "Anna");
            db.saveRoomAvatar(room, "mxc://x/anna");
            db.saveSyncState("named:" + room, "");
            changed++;
        }
        QCOMPARE(changed, 1);
        api = new MatrixApi;
        api->restoreSession();
        WAIT(look(room) == "Berry pickers|mxc://x/berries", 5000);
    }

    // Nothing in the log says that a signal or slot doesn't exist
    void connections()
    {
        api->onNetworkChanged(true);
        QTest::qWait(300);
        QVERIFY(!LogFile::read().contains("Object::connect"));
    }

    void halfDownload()
    {
        fault("/media/download/", "cut");
        QSignalSpy failed(api, SIGNAL(mediaFailed(QString)));
        QSignalSpy done(api, SIGNAL(mediaDownloaded(QString,QString)));
        QCOMPARE(api->localMediaUrl("mxc://x/picture"), QString());
        WAIT(failed.size() + done.size() > 0, 8000);
        QCOMPARE(done.size(), 0);
        QCOMPARE(QDir(QDir::homePath() + "/media_cache").entryList(QDir::Files).join(" "), QString());
        clearFaults();
        api->localMediaUrl("mxc://x/picture");
        WAIT(done.size() == 1, 5000);
        QString path = api->localMediaUrl("mxc://x/picture").mid(7);
        QCOMPARE((int)QFileInfo(path).size(), 60000);
    }

    // Chats show a small copy of a photo, and the photo itself stays as it is
    void photoPreview()
    {
        QSignalSpy done(api, SIGNAL(messageSent(QString,QString,QString)));
        QSignalSpy ready(api, SIGNAL(pictureReady(QString)));
        QSignalSpy loaded(api, SIGNAL(mediaDownloaded(QString,QString)));
        api->uploadFile(PLAIN, PHOTO, "p1", "", "", "", "", "");
        WAIT(done.size() == 1, 8000);
        QString url = sent().at(0).toMap()["body"].toMap()["url"].toString();
        QString original = api->localMediaUrl(url).mid(7);
        QVERIFY(QFile::remove(original)); // as on another device: it has to be downloaded

        QCOMPARE(api->photoPreview(url, 500), QString());
        QCOMPARE(api->photoPreview(url, 500), QString());
        WAIT(loaded.size() == 1, 5000);
        QCOMPARE(api->photoPreview(url, 500), QString());
        QCOMPARE(api->photoPreview(url, 500), QString()); // asked twice, made once
        WAIT(ready.size() == 1, 5000);
        QTest::qWait(300);
        QCOMPARE(ready.size(), 1);
        QCOMPARE(times("/media/download/").size(), 1);
        QString path = api->photoPreview(url, 500);
        QVERIFY(path.startsWith("file://") && path != "file://" + original);
        QCOMPARE(QImage(path.mid(7)).size(), QSize(750, 500));
        QFile a(original), b(PHOTO);
        QVERIFY(a.open(QIODevice::ReadOnly) && b.open(QIODevice::ReadOnly));
        QCOMPARE(a.readAll(), b.readAll());

        // Nothing of it stays when the message is deleted, also if the copy is just being made
        QFile::remove(path.mid(7));
        QCOMPARE(api->photoPreview(url, 500), QString());
        ask("redact", "{\"room\":\"!plain:x\",\"id\":\"" + sent().at(0).toMap()["id"].toString() + "\"}");
        WAIT(!QFile::exists(original), 5000);
        QTest::qWait(500);
        QCOMPARE(QDir(QDir::homePath() + "/media_cache").entryList(QDir::Files).join(" "), QString());
    }

    // What is no picture, or small enough, is shown as it is and not tried again and again
    void noPreview()
    {
        QSignalSpy ready(api, SIGNAL(pictureReady(QString)));
        api->photoPreview("mxc://x/picture", 500); // 60000 equal bytes
        for (int i = 0; i < 100 && api->localMediaUrl("mxc://x/picture").isEmpty(); i++) QTest::qWait(20);
        QCOMPARE(api->photoPreview("mxc://x/picture", 500), QString());
        WAIT(ready.size() == 1, 5000);
        QCOMPARE(api->photoPreview("mxc://x/picture", 500), api->localMediaUrl("mxc://x/picture"));
        QVERIFY(!MediaFile::makePreview(PHOTO, QDir::homePath() + "/p", 800));
        QVERIFY(!QFile::exists(QDir::homePath() + "/p"));
    }

    void faces()
    {
        QSignalSpy ready(api, SIGNAL(pictureReady(QString)));
        QString path = QDir::homePath() + "/media_cache/mxc___x_face_small";
        QVERIFY(QFile::copy(PHOTO, path));
        QCOMPARE(api->roundFace("mxc://x/face#small"), QString());
        WAIT(ready.size() == 1, 5000);
        QImage face(api->roundFace("mxc://x/face#small").mid(7));
        QCOMPARE(face.size(), QSize(72, 72));
        QCOMPARE(qAlpha(face.pixel(0, 0)), 0);
        QCOMPARE(qAlpha(face.pixel(36, 36)), 255);
    }

    // Logging out leaves no files, also not from work that was going on
    void logoutDuringWork()
    {
        QString cache = QDir::homePath() + "/media_cache";
        for (int i = 0; i < 6; i++) {
            QVERIFY(QFile::copy(PHOTO, cache + "/mxc___x_p" + QString::number(i)));
            QCOMPARE(api->photoPreview("mxc://x/p" + QString::number(i), 500), QString());
        }
        QSignalSpy ready(api, SIGNAL(pictureReady(QString)));
        QTest::qWait(20);
        int before = ready.size();
        api->logout();
        QCOMPARE(QDir(cache).entryList(QDir::Files).join(" "), QString());
        QTest::qWait(500);
        QCOMPARE(QDir(cache).entryList(QDir::Files).join(" "), QString());
        QCOMPARE(ready.size(), before);
    }

    // For each way to hold a camera, the same as what is used for backgrounds
    void uprightPreviews()
    {
        QString path = QDir::homePath() + "/turned.jpg", small = QDir::homePath() + "/small";
        QImage photo = QImage(PHOTO).convertToFormat(QImage::Format_RGB32);
        QVERIFY(photo.save(path, "JPEG", 95));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QByteArray jpeg = file.readAll();
        file.close();
        QImage colors = photo.rgbSwapped(); // red first in memory
        for (int turn = 1; turn <= 8; turn++) {
            QByteArray exif = QByteArray::fromHex("ffe10022457869660000" "4d4d002a00000008" "0001" "011200030000000100") +
                   char(turn) + QByteArray::fromHex("0000" "00000000");
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(jpeg.left(2) + exif + jpeg.mid(2));
            file.close();
            QCOMPARE(MediaFile::exifOrientation(path), turn);
            QVERIFY(MediaFile::makePreview(path, small, 400));
            PhotoScaler::Result right;
            QVERIFY(PhotoScaler::prepare(colors.constBits(), 1200, 800, colors.bytesPerLine(), turn, 400, right));
            QImage made = QImage(small).convertToFormat(QImage::Format_RGB32);
            QCOMPARE(made.size(), QSize(right.width, right.height));
            double off = 0;
            for (int y = 0; y < right.height; y++)
                for (int x = 0; x < right.width; x++)
                    off += qAbs(qGreen(made.pixel(x, y)) - right.pixels[(y * right.width + x) * 4 + 1]);
            off /= right.width * right.height;
            QVERIFY2(off < 5, qPrintable(QString("orientation %1 differs by %2").arg(turn).arg(off)));
        }
        // Of a panorama, only the middle
        QVERIFY(photo.scaled(3000, 600).save(path, "JPEG"));
        QVERIFY(MediaFile::makePreview(path, small, 400));
        QCOMPARE(QImage(small).size(), QSize(800, 400));
    }

    // A BlurHash as in its description, with 4 x 3 parts, against the photo it was made of
    void blurs()
    {
        const int W = 60, H = 40, NX = 4, NY = 3;
        QImage photo = QImage(PHOTO).scaled(W, H, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        double part[NX * NY][3] = {}, most = 0;
        for (int i = 0; i < NX * NY; i++) {
            for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
                double b = cos(M_PI * (i % NX) * x / W) * cos(M_PI * (i / NX) * y / H) * (i ? 2.0 : 1.0) / (W * H);
                QRgb p = photo.pixel(x, y);
                int color[3] = { qRed(p), qGreen(p), qBlue(p) };
                for (int c = 0; c < 3; c++) part[i][c] += b * pow(color[c] / 255.0, 2.2);
            }
            for (int c = 0; c < 3 && i; c++) most = qMax(most, qAbs(part[i][c]));
        }
        int top = qBound(0, int(most * 166 - 0.5), 82);
        QString hash = in83(NX - 1 + (NY - 1) * 9, 1) + in83(top, 1);
        int average = 0;
        for (int c = 0; c < 3; c++) average = average * 256 + int(pow(part[0][c], 1 / 2.2) * 255 + 0.5);
        hash += in83(average, 4);
        for (int i = 1; i < NX * NY; i++) {
            int value = 0;
            for (int c = 0; c < 3; c++) {
                double v = part[i][c] / ((top + 1) / 166.0);
                value = value * 19 + qBound(0, int(floor((v < 0 ? -sqrt(-v) : sqrt(v)) * 9 + 9.5)), 18);
            }
            hash += in83(value, 2);
        }

        // It is there while the photo loads, and gone when it is loaded
        fault("/media/download/", "hang");
        QSignalSpy ready(api, SIGNAL(pictureReady(QString)));
        ask("message", "{\"room\":\"!plain:x\",\"content\":{\"msgtype\":\"m.image\",\"body\":\"p\",\"url\":\"mxc://x/blurred\","
                       "\"info\":{\"w\":1200,\"h\":800,\"xyz.amorgan.blurhash\":\"" + hash + "\"}}}");
        WAIT(api->photoBlur("mxc://x/blurred") != "", 5000);
        QString path = api->photoBlur("mxc://x/blurred").mid(7);
        QImage blur(path), small = photo.scaled(32, 21, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        QCOMPARE(blur.size(), small.size());
        double off = 0, flat = 0;
        for (int y = 0; y < 21; y++) for (int x = 0; x < 32; x++) {
            off  += qAbs(qGreen(blur.pixel(x, y)) - qGreen(small.pixel(x, y)));
            flat += qAbs(((average >> 8) & 255) - qGreen(small.pixel(x, y)));
        }
        QVERIFY2(off < flat * 0.8, qPrintable(QString("differs by %1, one color by %2").arg(off / 672).arg(flat / 672)));
        QVERIFY(QFile::copy(PHOTO, path.left(path.size() - 5)));
        api->photoPreview("mxc://x/blurred", 500);
        WAIT(ready.size() == 1, 5000);
        QVERIFY(!QFile::exists(path));

        // One from the project's own examples, and what other people may send instead
        QString target = QDir::homePath() + "/blur";
        QVERIFY(MediaFile::makeBlur("LEHV6nWB2yk8pyo0adR*.7kCMdnj", 0, 0, target));
        QFile::remove(target);
        QStringList bad;
        bad << "" << "L" << "LEHV6nWB2yk8pyo0adR*.7kCMdn" << "LEHV6nWB2yk8pyo0adR*.7kCMdnj0" << "LEHV6nWB2yk8pyo0adR*.7kCMd\"j"
            << "~~~~~~" << "L~~~~~~~~~~~~~~~~~~~~~~~~~~~" << QString(166, '~') << QString(QChar(0x20AC)).repeated(28);
        foreach (const QString &b, bad) QVERIFY2(!MediaFile::makeBlur(b, 4, 3, target), qPrintable(b));
        QVERIFY(!QFile::exists(target));
    }

    void encryptedDownload()
    {
        // From NIST SP 800-38A, F.5.5, where the counter also carries over
        QByteArray locked, plain = QByteArray::fromHex("6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e51");
        QVERIFY(MediaFile::aes256CtrCrypt(QByteArray::fromHex("603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4"),
                                          QByteArray::fromHex("f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff"), plain, locked));
        QCOMPARE(locked.toHex(), QByteArray("601ec313775789a5b7a7f504bbf3d228f443e3ca4d62b59aca84e990cacaf5c5"));
        QVERIFY(!MediaFile::aes256CtrCrypt(QByteArray("short"), QByteArray(16, 'i'), plain, locked));
        QByteArray key(32, 'k'), iv(16, 'i'), secret, text(100001, 't');
        MediaFile::aes256CtrCrypt(key, iv, text, secret);
        QVariantMap file, jwk, hashes;
        jwk["k"] = QString(key.toBase64());
        hashes["sha256"] = QString(MediaFile::sha256Hash(secret).toBase64());
        file["key"] = jwk; file["iv"] = QString(iv.toBase64()); file["hashes"] = hashes;
        QString path = QDir::homePath() + "/file";
        QVERIFY(MediaFile::saveDownload(file, secret, path));
        QFile saved(path);
        QVERIFY(saved.open(QIODevice::ReadOnly) && saved.readAll() == text);
        saved.remove();
        secret[5] = secret[5] + 1; // changed on the way
        QVERIFY(!MediaFile::saveDownload(file, secret, path));
        QVERIFY(!QFile::exists(path) && !QFile::exists(path + ".part"));
    }

    // A call in the older way, from phone to phone
    void directCall()
    {
        CallLink a, b;
        QVERIFY(a.open("192.168.80.1:9") && b.open("192.168.80.1:9")); // no answer there, so 2 s each
        QVERIFY(b.setOffer(a.offer(true)) && a.setAnswer(b.answer()));
        QElapsedTimer time;
        time.start();
        while (time.elapsed() < 5000 && (a.state() != CallLink::Talking || b.state() != CallLink::Talking)) { a.step(5); b.step(5); }
        QCOMPARE((int)a.state(), (int)CallLink::Talking);
        QCOMPARE((int)b.state(), (int)CallLink::Talking);
        QStringList atA, atB;
        for (int i = 0; i < 300; i++) { // more than the 64 that are remembered
            a.send("a" + QString::number(i).toStdString());
            b.send("b" + QString::number(i).toStdString());
            a.step(1); b.step(1);
            std::vector<CallLink::Piece> pieces = a.take();
            for (size_t j = 0; j < pieces.size(); j++) atA << QString::fromStdString(pieces[j].opus);
            pieces = b.take();
            for (size_t j = 0; j < pieces.size(); j++) atB << QString::fromStdString(pieces[j].opus);
        }
        QVERIFY(atA.size() > 290 && atB.size() > 290);
        QCOMPARE(atA.at(5), QString("b5"));
        QCOMPARE(atB.at(200), QString("a200"));
        QCOMPARE(a.refused() + b.refused(), 0);
    }

    // Against what a browser makes of it (WebCrypto), and what may arrive
    void frameKeys()
    {
        QProcess node;
        node.start("node", QStringList() << "/src/tests/frame.mjs");
        QVERIFY(node.waitForFinished(10000));
        QByteArray hex = QByteArray::fromHex(node.readAllStandardOutput().trimmed());
        const std::string frame(hex.constData(), hex.size()), raw("0123456789abcdef");
        FrameKeys keys;
        QVERIFY(keys.open(frame).empty()); // no key yet
        QVERIFY(keys.set(7, raw) && !keys.set(256, raw) && !keys.set(1, "short"));
        QCOMPARE(QString::fromStdString(keys.open(frame)), QString("xhello"));
        for (size_t i = 0; i < frame.size(); i++) { // every byte counts, also the readable one
            std::string changed = frame;
            changed[i] ^= 1;
            QVERIFY(keys.open(changed).empty());
            QVERIFY(keys.open(frame.substr(0, i)).empty());
        }
        const std::string one = keys.lock("xhello", 7), two = keys.lock("xhello", 7);
        QVERIFY(one != two && one.size() == 36 && keys.lock("x", 3).empty() && keys.lock("", 7).empty());
        QCOMPARE(QString::fromStdString(keys.open(one)), QString("xhello"));
        QCOMPARE(QString::fromStdString(keys.open(keys.lock("x", 7))), QString("x"));
    }

    // As a call's pictures go to LiveKit's apps. Against its own library: tools/test-room.sh
    void lockedPictures()
    {
        const std::string start("\0\0\0\1", 4), small("\0\0\1", 3), raw("0123456789abcdef");
        // Baseline, 640x480, without anything after the size; and settings that promise already
        const std::string bare("\x67\x42\xc0\x1e\xda\x02\x80\xf6\x40", 9);
        const std::string good("\x67\x42\xc0\x16\x8c\x68\x0a\x03\xd3\x01\x01\xe1\x10\x8d\x40", 15);
        const std::string more = LockedPicture::promise(bare);
        QVERIFY(more.size() > bare.size() && more.substr(0, 8) == bare.substr(0, 8));
        QVERIFY(LockedPicture::promise(more) == more && LockedPicture::promise(good) == good);
        QVERIFY(LockedPicture::promise(bare.substr(0, 6)) == bare.substr(0, 6)); // cut off

        std::string slice("\x65\xb8", 2);
        for (int i = 0; i < 3000; i++) slice += (char)(i % 7 ? i | 4 : 0); // never like a start code
        slice += '\x80';
        const std::string pps("\x68\xce\x3c\x80", 4);
        const std::string unit = LockedPicture::tidy(small + "\x09\x10" + small + good + small + pps + small + slice + '\0');
        QVERIFY(unit == start + good + start + pps + start + slice);
        QVERIFY(LockedPicture::whole(unit) && !LockedPicture::whole(start + "\x61\xe0rest") && !LockedPicture::whole(start + pps));

        FrameKeys keys, wrong;
        QVERIFY(LockedPicture::lock(keys, unit, 0).empty());
        QVERIFY(keys.set(0, raw) && wrong.set(0, "another key 0123"));
        QVERIFY(LockedPicture::lock(keys, start + pps, 0).empty());
        const size_t clear = unit.size() - slice.size() + 2;
        for (int i = 0; i < 300; i++) {
            const std::string locked = LockedPicture::lock(keys, unit, 0);
            QVERIFY(locked.substr(0, clear) == unit.substr(0, clear) && locked.find(slice.substr(2, 50)) == std::string::npos);
            // Nothing in it looks like a start code, and the number at the end has no zeros
            QVERIFY(locked.find(small, clear) == std::string::npos && locked.find(std::string(3, 0), clear) == std::string::npos);
            QVERIFY(locked.substr(locked.size() - 14, 12).find('\0') == std::string::npos);
            QVERIFY(LockedPicture::open(keys, locked) == unit);
            if (i) continue;
            QVERIFY(LockedPicture::open(wrong, locked).empty() && LockedPicture::open(keys, locked.substr(0, locked.size() - 1)).empty());
            std::string changed = locked;
            changed[6] ^= 1; // readable, but protected
            QVERIFY(LockedPicture::open(keys, changed).empty());
        }

        // VP8 begins with its size and, if whole, a mark
        const std::string first = std::string("\x10\x02\0\x9d\x01\x2a\x80\x02\x68\x01", 10) + "rest", later("\x31\x02\0more", 7);
        QVERIFY(LockedPicture::vp8(first) && LockedPicture::vp8(later) && !LockedPicture::vp8(unit) && !LockedPicture::vp8(""));
        QVERIFY(LockedPicture::whole(first) && !LockedPicture::whole(later));
        QVERIFY(LockedPicture::open(keys, keys.lock(first, 0, 10)) == first && LockedPicture::open(keys, keys.lock(later, 0, 3)) == later);
        QVERIFY(LockedPicture::open(wrong, keys.lock(first, 0, 10)).empty() && LockedPicture::open(keys, "x").empty());
    }

    // It is kept in a file and easily shared
    void logIsPrivate()
    {
        QSignalSpy done(api, SIGNAL(messageSent(QString,QString,QString)));
        QSignalSpy failed(api, SIGNAL(messageFailed(QString,QString,QString)));
        api->sendMessage(PLAIN, "zebra one", "t1");
        api->sendMessage(SECRET, "zebra two", "t2");
        api->uploadFile(PLAIN, PHOTO, "p1", "", "", "", "", "zebra three");
        WAIT(done.size() == 3, 10000);
        fault("/send/", "drop");
        api->sendMessage(PLAIN, "zebra four", "t3");
        WAIT(failed.size() == 1, 8000);
        api->saveDraft(PLAIN, "", "zebra five", "", QVariantList());
        ask("message", "{\"room\":\"!other:x\",\"body\":\"zebra six\"}");
        scrollUp(OTHER);
        QByteArray log = LogFile::read();
        QVERIFY(log.contains("Not sent, tid t3") || log.contains("Send error"));
        QVERIFY(!log.contains("zebra"));
        QVERIFY(!log.contains("SECRET-TOKEN"));
        QVERIFY(!log.contains("photo.png"));
        api->logout();
        QVERIFY(!LogFile::read().contains("Send error"));
    }

    void logPerBuild()
    {
        QVERIFY(!LogFile::read().contains("old build") && !LogFile::read().contains("older build"));
        LogFile::write("first run");
        // start() works once in each run of the app, so other runs of this program
        QString program = QCoreApplication::applicationFilePath();
        QCOMPARE(QProcess::execute(program, QStringList() << "--log" << "1"), 0);
        QVERIFY(LogFile::read().contains("first run") && LogFile::read().contains("run of 1"));
        QCOMPARE(QProcess::execute(program, QStringList() << "--log" << "2"), 0);
        QVERIFY(!LogFile::read().contains("first run") && !LogFile::read().contains("run of 1"));
        QVERIFY(LogFile::read().contains("run of 2"));
    }

    // The app and the background program never use the accounts at the same time
    void turns()
    {
        const QString program = QCoreApplication::applicationFilePath();
        QProcess service;
        service.start(program, QStringList() << "--service" << "good");
        QVERIFY(service.waitForStarted());
        QVERIFY(service.waitForReadyRead(5000));
        QCOMPARE(service.readAll(), QByteArray("taken\n"));
        QCOMPARE(int(Turn::take()), int(Turn::Taken));

        // The app starts: the service closes everything first
        QElapsedTimer time;
        time.start();
        QCOMPARE(int(Turn::waitFor(20000)), int(Turn::Mine));
        QVERIFY(time.elapsed() < 2000);
        QVERIFY(service.waitForReadyRead(2000));
        QCOMPARE(service.readAll(), QByteArray("closed\n"));
        // It doesn't take it back while the app runs, connected or not
        QVERIFY(!service.waitForReadyRead(3500));
        // The app closes
        Turn::give();
        QVERIFY(service.waitForReadyRead(8000));
        QCOMPARE(service.readAll(), QByteArray("taken\n"));

        // Someone who doesn't know the secret gets nothing
        quint16 port;
        QByteArray secret;
        qint64 process;
        QVERIFY(Turn::readAddress(port, secret, process));
        QCOMPARE(process, qint64(service.pid()));
        QTcpSocket stranger;
        stranger.connectToHost("127.0.0.1", port);
        QVERIFY(stranger.waitForConnected(1000));
        stranger.write("let me in\n");
        stranger.waitForDisconnected(1000);
        QCOMPARE(stranger.state(), QAbstractSocket::UnconnectedState);
        QVERIFY(!service.waitForReadyRead(500));

        // It dies: the turn is free at once
        service.kill();
        service.waitForFinished();
        QCOMPARE(int(Turn::take()), int(Turn::Mine));
        Turn::give();
    }

    void stuckService()
    {
        QProcess service;
        service.start(QCoreApplication::applicationFilePath(), QStringList() << "--service" << "stuck");
        QVERIFY(service.waitForReadyRead(5000));
        QElapsedTimer time;
        time.start();
        QCOMPARE(int(Turn::waitFor(10000, 1500)), int(Turn::Mine));
        QVERIFY(time.elapsed() >= 1500 && time.elapsed() < 4000);
        QVERIFY(service.waitForFinished(2000));
        Turn::give();
    }

    void logStaysSmall()
    {
        for (int i = 0; i < 12000; i++) LogFile::write("line " + QString::number(i) + QString(80, 'x'));
        QByteArray log = LogFile::read();
        QVERIFY(log.size() > 200 * 1024 && log.size() < 540 * 1024);
        QVERIFY(log.contains("line 11999x"));
        QVERIFY(!log.contains("line 10x"));
    }
};

// The background program, as far as turns() needs it
class PretendService : public QObject
{
    Q_OBJECT
public:
    PretendService(bool stuck) : mStuck(stuck)
    {
        connect(&mTurn, SIGNAL(taken()), this, SLOT(onTaken()));
        connect(&mTurn, SIGNAL(giveUp()), this, SLOT(onGiveUp()));
        mTurn.start();
    }
private slots:
    void onTaken()  { say("taken"); }
    void onGiveUp() { if (mStuck) sleep(60); say("closed"); }
private:
    void say(const char *what) { printf("%s\n", what); fflush(stdout); }
    TurnKeeper mTurn;
    bool mStuck;
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv); // there is no screen
    if (argc == 3 && qstrcmp(argv[1], "--log") == 0) { // see logPerBuild()
        LogFile::start(argv[2]);
        LogFile::write(QString("run of ") + argv[2]);
        return 0;
    }
    if (argc == 3 && qstrcmp(argv[1], "--service") == 0) { // see turns()
        PretendService service(qstrcmp(argv[2], "stuck") == 0);
        return app.exec();
    }
    Tests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tests.moc"
