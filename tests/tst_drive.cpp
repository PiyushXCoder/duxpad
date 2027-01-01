// The Google Drive backup against a pretend Google on this computer. Never touches the network,
// the real notes or the real keyring.
#include "../src/drive.h"
#include <QCryptographicHash>
#include <QDir>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QUrlQuery>

using namespace Qt::StringLiterals;

struct Item
{
    QString id, name, mime;
    QStringList parents;
    QJsonObject tags;
    QByteArray data;
    bool trashed = false;
};

class Google : public QTcpServer
{
    Q_OBJECT
public:
    QMap<QString, Item> items;
    QMap<QString, QPair<Item, QByteArray>> sessions; // uploads under way
    QStringList log;
    QString account = u"one"_s, refreshToken = u"refresh-1"_s, challenge;
    QString scope = u"https://www.googleapis.com/auth/drive.file"_s;
    int accessCount = 0, next = 0, pageSize = 1000;
    bool refuseRefresh = false;
    // What to answer next instead of the truth: status (0 hangs up), body, and only for paths containing `match`.
    struct Fault { int status; QByteArray body; QString match; bool after = false; int keep = -1; };
    QList<Fault> faults;

    QUrl base() const { return QUrl(u"http://127.0.0.1:%1"_s.arg(serverPort())); }
    Google()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = nextPendingConnection()) {
                auto buffer = std::make_shared<QByteArray>();
                connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
                connect(s, &QTcpSocket::readyRead, this, [this, s, buffer] {
                    *buffer += s->readAll();
                    take(s, *buffer);
                });
            }
        });
    }
    int count(const QString &what) const { return log.filter(what).size(); }
    QString path(const Item &i) const
    {
        return (i.parents.isEmpty() || !items.contains(i.parents.first()) ? QString() : path(items[i.parents.first()]) + u'/') + i.name;
    }
    QMap<QString, QByteArray> tree() const // path -> contents, files only
    {
        QMap<QString, QByteArray> out;
        for (const Item &i : items)
            if (!gone(i) && !i.mime.endsWith("folder"_L1))
                out[path(i)] += i.data; // += shows doubles
        return out;
    }
    bool gone(const Item &i) const { return i.trashed || (!i.parents.isEmpty() && (!items.contains(i.parents.first()) || gone(items[i.parents.first()]))); }
    Item *find(const QString &p)
    {
        for (Item &i : items)
            if (path(i) == p)
                return &i;
        return nullptr;
    }

private:
    static QByteArray md5(const QByteArray &d) { return QCryptographicHash::hash(d, QCryptographicHash::Md5).toHex(); }
    QJsonObject show(const Item &i) const
    {
        QJsonObject o{{"id", i.id}, {"name", i.name}, {"mimeType", i.mime}, {"parents", QJsonArray::fromStringList(i.parents)}, {"appProperties", i.tags}, {"trashed", gone(i)}, {"createdTime", "2027-01-01T10:00:00Z"}};
        if (!i.mime.endsWith("folder"_L1)) {
            o["md5Checksum"] = QString::fromLatin1(md5(i.data));
            o["size"] = QString::number(i.data.size());
        }
        return o;
    }
    static void reply(QTcpSocket *s, int status, const QByteArray &body, const QByteArray &headers = {})
    {
        s->write("HTTP/1.1 " + QByteArray::number(status) + " X\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n" + headers + "\r\n" + body);
    }
    static void reply(QTcpSocket *s, const QJsonObject &o, int status = 200) { reply(s, status, QJsonDocument(o).toJson()); }
    static int from(const QMap<QByteArray, QByteArray> &h) { return h["content-range"].mid(6).split('-').first().toInt(); }
    void take(QTcpSocket *s, QByteArray &buffer)
    {
        for (;;) {
            const int end = buffer.indexOf("\r\n\r\n");
            if (end < 0)
                return;
            QMap<QByteArray, QByteArray> h;
            const QList<QByteArray> lines = buffer.left(end).split('\n');
            for (const QByteArray &l : lines.mid(1))
                h[l.left(l.indexOf(':')).toLower()] = l.mid(l.indexOf(':') + 1).trimmed();
            const qint64 size = h["content-length"].toLongLong(), have = buffer.size() - end - 4;
            const QList<QByteArray> first = lines.first().split(' ');
            const QUrl url(QString::fromLatin1(first.value(1)));
            // Hang up in the middle of an upload, having kept some of it.
            if (!faults.isEmpty() && faults.first().keep >= 0 && url.path().contains(faults.first().match) && have >= faults.first().keep) {
                QByteArray &data = sessions[url.path().section(u'/', -1)].second;
                data = data.left(from(h)) + buffer.mid(end + 4, faults.takeFirst().keep);
                s->abort();
                return;
            }
            if (have < size)
                return;
            const QByteArray body = buffer.mid(end + 4, size);
            buffer.remove(0, end + 4 + size);
            log << QString::fromLatin1(first.value(0)) + u' ' + url.path();
            if (!faults.isEmpty() && faults.first().keep < 0 && url.path().contains(faults.first().match)) {
                const Fault f = faults.takeFirst();
                if (f.after) { // does the work, but the answer is lost
                    QTcpSocket nowhere;
                    answer(&nowhere, first.value(0), url, h, body);
                }
                if (!f.status) {
                    s->abort();
                    return;
                }
                reply(s, f.status, f.body);
                continue;
            }
            answer(s, first.value(0), url, h, body);
        }
    }
    void answer(QTcpSocket *s, const QByteArray &verb, const QUrl &url, QMap<QByteArray, QByteArray> h, const QByteArray &body)
    {
        const QString p = url.path(), id = p.section(u'/', -1);
        const auto q = [&url](const char *k) { return QUrlQuery(url).queryItemValue(QString::fromLatin1(k), QUrl::FullyDecoded); };
        if (p == "/token"_L1) {
            const QUrlQuery f(QString::fromLatin1(body));
            const auto v = [&f](const char *k) { return f.queryItemValue(QString::fromLatin1(k), QUrl::FullyDecoded); };
            if (v("client_secret").isEmpty())
                return reply(s, {{"error", "invalid_request"}, {"error_description", "client_secret is missing."}}, 400);
            QJsonObject o{{"access_token", u"access-%1"_s.arg(++accessCount)}, {"expires_in", 3600}, {"scope", scope}};
            if (v("grant_type") == "authorization_code"_L1) {
                const QByteArray sum = QCryptographicHash::hash(v("code_verifier").toLatin1(), QCryptographicHash::Sha256).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
                if (v("code") != "good/code"_L1 || QString::fromLatin1(sum) != challenge)
                    return reply(s, {{"error", "invalid_grant"}}, 400);
                o["refresh_token"] = refreshToken;
            } else if (refuseRefresh || v("refresh_token") != refreshToken) {
                return reply(s, {{"error", "invalid_grant"}}, 400);
            }
            return reply(s, o);
        }
        if (h["authorization"] != "Bearer access-" + QByteArray::number(accessCount))
            return reply(s, {{"error", QJsonObject{{"code", 401}}}}, 401);
        if (p == "/api/about"_L1)
            return reply(s, {{"user", QJsonObject{{"emailAddress", account + "@example.com"_L1}, {"permissionId", account}}}});
        if (p.startsWith("/session/"_L1)) {
            if (!sessions.contains(id))
                return reply(s, 404, "{}");
            auto &[item, data] = sessions[id];
            if (!body.isEmpty()) {
                log << u"from %1"_s.arg(from(h));
                data = data.left(from(h)) + body;
            }
            const qint64 total = h["content-range"].split('/').last().toLongLong();
            if (data.size() < total)
                return reply(s, 308, {}, data.isEmpty() ? QByteArray() : "Range: bytes=0-" + QByteArray::number(data.size() - 1) + "\r\n");
            item.data = data;
            items[item.id] = item;
            sessions.remove(id);
            return reply(s, show(items[id]));
        }
        const bool uploading = p.startsWith("/upload/"_L1);
        if (verb == "POST") {
            Item i;
            i.id = u"id%1"_s.arg(++next, 5, 10, QChar(u'0'));
            QJsonObject about;
            if (uploading && q("uploadType") == "multipart"_L1) {
                const QByteArray edge = "--" + h["content-type"].split('=').last();
                const int a = body.indexOf("\r\n\r\n") + 4, b = body.indexOf("\r\n" + edge, a), c = body.indexOf("\r\n\r\n", b) + 4;
                about = QJsonDocument::fromJson(body.mid(a, b - a)).object();
                i.data = body.mid(c, body.size() - c - 4 - edge.size());
            } else {
                about = QJsonDocument::fromJson(body).object();
            }
            i.name = about["name"].toString();
            i.mime = about["mimeType"].toString(u"file"_s);
            for (const QJsonValue &v : about["parents"].toArray())
                i.parents << v.toString();
            i.tags = about["appProperties"].toObject();
            for (const QString &parent : i.parents)
                if (!items.contains(parent))
                    return reply(s, 404, "{}");
            if (uploading && q("uploadType") == "resumable"_L1) {
                sessions[i.id] = {i, {}};
                return reply(s, 200, {}, "Location: " + base().toEncoded() + "/session/" + i.id.toLatin1() + "\r\n");
            }
            items[i.id] = i;
            return reply(s, show(i));
        }
        if (verb == "GET" && id == "files"_L1) {
            const QRegularExpression has(u"key='(\\w+)' and value='([^']*)'"_s);
            const auto m = has.match(q("q"));
            QJsonArray files;
            int skip = q("pageToken").toInt(), at = 0;
            QJsonObject o;
            for (const Item &i : items) {
                if (gone(i) || i.tags[m.captured(1)].toString() != m.captured(2) || (q("q").contains("mimeType="_L1) && !i.mime.endsWith("folder"_L1)))
                    continue;
                if (at++ < skip)
                    continue;
                if (files.size() == pageSize) {
                    o["nextPageToken"] = QString::number(skip + pageSize);
                    break;
                }
                files << show(i);
            }
            o["files"] = files;
            return reply(s, o);
        }
        if (!items.contains(id))
            return reply(s, 404, "{}");
        Item &i = items[id];
        if (verb == "GET")
            return reply(s, 200, i.data);
        if (!q("removeParents").isEmpty())
            i.parents.removeAll(q("removeParents"));
        if (!q("addParents").isEmpty())
            i.parents << q("addParents");
        if (uploading)
            i.data = body;
        reply(s, show(i));
    }
};

class TestDrive : public QObject
{
    Q_OBJECT
    std::unique_ptr<QTemporaryDir> dir;
    std::unique_ptr<Google> google;
    std::unique_ptr<Drive> drive;
    QNetworkAccessManager browser;
    QString machine = u"m1"_s, tool;
    int quiet = 30, retry = 40;

    QString data(const QString &p = {}) const { return dir->path() + "/"_L1 + machine + "/data"_L1 + (p.isEmpty() ? p : u'/' + p); }
    QString stateDir() const { return dir->path() + "/"_L1 + machine + "/state"_L1; }
    static void write(const QString &path, const QByteArray &text)
    {
        QDir().mkpath(QFileInfo(path).path());
        QSaveFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(text);
        QVERIFY(f.commit());
    }
    static QByteArray read(const QString &path)
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<missing>");
    }
    void note(const QString &name, const QByteArray &text) { write(data("notes/"_L1 + name), text); }
    void session(const QJsonObject &titles)
    {
        QJsonArray tabs{QJsonObject{{"path", "/elsewhere/private.md"}, {"title", "private.md"}}};
        for (auto i = titles.begin(); i != titles.end(); ++i)
            tabs << QJsonObject{{"path", data("notes/"_L1 + i.key())}, {"title", i.value()}, {"named", true}};
        write(stateDir() + "/session.json"_L1, QJsonDocument(QJsonObject{{"tabs", tabs}}).toJson());
    }
    void make(const QString &who = u"m1"_s)
    {
        drive.reset();
        machine = who;
        drive = std::make_unique<Drive>();
        Drive::Setup s;
        s.auth = QUrl(google->base().toString() + "/auth"_L1);
        s.token = QUrl(google->base().toString() + "/token"_L1);
        s.api = QUrl(google->base().toString() + "/api"_L1);
        s.upload = QUrl(google->base().toString() + "/upload"_L1);
        s.secretTool = tool;
        s.machine = who;
        s.computer = "Computer "_L1 + who;
        s.quietMs = s.firstMs = quiet;
        s.longestMs = 400;
        s.retryMs = retry;
        s.largeBytes = 1000;
        drive->setSetup(s);
        drive->start(data(), stateDir());
    }
    // Plays the user and the browser.
    QByteArray visit(const QUrl &page, const QList<QPair<QString, QString>> &with)
    {
        const QUrlQuery q(page);
        QUrl back(q.queryItemValue(u"redirect_uri"_s, QUrl::FullyDecoded));
        QUrlQuery answer;
        for (const auto &[k, v] : with)
            answer.addQueryItem(k, QString::fromLatin1(QUrl::toPercentEncoding(v)));
        back.setPath(u"/"_s);
        back.setQuery(answer);
        std::unique_ptr<QNetworkReply> r(browser.get(QNetworkRequest(back)));
        QSignalSpy done(r.get(), &QNetworkReply::finished);
        done.wait(3000);
        return QByteArray::number(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt());
    }
    void signIn()
    {
        QSignalSpy page(drive.get(), &Drive::openPage);
        drive->connectAccount();
        QCOMPARE(page.size(), 1);
        const QUrl url = page.first().first().toUrl();
        const QUrlQuery q(url);
        google->challenge = q.queryItemValue(u"code_challenge"_s);
        QCOMPARE(visit(url, {{"state", q.queryItemValue(u"state"_s)}, {"code", "good/code"}}), "200");
        QTRY_VERIFY(drive->state() != "signingIn"_L1);
    }
    bool settled()
    {
        return QTest::qWaitFor([this] { return drive->state() == "ready"_L1 && drive->lastBackup() > 0; }, 5000);
    }
    bool backUp()
    {
        drive->backUpNow();
        return QTest::qWaitFor([this] { return drive->state() == "ready"_L1; }, 5000);
    }

private slots:
    void init()
    {
        qputenv("DUXPAD_GOOGLE_CLIENT_ID", "test-client");
        qputenv("DUXPAD_GOOGLE_CLIENT_SECRET", "test-secret");
        dir = std::make_unique<QTemporaryDir>();
        google = std::make_unique<Google>();
        tool.clear();
        quiet = 30;
        retry = 40;
        machine = u"m1"_s;
        note(u"a.md"_s, "# A\n\nनमस्ते\n");
        note(u"b.md"_s, "b\n");
        note(u".hidden.md"_s, "no\n");
        write(data(u"assets/pic.png"_s), "PNG");
        session({{"a.md", "First"}, {"b.md", "Second"}});
        make();
    }
    void cleanup() { drive.reset(); }

    void builtWithoutClient()
    {
        qputenv("DUXPAD_GOOGLE_CLIENT_ID", "");
        QSignalSpy page(drive.get(), &Drive::openPage);
        QCOMPARE(drive->state(), "unavailable"_L1);
        drive->connectAccount();
        drive->backUpNow();
        QCOMPARE(page.size(), 0);
        QCOMPARE(google->log, QStringList());
    }
    void firstBackup()
    {
        QCOMPARE(drive->state(), "off"_L1);
        signIn();
        QVERIFY(settled());
        QCOMPARE(drive->account(), "one@example.com"_L1);
        const auto t = google->tree();
        QCOMPARE(t.keys(), QStringList({"Duxpad/Computer m1/assets/pic.png", "Duxpad/Computer m1/notes/a.md", "Duxpad/Computer m1/notes/b.md", "Duxpad/Computer m1/titles.json"}));
        QCOMPARE(t["Duxpad/Computer m1/notes/a.md"], "# A\n\nनमस्ते\n");
        QVERIFY(t["Duxpad/Computer m1/titles.json"].contains("First"));
        QVERIFY(!t["Duxpad/Computer m1/titles.json"].contains("private"));
        // The sign-in is only readable by this user, and is not in the state file.
        QCOMPARE(QFile::permissions(stateDir() + "/drive-token"_L1) & (QFile::ReadGroup | QFile::ReadOther | QFile::WriteGroup | QFile::WriteOther), QFile::Permissions());
        QVERIFY(!read(stateDir() + "/drive.json"_L1).contains("refresh-1"));
    }
    void onlyChangesAreSent()
    {
        signIn();
        QVERIFY(settled());
        google->log.clear();
        note(u"a.md"_s, "changed\n");
        drive->noteSaved();
        QTRY_COMPARE(google->tree()["Duxpad/Computer m1/notes/a.md"], "changed\n");
        QVERIFY(settled());
        QCOMPARE(google->log.size(), 1);
        // A file that was only touched is not sent, and after a restart nothing is asked at all.
        google->log.clear();
        note(u"b.md"_s, "b\n");
        drive->noteSaved();
        QTest::qWait(150);
        make();
        QTest::qWait(150);
        QCOMPARE(google->log, QStringList());
        QCOMPARE(drive->state(), "ready"_L1);
    }
    void waitsForAPause()
    {
        signIn();
        QVERIFY(settled());
        quiet = 200;
        make();
        QTest::qWait(300);
        google->log.clear();
        for (int i = 0; i < 12; ++i) { // saves closer together than the pause: only the long limit gets through
            note(u"a.md"_s, "typing " + QByteArray::number(i));
            drive->noteSaved();
            QTest::qWait(50);
        }
        QCOMPARE(google->count(u"PATCH /upload"_s), 1);
        QTRY_COMPARE(google->tree()["Duxpad/Computer m1/notes/a.md"], "typing 11");
        QCOMPARE(google->count(u"PATCH /upload"_s), 2);
    }
    void deletedAndBroughtBack()
    {
        signIn();
        QVERIFY(settled());
        QFile::remove(data(u"notes/b.md"_s));
        QVERIFY(backUp());
        QVERIFY(google->tree().contains("Duxpad/Computer m1/Deleted/b.md"));
        QVERIFY(!google->tree().contains("Duxpad/Computer m1/notes/b.md"));
        note(u"b.md"_s, "b again\n");
        QVERIFY(backUp());
        QCOMPARE(google->tree()["Duxpad/Computer m1/notes/b.md"], "b again\n");
        QVERIFY(!google->tree().contains("Duxpad/Computer m1/Deleted/b.md"));
    }
    void massLossIsNotDeletion()
    {
        for (int i = 0; i < 10; ++i)
            note(u"n%1.md"_s.arg(i), "n");
        signIn();
        QVERIFY(settled());
        const auto before = google->tree();
        QDir(data(u"notes"_s)).removeRecursively();
        QVERIFY(backUp());
        note(u"new.md"_s, "new");
        QVERIFY(backUp());
        auto after = google->tree();
        QCOMPARE(after.take("Duxpad/Computer m1/notes/new.md"), "new");
        QCOMPARE(after, before);
    }
    void removedInDrive()
    {
        signIn();
        QVERIFY(settled());
        google->find(u"Duxpad/Computer m1/notes/a.md"_s)->trashed = true;
        QVERIFY(backUp());
        QCOMPARE(google->tree()["Duxpad/Computer m1/notes/a.md"], "# A\n\nनमस्ते\n");
        // Also when it is only noticed while sending.
        google->find(u"Duxpad/Computer m1/notes/b.md"_s)->trashed = true;
        note(u"b.md"_s, "b2");
        drive->noteSaved();
        QTRY_COMPARE(google->tree()["Duxpad/Computer m1/notes/b.md"], "b2");
        QVERIFY(settled());
        // Everything deleted for good: all of it is sent again.
        google->items.clear();
        QVERIFY(backUp());
        QCOMPARE(google->tree().size(), 4);
    }
    void troubles_data()
    {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<bool>("told");
        QTest::newRow("hangs up") << 0 << QByteArray() << false;
        QTest::newRow("down") << 503 << QByteArray("oops") << false;
        QTest::newRow("too many") << 429 << QByteArray() << false;
        QTest::newRow("slow down") << 403 << QByteArray(R"({"error":{"errors":[{"reason":"userRateLimitExceeded"}]}})") << false;
        QTest::newRow("full") << 403 << QByteArray(R"({"error":{"errors":[{"reason":"storageQuotaExceeded"}]}})") << true;
        QTest::newRow("api off") << 403 << QByteArray(R"({"error":{"errors":[{"reason":"accessNotConfigured"}]}})") << true;
        QTest::newRow("strange") << 400 << QByteArray("{}") << true;
    }
    void troubles()
    {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        QFETCH(bool, told);
        signIn();
        QVERIFY(settled());
        QSignalSpy trouble(drive.get(), &Drive::trouble);
        note(u"a.md"_s, "later");
        // Qt itself tries again once when a connection it was reusing is closed.
        google->faults = {{status, body, u"/upload"_s}, {status, body, u"/upload"_s}, {status, body, u"/upload"_s}};
        drive->noteSaved();
        QTRY_COMPARE(drive->state(), "waiting"_L1);
        QVERIFY(!drive->message().isEmpty());
        QCOMPARE(trouble.size(), told ? 1 : 0);
        google->faults.clear();
        if (told) // waits an hour, unless asked
            drive->backUpNow();
        QTRY_COMPARE(google->tree()["Duxpad/Computer m1/notes/a.md"], "later");
        QTRY_COMPARE(drive->state(), "ready"_L1);
        QCOMPARE(drive->message(), QString());
    }
    void lostAnswerMakesNoDoubles()
    {
        signIn();
        QVERIFY(settled());
        note(u"c.md"_s, "c");
        google->faults = {{503, {}, u"/upload"_s, true}};
        drive->noteSaved();
        QTRY_COMPARE(drive->state(), "waiting"_L1);
        QTRY_COMPARE(drive->state(), "ready"_L1);
        QCOMPARE(google->tree()["Duxpad/Computer m1/notes/c.md"], "c");
    }
    void largeFilesResume()
    {
        retry = 500;
        make();
        signIn();
        QVERIFY(settled());
        QByteArray big;
        for (int i = 0; i < 60000; ++i)
            big += QByteArray::number(i);
        write(data(u"assets/big.png"_s), big);
        // Qt itself tries a few times when the connection is closed on it.
        const Google::Fault cut{0, {}, u"/session/"_s, false, 100000};
        google->faults = {cut, cut, cut, cut, cut, cut};
        drive->noteSaved();
        QTRY_COMPARE(drive->state(), "waiting"_L1);
        google->faults.clear();
        QTRY_COMPARE(google->tree()["Duxpad/Computer m1/assets/big.png"], big);
        QTRY_COMPARE(drive->state(), "ready"_L1);
        QCOMPARE(google->count(u"from "_s), 1);
        QCOMPARE(google->count(u"from 100000"_s), 1);
        QCOMPARE(google->count(u"POST /upload/files"_s), 5); // four small files and one session, not two
        google->log.clear();
        QVERIFY(backUp());
        QCOMPARE(google->count(u"upload"_s) + google->count(u"session"_s), 0);
    }
    void signInEnds()
    {
        signIn();
        QVERIFY(settled());
        QSignalSpy trouble(drive.get(), &Drive::trouble);
        google->refuseRefresh = true;
        ++google->accessCount; // the short-lived sign-in is refused too
        note(u"a.md"_s, "kept for later");
        drive->noteSaved();
        QTRY_COMPARE(drive->state(), "expired"_L1);
        QCOMPARE(trouble.size(), 1);
        QVERIFY(!QFile::exists(stateDir() + "/drive-token"_L1));
        make();
        QCOMPARE(drive->state(), "expired"_L1);
        google->refuseRefresh = false;
        signIn();
        QTRY_COMPARE(google->tree()["Duxpad/Computer m1/notes/a.md"], "kept for later");
        QCOMPARE(google->tree().size(), 4);
    }
    void accessIsRenewed()
    {
        signIn();
        QVERIFY(settled());
        ++google->accessCount;
        note(u"a.md"_s, "renewed");
        drive->noteSaved();
        QTRY_COMPARE(google->tree()["Duxpad/Computer m1/notes/a.md"], "renewed");
        QTRY_COMPARE(drive->state(), "ready"_L1);
    }
    void strangersCannotSignIn()
    {
        QSignalSpy page(drive.get(), &Drive::openPage);
        drive->connectAccount();
        const QUrl url = page.first().first().toUrl();
        const QString state = QUrlQuery(url).queryItemValue(u"state"_s);
        QVERIFY(QUrlQuery(url).queryItemValue(u"redirect_uri"_s, QUrl::FullyDecoded).startsWith("http://127.0.0.1:"_L1));
        QCOMPARE(visit(url, {{"state", "wrong"}, {"code", "good/code"}}), "404");
        QCOMPARE(visit(url, {{"code", "good/code"}}), "404");
        QCOMPARE(drive->state(), "signingIn"_L1);
        QCOMPARE(google->count(u"token"_s), 0);
        QCOMPARE(visit(url, {{"state", state}, {"error", "access_denied"}}), "200");
        QCOMPARE(drive->state(), "off"_L1);
        QCOMPARE(drive->message(), "Sign-in was cancelled"_L1);
        drive->connectAccount();
        drive->cancelConnect();
        QCOMPARE(drive->state(), "off"_L1);
    }
    void driveBoxLeftUnticked()
    {
        google->scope = u"openid"_s;
        signIn();
        QCOMPARE(drive->state(), "off"_L1);
        QVERIFY(drive->message().contains("not allowed"_L1));
    }
    void disconnectAndOtherAccount()
    {
        signIn();
        QVERIFY(settled());
        const auto before = google->tree();
        drive->disconnectAccount();
        QCOMPARE(drive->state(), "off"_L1);
        QVERIFY(!QFile::exists(stateDir() + "/drive-token"_L1));
        note(u"a.md"_s, "offline");
        drive->noteSaved();
        QTest::qWait(150);
        QCOMPARE(google->tree(), before);
        google->account = u"two"_s;
        google->items.clear(); // another account's Drive
        signIn();
        QVERIFY(settled());
        QCOMPARE(google->tree().size(), 4);
    }
    void keyring()
    {
        // A stand-in that keeps the secret in a file and fails while "locked" exists.
        const QString script = dir->path() + "/tool"_L1, box = dir->path() + "/box"_L1, locked = dir->path() + "/locked"_L1;
        write(script, "#!/bin/sh\n[ -e '" + locked.toUtf8() + "' ] && exit 1\ncase $1 in store) cat > '" + box.toUtf8() + "';; lookup) cat '" + box.toUtf8() + "';; clear) rm -f '" + box.toUtf8() + "';; esac\n");
        QFile::setPermissions(script, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        tool = script;
        make();
        signIn();
        QVERIFY(settled());
        QVERIFY(drive->inKeyring());
        QCOMPARE(read(box), "refresh-1");
        QVERIFY(!QFile::exists(stateDir() + "/drive-token"_L1));
        write(locked, "");
        note(u"a.md"_s, "unlocked");
        make();
        QTRY_COMPARE(drive->state(), "waiting"_L1);
        QFile::remove(locked);
        QTRY_COMPARE(google->tree()["Duxpad/Computer m1/notes/a.md"], "unlocked");
        QTRY_COMPARE(drive->state(), "ready"_L1);
        drive->disconnectAccount();
        QTRY_VERIFY(!QFile::exists(box));
    }
    void restoreOnAnotherComputer()
    {
        google->pageSize = 2; // lists come in parts
        signIn();
        QVERIFY(settled());
        const auto before = google->tree();
        make(u"m2"_s);
        note(u"a.md"_s, "mine\n"); // same name, other text
        signIn();
        QVERIFY(settled());
        drive->findBackups();
        QTRY_COMPARE(drive->computers().size(), 2);
        QCOMPARE(drive->computers().first().toMap()["name"].toString(), "Computer m1"_L1);
        QCOMPARE(drive->computers().first().toMap()["here"].toBool(), false);
        QSignalSpy restored(drive.get(), &Drive::restored), finished(drive.get(), &Drive::restoreFinished);
        drive->restore(u"m1"_s);
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first(), QVariantList({2, 1, 0}));
        QCOMPARE(read(data(u"notes/a.md"_s)), "mine\n");
        QCOMPARE(read(data(u"notes/b.md"_s)), "b\n");
        QCOMPARE(read(data(u"assets/pic.png"_s)), "PNG");
        const QVariantList notes = restored.first().first().toList();
        QCOMPARE(notes.size(), 2);
        QCOMPARE(notes[0].toMap()["title"].toString(), "First (restored)"_L1);
        QCOMPARE(read(notes[0].toMap()["path"].toString()), "# A\n\nनमस्ते\n");
        QCOMPARE(notes[1].toMap()["title"].toString(), "Second"_L1);
        QVERIFY(QDir(data()).entryList(QDir::Files | QDir::Hidden).isEmpty());
        // Again: nothing new. And the first computer's backup was not touched.
        QTRY_COMPARE(drive->state(), "ready"_L1);
        drive->restore(u"m1"_s);
        QTRY_COMPARE(finished.size(), 2);
        QCOMPARE(finished.last(), QVariantList({0, 0, 0}));
        QTRY_COMPARE(google->tree().size(), 4 + 4); // its own copy: a, a restored, b, pic
        for (auto i = before.begin(); i != before.end(); ++i)
            QCOMPARE(google->tree()[i.key()], i.value());
    }
    void restoreIsCareful()
    {
        signIn();
        QVERIFY(settled());
        google->find(u"Duxpad/Computer m1/notes/a.md"_s)->name = u"../../escape.md"_s;
        google->find(u"Duxpad/Computer m1/notes/b.md"_s)->name = u"sub/b.md"_s;
        google->find(u"Duxpad/Computer m1/assets/pic.png"_s)->name = u".bashrc"_s;
        make(u"m2"_s);
        QDir().mkpath(data(u"notes"_s));
        signIn();
        QTRY_COMPARE(drive->state(), "ready"_L1);
        QSignalSpy finished(drive.get(), &Drive::restoreFinished);
        drive->restore(u"m1"_s);
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first(), QVariantList({0, 0, 0}));
        drive->restore(u"x' or name contains '"_s);
        QCOMPARE(drive->state(), "ready"_L1);
        QCOMPARE(QDir(data(u"notes"_s)).entryList(QDir::Files | QDir::Hidden).size(), 0);
    }
    void restoreBreaksOff()
    {
        signIn();
        QVERIFY(settled());
        make(u"m2"_s);
        QDir().mkpath(data(u"notes"_s));
        signIn();
        QTRY_COMPARE(drive->state(), "ready"_L1);
        QSignalSpy finished(drive.get(), &Drive::restoreFinished);
        const QString b = google->find(u"Duxpad/Computer m1/notes/b.md"_s)->id;
        google->faults = {{503, {}, b}};
        drive->restore(u"m1"_s);
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().last().toInt(), -1);
        QVERIFY(QFile::exists(data(u"notes/a.md"_s)));
        QVERIFY(!QFile::exists(data(u"notes/b.md"_s)));
        QTRY_COMPARE(drive->state(), "ready"_L1);
        drive->restore(u"m1"_s);
        QTRY_COMPARE(finished.size(), 2);
        QCOMPARE(read(data(u"notes/b.md"_s)), "b\n");
    }
    void stopsWhenTold()
    {
        signIn();
        QVERIFY(settled());
        const int old = drive->start(data(), stateDir());
        const int ticket = drive->start(data(), stateDir());
        drive->stop(old); // a reloaded plugin's predecessor
        QVERIFY(drive->running());
        drive->backUpNow();
        drive->stop(ticket);
        QVERIFY(!drive->running());
        google->log.clear();
        drive->noteSaved();
        QTest::qWait(100);
        QCOMPARE(google->log, QStringList());
    }
};
QTEST_GUILESS_MAIN(TestDrive)
#include "tst_drive.moc"
