#include "drive.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QProcess>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSysInfo>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrlQuery>

// How Duxpad introduces itself to Google; not a user's login. Google wants these in the built app but not in
// public source code, so release builds get them from CMake. Without them, backup is not available.
#ifndef DUXPAD_GOOGLE_CLIENT_ID
#define DUXPAD_GOOGLE_CLIENT_ID ""
#define DUXPAD_GOOGLE_CLIENT_SECRET ""
#endif

using namespace Qt::StringLiterals;

namespace {
const QString Scope = u"https://www.googleapis.com/auth/drive.file"_s;
const QString FolderType = u"application/vnd.google-apps.folder"_s;
const QString TitlesKey = u"titles.json"_s;
const QString NotesPrefix = u"notes/"_s;

QString clientId() { return qEnvironmentVariable("DUXPAD_GOOGLE_CLIENT_ID", QStringLiteral(DUXPAD_GOOGLE_CLIENT_ID)); }
QString clientSecret()
{
    // A client given in the environment must not be paired with the built-in secret.
    return qEnvironmentVariableIsSet("DUXPAD_GOOGLE_CLIENT_ID") ? qEnvironmentVariable("DUXPAD_GOOGLE_CLIENT_SECRET") : QStringLiteral(DUXPAD_GOOGLE_CLIENT_SECRET);
}
QString randomText(int bytes)
{
    QByteArray b(bytes, Qt::Uninitialized);
    for (char &c : b)
        c = char(QRandomGenerator::system()->bounded(256));
    return QString::fromLatin1(b.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}
QByteArray md5Of(const QByteArray &data) { return QCryptographicHash::hash(data, QCryptographicHash::Md5).toHex(); }
QByteArray form(const QList<QPair<QString, QString>> &values)
{
    QByteArray out;
    for (const auto &[key, value] : values)
        out += (out.isEmpty() ? "" : "&") + QUrl::toPercentEncoding(key) + '=' + QUrl::toPercentEncoding(value);
    return out;
}
QUrl withQuery(QUrl url, const QList<QPair<QString, QString>> &values)
{
    url.setQuery(QString::fromLatin1(form(values)), QUrl::StrictMode);
    return url;
}
QJsonObject object(const QByteArray &data) { return QJsonDocument::fromJson(data).object(); }
QByteArray bytes(const QJsonObject &o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }
QByteArray typeOf(const QString &name)
{
    const QString s = name.section(u'.', -1).toLower();
    if (s == "md"_L1)
        return "text/markdown";
    if (s == "json"_L1)
        return "application/json";
    if (s == "jpg"_L1 || s == "jpeg"_L1)
        return "image/jpeg";
    if (s == "svg"_L1)
        return "image/svg+xml";
    for (const char *known : {"png", "gif", "webp", "bmp"})
        if (s == QLatin1String(known))
            return QByteArray("image/") + known;
    return "application/octet-stream";
}
// Names come back from Drive, where anyone with access to the folder can change them.
bool safeName(const QString &name)
{
    return !name.isEmpty() && !name.startsWith(u'.') && !name.contains(u'/') && !name.contains(QChar(0)) && name.toUtf8().size() <= 255;
}
QString roleFolder(const QString &key) { return key.contains(u'/') ? key.section(u'/', 0, 0) : u"computer"_s; }
}

Drive::Drive(QObject *parent) : QObject(parent)
{
    for (QTimer *t : {&m_quiet, &m_longest, &m_retry, &m_signInTimer})
        t->setSingleShot(true);
    connect(&m_quiet, &QTimer::timeout, this, &Drive::run);
    connect(&m_longest, &QTimer::timeout, this, &Drive::run);
    connect(&m_scan, &QTimer::timeout, this, &Drive::run);
    connect(&m_retry, &QTimer::timeout, this, &Drive::run);
    connect(&m_signInTimer, &QTimer::timeout, this, [this] { signInFailed(u"Nobody signed in, so Duxpad stopped waiting"_s); });
}
Drive::~Drive()
{
    ++m_epoch;
}

QString Drive::state() const
{
    if (clientId().isEmpty())
        return u"unavailable"_s;
    if (m_signingIn)
        return u"signingIn"_s;
    if (m_expired)
        return u"expired"_s;
    if (m_tokenPlace.isEmpty() && m_refreshToken.isEmpty())
        return u"off"_s;
    if (m_restoring || !m_restoreWanted.isEmpty())
        return u"restoring"_s;
    if (m_retry.isActive())
        return u"waiting"_s;
    return m_busy ? u"working"_s : u"ready"_s;
}

int Drive::start(const QString &dataDir, const QString &stateDir)
{
    cancelAll();
    m_dataDir = dataDir;
    m_stateDir = stateDir;
    m_machine = m_setup.machine;
    if (m_machine.isEmpty()) {
        const QByteArray seed = QSysInfo::machineUniqueId() + '\n' + QDir::homePath().toUtf8();
        m_machine = QString::fromLatin1(QCryptographicHash::hash("duxpad\n" + seed, QCryptographicHash::Sha256).toHex().left(20));
    }
    m_computer = m_setup.computer.isEmpty() ? QSysInfo::machineHostName() : m_setup.computer;
    if (m_computer.isEmpty())
        m_computer = u"My computer"_s;
    if (!m_net) {
        m_net = new QNetworkAccessManager(this);
        m_net->setRedirectPolicy(QNetworkRequest::ManualRedirectPolicy); // the sign-in must not follow one
    }
    m_running = true;
    m_refreshToken.clear();
    m_accessToken.clear();
    readState();
    if (!m_tokenPlace.isEmpty() && !clientId().isEmpty())
        loadToken();
    emit changed();
    return ++m_ticket;
}
void Drive::stop(int ticket)
{
    if (ticket != m_ticket)
        return;
    writeState();
    cancelAll();
    m_running = false;
    emit changed();
}
// Drops everything under way. Nothing local is half written: files are only swapped in whole.
void Drive::cancelAll()
{
    ++m_epoch;
    const auto replies = std::exchange(m_replies, {});
    for (const auto &r : replies)
        if (r)
            r->abort();
    for (QTimer *t : {&m_quiet, &m_longest, &m_retry, &m_signInTimer, &m_scan})
        t->stop();
    if (m_server)
        m_server->deleteLater();
    m_server = nullptr;
    m_signingIn = m_busy = m_again = m_restoring = m_check = false;
    m_restoreWanted.clear();
    m_restore.reset();
    m_tasks.clear();
    m_listed.invalidate();
}

// ---- what is remembered between sessions; never the sign-in itself

void Drive::readState()
{
    m_files.clear();
    m_folders.clear();
    m_remote.clear();
    m_resume.clear();
    QFile f(m_stateDir + "/drive.json"_L1);
    const QJsonObject o = f.open(QIODevice::ReadOnly) ? object(f.readAll()) : QJsonObject();
    m_tokenPlace = o["token"_L1].toString();
    m_expired = o["expired"_L1].toBool();
    m_account = o["account"_L1].toString();
    m_accountId = o["accountId"_L1].toString();
    m_lastBackup = o["lastBackup"_L1].toDouble();
    if (o["machine"_L1].toString() != m_machine)
        return; // copied from another computer, whose backup is not ours to change
    const QJsonObject folders = o["folders"_L1].toObject(), files = o["files"_L1].toObject();
    for (auto i = folders.begin(); i != folders.end(); ++i)
        m_folders[i.key()] = i->toString();
    for (auto i = files.begin(); i != files.end(); ++i) {
        const QJsonObject e = i->toObject();
        m_files[i.key()] = {e["id"_L1].toString(), e["md5"_L1].toString().toLatin1(), qint64(e["size"_L1].toDouble(-1)), qint64(e["mtime"_L1].toDouble(-1)), e["buried"_L1].toBool()};
    }
}
void Drive::writeState()
{
    if (m_stateDir.isEmpty())
        return;
    QJsonObject folders, files;
    for (auto i = m_folders.begin(); i != m_folders.end(); ++i)
        folders[i.key()] = i.value();
    for (auto i = m_files.begin(); i != m_files.end(); ++i) {
        QJsonObject e{{"id", i->id}, {"md5", QString::fromLatin1(i->md5)}, {"size", double(i->size)}, {"mtime", double(i->mtime)}};
        if (i->buried)
            e["buried"_L1] = true;
        files[i.key()] = e;
    }
    QDir().mkpath(m_stateDir);
    QSaveFile f(m_stateDir + "/drive.json"_L1);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(QJsonObject{{"version", 1}, {"machine", m_machine}, {"token", m_tokenPlace}, {"expired", m_expired}, {"account", m_account},
            {"accountId", m_accountId}, {"lastBackup", m_lastBackup}, {"folders", folders}, {"files", files}}).toJson());
        f.commit();
    }
}

// ---- keeping the sign-in

void Drive::secretTool(const QStringList &args, const QByteArray &input, const std::function<void(bool, QByteArray)> &done)
{
    if (m_setup.secretTool.isEmpty())
        return done(false, {});
    auto *p = new QProcess(this);
    const int epoch = m_epoch;
    auto finish = [this, p, done, epoch](bool ok) {
        p->disconnect(this);
        const QByteArray out = p->readAllStandardOutput();
        p->deleteLater();
        if (epoch == m_epoch)
            done(ok, out);
    };
    connect(p, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            finish(false);
    });
    connect(p, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus how) { finish(how == QProcess::NormalExit && code == 0); });
    QTimer::singleShot(60 * 1000, p, [p] { p->kill(); }); // the keyring may be asking for its password
    p->start(m_setup.secretTool, args);
    p->write(input);
    p->closeWriteChannel();
}
void Drive::keepToken(const std::function<void()> &then)
{
    const QString file = m_stateDir + "/drive-token"_L1;
    secretTool({u"store"_s, u"--label=Duxpad: Google Drive"_s, u"service"_s, u"duxpad"_s, u"kind"_s, u"google-drive"_s}, m_refreshToken.toUtf8(), [this, file, then](bool ok, const QByteArray &) {
        m_tokenPlace = u"keyring"_s;
        if (ok) {
            QFile::remove(file);
        } else {
            m_tokenPlace = u"file"_s;
            QDir().mkpath(m_stateDir);
            QSaveFile f(file);
            if (!f.open(QIODevice::WriteOnly) || !f.setPermissions(QFile::ReadOwner | QFile::WriteOwner) || f.write(m_refreshToken.toUtf8()) < 0 || !f.commit()) {
                m_tokenPlace.clear();
                m_refreshToken.clear();
                return signInFailed(u"The sign-in could not be saved on this computer"_s);
            }
        }
        then();
    });
}
void Drive::loadToken()
{
    if (m_expired)
        return;
    const auto ready = [this](const QByteArray &token) {
        m_refreshToken = QString::fromUtf8(token).trimmed();
        m_scan.start(m_setup.scanMs);
        m_quiet.start(m_setup.firstMs);
        emit changed();
    };
    if (m_tokenPlace == "file"_L1) {
        QFile f(m_stateDir + "/drive-token"_L1);
        const QByteArray token = f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        if (token.isEmpty())
            return expire(u"The Google sign-in is missing. Connect again to go on backing up."_s);
        return ready(token);
    }
    secretTool({u"lookup"_s, u"service"_s, u"duxpad"_s, u"kind"_s, u"google-drive"_s}, {}, [this, ready](bool ok, const QByteArray &out) {
        if (ok && !out.trimmed().isEmpty()) {
            m_tries = 0;
            m_message.clear();
            return ready(out);
        }
        // Early in a session the keyring may not be there yet, or still locked.
        wait(u"keyring"_s, u"The Google sign-in can't be read from the keyring. Is it locked?"_s, m_tries >= 3);
    });
}
void Drive::forgetToken()
{
    m_refreshToken.clear();
    m_accessToken.clear();
    QFile::remove(m_stateDir + "/drive-token"_L1);
    if (m_tokenPlace == "keyring"_L1)
        secretTool({u"clear"_s, u"service"_s, u"duxpad"_s, u"kind"_s, u"google-drive"_s}, {}, [](bool, const QByteArray &) {});
}
void Drive::expire(const QString &message)
{
    cancelAll();
    forgetToken();
    m_expired = true;
    m_message = message;
    writeState();
    emit changed();
    emit trouble(message);
}

// ---- signing in: the browser goes to Google, and Google sends it back to a port on this computer

void Drive::connectAccount()
{
    if (!m_running || m_signingIn || clientId().isEmpty())
        return;
    m_server = new QTcpServer(this);
    if (!m_server->listen(QHostAddress::LocalHost)) {
        m_server->deleteLater();
        return signInFailed(u"Duxpad could not wait for the sign-in"_s);
    }
    connect(m_server, &QTcpServer::newConnection, this, &Drive::serve);
    m_signingIn = true;
    m_message.clear();
    m_signInState = randomText(24);
    m_verifier = randomText(48);
    m_returnTo = u"http://127.0.0.1:%1"_s.arg(m_server->serverPort());
    const QByteArray challenge = QCryptographicHash::hash(m_verifier.toLatin1(), QCryptographicHash::Sha256).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    m_signInTimer.start(m_setup.signInMs);
    emit changed();
    emit openPage(withQuery(m_setup.auth, {{"client_id", clientId()}, {"redirect_uri", m_returnTo}, {"response_type", "code"}, {"scope", Scope}, {"state", m_signInState},
        {"code_challenge", QString::fromLatin1(challenge)}, {"code_challenge_method", "S256"}, {"access_type", "offline"}, {"prompt", "consent"}}));
}
void Drive::cancelConnect()
{
    if (m_signingIn && !m_signInState.isEmpty()) // once Google has answered, it is a matter of seconds
        signInFailed({});
}
void Drive::signInFailed(const QString &message)
{
    m_signInTimer.stop();
    if (m_server)
        m_server->deleteLater();
    m_server = nullptr;
    m_signInState.clear();
    m_signingIn = false;
    m_message = message;
    emit changed();
}
void Drive::serve()
{
    while (QTcpSocket *s = m_server ? m_server->nextPendingConnection() : nullptr) {
        s->setParent(this); // outlives the server, so that the page still gets its answer
        connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
        QTimer::singleShot(10 * 1000, s, [s] { s->abort(); });
        connect(s, &QTcpSocket::readyRead, this, [this, s] {
            if (!s->canReadLine()) {
                if (s->bytesAvailable() > 8192)
                    s->abort();
                return;
            }
            s->disconnect(this);
            const QList<QByteArray> line = s->readLine(8192).split(' ');
            const QUrlQuery q(QUrl(QString::fromLatin1(line.value(1))));
            const auto value = [&q](const QString &key) { return q.queryItemValue(key, QUrl::FullyDecoded); };
            const bool ours = line.value(0) == "GET" && !m_signInState.isEmpty() && value(u"state"_s) == m_signInState;
            const QString code = ours ? value(u"code"_s) : QString();
            const QByteArray text = !ours ? "This page isn't part of a Duxpad sign-in." : code.isEmpty() ? "Duxpad was not connected. You can close this page." : "Duxpad has what it needs. You can close this page and go back to its settings.";
            const QByteArray page = "<!DOCTYPE html><meta charset=utf-8><meta name=color-scheme content='light dark'><title>Duxpad</title>"
                                    "<body style='font:1.2rem system-ui;text-align:center;margin-top:20vh'><p>" + text;
            s->write((ours ? "HTTP/1.1 200 OK" : "HTTP/1.1 404 Not Found") + QByteArray("\r\nContent-Type: text/html; charset=utf-8\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\nContent-Length: ") + QByteArray::number(page.size()) + "\r\n\r\n" + page);
            s->disconnectFromHost();
            if (!ours)
                return;
            m_signInState.clear(); // works once
            if (m_server)
                m_server->close();
            if (code.isEmpty())
                signInFailed(value(u"error"_s) == "access_denied"_L1 ? u"Sign-in was cancelled"_s : u"Google refused the sign-in: "_s + value(u"error"_s).left(100));
            else
                exchange(code);
        });
    }
}
void Drive::exchange(const QString &code)
{
    Call c{.verb = "POST", .url = m_setup.token, .type = "application/x-www-form-urlencoded", .signedIn = false};
    c.body = form({{"grant_type", "authorization_code"}, {"code", code}, {"redirect_uri", m_returnTo}, {"code_verifier", m_verifier}, {"client_id", clientId()}, {"client_secret", clientSecret()}});
    transmit(c, [this](const Answer &a) {
        if (!m_signingIn)
            return; // cancelled meanwhile
        const QJsonObject o = object(a.body);
        if (a.status != 200)
            return signInFailed(a.status ? u"Google refused the sign-in: "_s + o["error_description"_L1].toString(o["error"_L1].toString()).left(200) : u"Google can't be reached. Check the connection and try again."_s);
        if (!o["scope"_L1].toString().split(u' ').contains(Scope))
            return signInFailed(u"Duxpad was not allowed to use Drive. Try again, and leave the box for Drive ticked."_s);
        const QString refresh = o["refresh_token"_L1].toString();
        if (refresh.isEmpty())
            return signInFailed(u"Google did not give Duxpad a lasting sign-in. Try again."_s);
        m_refreshToken = refresh;
        m_accessToken = o["access_token"_L1].toString();
        m_accessUntil = QDateTime::currentDateTimeUtc().addSecs(o["expires_in"_L1].toInt(3600) - 60);
        keepToken([this] { learnAccount(); });
    }, true);
}
void Drive::learnAccount()
{
    Call c;
    c.url = withQuery(QUrl(m_setup.api.toString() + "/about"_L1), {{"fields", "user(emailAddress,permissionId)"}});
    transmit(c, [this](const Answer &a) {
        // The sign-in itself worked; if this didn't, the first backup will say why.
        const QJsonObject user = object(a.body)["user"_L1].toObject();
        const QString id = user["permissionId"_L1].toString();
        if (id.isEmpty() || id != m_accountId) {
            m_files.clear();
            m_folders.clear();
            m_lastBackup = 0;
        }
        m_accountId = id;
        m_account = user["emailAddress"_L1].toString();
        m_resume.clear();
        m_computers.clear();
        m_expired = false;
        m_told.clear();
        m_tries = 0;
        m_listed.invalidate();
        signInFailed({}); // that is: signing in is over, with nothing to say
        writeState();
        m_scan.start(m_setup.scanMs);
        run();
    }, true);
}
void Drive::disconnectAccount()
{
    cancelAll();
    forgetToken();
    m_tokenPlace.clear();
    m_account.clear();
    m_accountId.clear();
    m_message.clear();
    m_expired = false;
    m_lastBackup = 0;
    m_files.clear();
    m_folders.clear();
    m_remote.clear();
    m_resume.clear();
    m_computers.clear();
    writeState();
    emit changed();
}

// ---- talking to Google

void Drive::withToken(const std::function<void()> &then)
{
    if (!m_accessToken.isEmpty() && QDateTime::currentDateTimeUtc() < m_accessUntil)
        return then();
    Call c{.verb = "POST", .url = m_setup.token, .type = "application/x-www-form-urlencoded", .signedIn = false};
    c.body = form({{"grant_type", "refresh_token"}, {"refresh_token", m_refreshToken}, {"client_id", clientId()}, {"client_secret", clientSecret()}});
    transmit(c, [this, then](const Answer &a) {
        const QJsonObject o = object(a.body);
        if (a.status == 400 && o["error"_L1].toString() == "invalid_grant"_L1)
            return expire(u"The Google sign-in has ended. Connect again to go on backing up."_s);
        if (!good(a))
            return;
        m_accessToken = o["access_token"_L1].toString();
        m_accessUntil = QDateTime::currentDateTimeUtc().addSecs(o["expires_in"_L1].toInt(3600) - 60);
        then();
    }, true);
}
void Drive::send(const Call &call, const Done &done, bool second)
{
    withToken([this, call, done, second] { transmit(call, done, second); });
}
void Drive::transmit(const Call &call, const Done &done, bool second)
{
    QNetworkRequest r(call.url);
    r.setTransferTimeout(60 * 1000);
    r.setHeader(QNetworkRequest::UserAgentHeader, "Duxpad");
    if (call.signedIn)
        r.setRawHeader("Authorization", "Bearer " + m_accessToken.toUtf8());
    if (!call.type.isEmpty())
        r.setHeader(QNetworkRequest::ContentTypeHeader, call.type);
    for (const auto &[name, value] : call.headers)
        r.setRawHeader(name, value);

    QNetworkReply *reply;
    if (!call.file.isEmpty()) {
        auto *f = new QFile(call.file);
        if (!f->open(QIODevice::ReadOnly) || !f->seek(call.offset)) {
            delete f;
            return done({});
        }
        reply = m_net->sendCustomRequest(r, call.verb, f);
        f->setParent(reply);
    } else {
        reply = m_net->sendCustomRequest(r, call.verb, call.body);
    }
    m_replies.removeIf([](const auto &p) { return !p; });
    m_replies << reply;

    std::shared_ptr<QSaveFile> sink;
    auto sum = std::make_shared<QCryptographicHash>(QCryptographicHash::Md5);
    const auto statusOf = [reply] { return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(); };
    auto bad = std::make_shared<bool>(false);
    if (!call.sink.isEmpty()) {
        sink = std::make_shared<QSaveFile>(call.sink);
        *bad = !sink->open(QIODevice::WriteOnly);
        const auto drain = [reply, sink, sum, statusOf, bad] {
            if (statusOf() != 200)
                return;
            const QByteArray part = reply->readAll();
            sum->addData(part);
            *bad = *bad || sink->write(part) != part.size();
        };
        connect(reply, &QNetworkReply::readyRead, this, drain);
        connect(reply, &QNetworkReply::finished, this, drain);
    }
    connect(reply, &QNetworkReply::finished, this, [this, reply, call, done, second, sink, sum, statusOf, bad, epoch = m_epoch] {
        reply->deleteLater();
        if (epoch != m_epoch)
            return;
        Answer a;
        a.status = statusOf();
        // An answer that broke off half way is no answer.
        if (a.status >= 200 && a.status < 300 && reply->error() != QNetworkReply::NoError)
            a.status = 0;
        a.body = reply->readAll();
        a.location = reply->rawHeader("Location");
        a.range = reply->rawHeader("Range");
        a.retryAfter = reply->rawHeader("Retry-After").toInt();
        if (a.status == 401 && call.signedIn && !second) {
            m_accessToken.clear();
            return send(call, done, true);
        }
        if (sink && a.status == 200) {
            a.md5 = sum->result().toHex();
            a.sinkFailed = *bad || !sink->commit();
        }
        done(a);
    });
}
bool Drive::good(const Answer &a)
{
    if (a.status >= 200 && a.status < 300)
        return true;
    const QJsonObject error = object(a.body)["error"_L1].toObject();
    const QString reason = error["errors"_L1].toArray().first().toObject()["reason"_L1].toString();
    const int after = qBound(0, a.retryAfter, 24 * 3600) * 1000;
    if (a.status == 0)
        wait(u"offline"_s, u"Google Drive can't be reached. Duxpad will keep trying."_s, false);
    else if (a.status == 429 || a.status >= 500 || reason.endsWith("ateLimitExceeded"_L1))
        wait(u"busy"_s, u"Google Drive is busy. Duxpad will keep trying."_s, false, after);
    else if (reason == "storageQuotaExceeded"_L1)
        wait(u"full"_s, u"Your Google Drive is full, so notes are not being backed up."_s, true, m_setup.scanMs);
    else if (reason == "accessNotConfigured"_L1)
        wait(u"setup"_s, u"The Google Drive API is not turned on for Duxpad's Google project."_s, true, m_setup.scanMs);
    else if (a.status == 401 || reason == "insufficientPermissions"_L1)
        expire(u"Duxpad no longer has access to Google Drive. Connect again to go on backing up."_s);
    else
        wait(u"other"_s, u"Google Drive answered with an error (%1). %2"_s.arg(a.status).arg(error["message"_L1].toString().left(200)).trimmed(), true, m_setup.scanMs);
    return false;
}
void Drive::wait(const QString &kind, const QString &message, bool tell, int afterMs)
{
    const bool wasRestoring = m_restoring;
    if (wasRestoring)
        emit restoreFinished(m_restore ? m_restore->done.size() : 0, m_restore ? m_restore->images : 0, -1);
    m_restoring = m_busy = m_check = false;
    m_restoreWanted.clear();
    m_restore.reset();
    m_tasks.clear();
    m_listed.invalidate(); // something may have arrived without us hearing about it
    m_message = message;
    m_tries = qMin(m_tries + 1, 12);
    m_retry.start(qMax(afterMs, int(qMin<qint64>(qint64(m_setup.retryMs) << (m_tries - 1), m_setup.scanMs))));
    writeState();
    emit changed();
    if (tell && m_told != kind) {
        m_told = kind;
        emit trouble(message);
    }
}

// ---- backing up

void Drive::noteSaved()
{
    if (!m_running || m_refreshToken.isEmpty())
        return;
    m_quiet.start(m_setup.quietMs);
    if (!m_longest.isActive())
        m_longest.start(m_setup.longestMs);
}
void Drive::backUpNow()
{
    if (!m_running || m_expired || m_tokenPlace.isEmpty() || clientId().isEmpty())
        return;
    m_retry.stop();
    if (m_busy) {
        m_again = true;
        return;
    }
    m_listed.invalidate(); // also check that Drive still has everything
    m_check = true;
    run();
}
void Drive::run()
{
    if (!m_running || m_expired || m_signingIn || m_tokenPlace.isEmpty() || m_retry.isActive())
        return;
    if (m_refreshToken.isEmpty())
        return loadToken();
    if (m_busy) {
        m_again = true;
        return;
    }
    m_quiet.stop();
    m_longest.stop();
    m_busy = true;
    m_relisted = false;
    m_skipped = 0;
    plan();
}
QString Drive::pathOf(const QString &key) const { return m_dataDir + u'/' + key; }
// Titles live only in the session file, next to things that are not ours to copy.
QByteArray Drive::titles() const
{
    QFile f(m_stateDir + "/session.json"_L1);
    const QJsonValue tabs = f.open(QIODevice::ReadOnly) ? object(f.readAll())["tabs"_L1] : QJsonValue();
    if (!tabs.isArray())
        return {};
    QJsonObject out;
    for (const QJsonValue &v : tabs.toArray()) {
        const QFileInfo path(v["path"_L1].toString());
        if (path.absolutePath() == m_dataDir + "/notes"_L1)
            out[path.fileName()] = QJsonObject{{"title", v["title"_L1].toString()}, {"named", v["named"_L1].toBool()}};
    }
    return bytes(out);
}
// Works out what has to be sent. Only looks at sizes and dates; contents are read one file at a time, later.
void Drive::plan()
{
    m_tasks.clear();
    const QDir notes(m_dataDir + "/notes"_L1);
    if (!notes.exists()) // no notes yet, or a disk that isn't mounted: nothing was deleted
        return endRun();
    QStringList wanted, late;
    for (const QString &folder : {u"notes"_s, u"assets"_s})
        for (const QFileInfo &f : QDir(m_dataDir + u'/' + folder).entryInfoList(QDir::Files, QDir::Name)) {
            if (!safeName(f.fileName()) || (folder == "notes"_L1 && f.suffix() != "md"_L1))
                continue;
            const QString key = folder + u'/' + f.fileName();
            const Entry e = m_files.value(key);
            if (e.id.isEmpty() || e.buried || e.size != f.size() || e.mtime != f.lastModified().toMSecsSinceEpoch())
                (folder == "notes"_L1 ? wanted : late) << key;
        }
    QStringList gone;
    int known = 0;
    for (auto i = m_files.begin(); i != m_files.end(); ++i)
        if (i.key().startsWith(NotesPrefix) && !i->buried) {
            ++known;
            if (!QFileInfo::exists(pathOf(i.key())))
                gone << u'-' + i.key();
        }
    // Most notes vanishing at once looks like an accident. Leave them where Restore finds them.
    if (gone.size() > 5 && gone.size() * 2 > known)
        gone.clear();
    const QByteArray names = titles();
    if (!names.isEmpty() && m_files.value(TitlesKey).md5 != md5Of(names))
        wanted << TitlesKey;
    m_tasks = wanted + gone + late;
    emit changed();
    const bool stale = !m_listed.isValid() || m_listed.hasExpired(m_setup.scanMs);
    // With nothing to send there is no reason to ask Drive anything, unless the user did ask.
    if (m_tasks.isEmpty() && !(stale && m_check))
        return finishRun();
    if (!stale)
        return nextTask();
    list(m_machine, [this](const Listing &l) {
        reconcile(l);
        m_listed.start();
        plan();
    });
}
// Drive's own list wins over what we remember: files may have been removed there, or a past upload
// may have arrived although we never heard back.
void Drive::reconcile(const Listing &l)
{
    m_folders = l.folders;
    m_remote.clear();
    QHash<QString, bool> there;
    for (const Remote &r : l.files) {
        const bool buried = r.role == "deleted"_L1;
        const QString key = r.role == "computer"_L1 ? r.name : (buried ? u"notes"_s : r.role) + u'/' + r.name;
        if (!m_remote.contains(key) || (m_remote[key].buried && !buried))
            m_remote[key] = {r.id, r.md5, r.size, -1, buried};
    }
    for (auto i = m_files.begin(); i != m_files.end();) {
        const auto r = m_remote.constFind(i.key());
        if (r == m_remote.constEnd()) {
            i = m_files.erase(i);
            continue;
        }
        if (r->id != i->id || r->buried != i->buried || (!i->md5.isEmpty() && r->md5 != i->md5)) {
            *i = *r;
            i->size = -1; // look at the file again
        }
        ++i;
    }
}
void Drive::nextTask()
{
    emit changed();
    if (m_tasks.isEmpty())
        return finishRun();
    const QString task = m_tasks.first();
    if (task.startsWith(u'-'))
        bury(task.mid(1));
    else
        upload(task);
}
void Drive::finishRun()
{
    m_tries = 0;
    m_told.clear();
    m_message = m_skipped ? u"%1 files could not be read, so they were not backed up."_s.arg(m_skipped) : QString();
    m_lastBackup = double(QDateTime::currentMSecsSinceEpoch());
    writeState();
    endRun();
}
void Drive::endRun()
{
    m_busy = m_check = false;
    m_tasks.clear();
    if (!m_restoreWanted.isEmpty()) {
        const QString who = std::exchange(m_restoreWanted, {});
        emit changed();
        return restore(who);
    }
    if (std::exchange(m_again, false))
        m_quiet.start(qMin(m_setup.quietMs, 2000));
    emit changed();
}
QUrl Drive::fileUrl(const QUrl &base, const QString &id, const QList<QPair<QString, QString>> &query) const
{
    return withQuery(QUrl(base.toString() + "/files"_L1 + (id.isEmpty() ? QString() : u'/' + QString::fromLatin1(QUrl::toPercentEncoding(id)))), query);
}

void Drive::upload(const QString &key)
{
    folder(roleFolder(key), [this, key](const QString &parent) {
        Entry e = m_files.value(key, m_remote.value(key));
        QByteArray data;
        qint64 size = 0, mtime = 0;
        bool large = false;
        if (key == TitlesKey) {
            data = titles();
            if (data.isEmpty()) {
                m_tasks.removeFirst();
                return nextTask();
            }
        } else {
            const QFileInfo info(pathOf(key));
            size = info.size();
            mtime = info.lastModified().toMSecsSinceEpoch();
            large = size > m_setup.largeBytes;
            QFile f(info.filePath());
            if (!info.exists() || !f.open(QIODevice::ReadOnly)) {
                if (info.exists())
                    ++m_skipped;
                m_tasks.removeFirst(); // if it is gone, the next run deals with that
                return nextTask();
            }
            if (!large)
                data = f.readAll();
        }
        const auto go = [this, key, data, size, mtime, large](Entry e) {
            // Images are named after their contents, so one that is there already is the same one.
            const bool same = large ? !e.id.isEmpty() && e.size == size && !key.startsWith(NotesPrefix) : !e.id.isEmpty() && e.md5 == md5Of(data);
            e.size = size;
            e.mtime = mtime;
            if (same) {
                m_files[key] = e;
                m_tasks.removeFirst();
                return nextTask();
            }
            if (large)
                uploadLarge(key, e.id, e);
            else
                uploadBytes(key, e.id, data, e);
        };
        if (e.id.isEmpty() || !e.buried)
            return go(e);
        // It was deleted here and has come back.
        Call c{.verb = "PATCH", .body = "{}", .type = "application/json"};
        c.url = fileUrl(m_setup.api, e.id, {{"addParents", parent}, {"removeParents", m_folders.value(u"deleted"_s)}, {"fields", "id"}});
        send(c, [this, key, e, go](const Answer &a) mutable {
            if (a.status == 404) {
                e = {};
            } else if (!good(a)) {
                return;
            }
            e.buried = false;
            go(e);
        });
    });
}
void Drive::uploadBytes(const QString &key, const QString &id, const QByteArray &data, Entry entry)
{
    const QString name = key.section(u'/', -1);
    entry.md5 = md5Of(data);
    const QPair<QString, QString> fields{"fields", "id,md5Checksum,trashed"};
    Call c;
    if (!id.isEmpty()) {
        c.verb = "PATCH";
        c.url = fileUrl(m_setup.upload, id, {{"uploadType", "media"}, fields});
        c.type = typeOf(name);
        c.body = data;
    } else {
        const QByteArray edge = "duxpad-" + randomText(18).toLatin1();
        const QJsonObject about{{"name", name}, {"parents", QJsonArray{m_folders.value(roleFolder(key))}}, {"appProperties", QJsonObject{{"machine", m_machine}}}};
        c.verb = "POST";
        c.url = fileUrl(m_setup.upload, {}, {{"uploadType", "multipart"}, fields});
        c.type = "multipart/related; boundary=" + edge;
        c.body = "--" + edge + "\r\nContent-Type: application/json; charset=UTF-8\r\n\r\n" + bytes(about) + "\r\n--" + edge + "\r\nContent-Type: " + typeOf(name) + "\r\n\r\n" + data + "\r\n--" + edge + "--";
    }
    send(c, [this, key, entry](const Answer &a) { uploaded(key, entry, a); });
}
void Drive::uploadLarge(const QString &key, const QString &id, Entry entry)
{
    entry.md5.clear();
    const Resume old = m_resume.value(key);
    if (old.url.isValid() && old.size == entry.size && old.mtime == entry.mtime) {
        Call ask{.verb = "PUT", .url = old.url, .headers = {{"Content-Range", "bytes */" + QByteArray::number(old.size)}}};
        return send(ask, [this, key, id, entry, old](const Answer &a) {
            if (a.status == 308)
                return sendLarge(key, entry, old, a.range.isEmpty() ? 0 : a.range.split('-').last().toLongLong() + 1);
            if (a.status == 200 || a.status == 201)
                return uploaded(key, entry, a);
            if (a.status < 400 || a.status >= 500) {
                good(a);
                return;
            }
            m_resume.remove(key); // too old: start again
            uploadLarge(key, id, entry);
        });
    }
    const QString name = key.section(u'/', -1);
    QJsonObject about;
    if (id.isEmpty())
        about = {{"name", name}, {"parents", QJsonArray{m_folders.value(roleFolder(key))}}, {"appProperties", QJsonObject{{"machine", m_machine}}}};
    Call c{.verb = id.isEmpty() ? "POST" : "PATCH", .body = bytes(about), .type = "application/json; charset=UTF-8",
        .headers = {{"X-Upload-Content-Type", typeOf(name)}, {"X-Upload-Content-Length", QByteArray::number(entry.size)}}};
    c.url = fileUrl(m_setup.upload, id, {{"uploadType", "resumable"}, {"fields", "id,md5Checksum,trashed"}});
    send(c, [this, key, entry](const Answer &a) {
        if (a.status != 200)
            return uploaded(key, entry, a);
        const Resume r{QUrl(QString::fromLatin1(a.location)), entry.size, entry.mtime};
        // The sign-in goes along with the file, so it may only go to the same place.
        if (r.url.scheme() != m_setup.upload.scheme() || r.url.host() != m_setup.upload.host())
            return wait(u"other"_s, u"Google Drive gave an unexpected answer."_s, true, m_setup.scanMs);
        m_resume[key] = r;
        sendLarge(key, entry, r, 0);
    });
}
void Drive::sendLarge(const QString &key, Entry entry, const Resume &r, qint64 offset)
{
    if (QFileInfo(pathOf(key)).size() != r.size || offset < 0 || offset >= r.size) { // it changed under us
        m_resume.remove(key);
        return wait(u"offline"_s, u"An image changed while it was being sent. Duxpad will try again."_s, false);
    }
    Call c{.verb = "PUT", .url = r.url, .type = typeOf(key), .file = pathOf(key), .offset = offset};
    c.headers = {{"Content-Range", "bytes " + QByteArray::number(offset) + '-' + QByteArray::number(r.size - 1) + '/' + QByteArray::number(r.size)}};
    send(c, [this, key, entry](const Answer &a) { uploaded(key, entry, a); });
}
void Drive::uploaded(const QString &key, Entry entry, const Answer &a)
{
    if (a.status == 404 && !m_relisted) { // the file or its folder was removed in Drive
        m_relisted = true;
        m_files.remove(key);
        m_resume.remove(key);
        m_listed.invalidate();
        return plan();
    }
    if (!good(a))
        return;
    m_resume.remove(key);
    const QJsonObject o = object(a.body);
    if (o["trashed"_L1].toBool() && !m_relisted) { // put in Drive's bin: make a new one
        m_relisted = true;
        m_files.remove(key);
        m_listed.invalidate();
        return plan();
    }
    const QByteArray sum = o["md5Checksum"_L1].toString().toLatin1();
    if (o["id"_L1].toString().isEmpty() || (!entry.md5.isEmpty() && sum != entry.md5))
        return wait(u"damaged"_s, u"A file arrived damaged in Google Drive. Duxpad will send it again."_s, false);
    entry.id = o["id"_L1].toString();
    entry.md5 = sum;
    entry.buried = false;
    m_files[key] = entry;
    m_tasks.removeFirst();
    if (m_tasks.size() % 20 == 19)
        writeState(); // a long first backup should not start over
    nextTask();
}
void Drive::bury(const QString &key)
{
    folder(u"deleted"_s, [this, key](const QString &grave) {
        Call c{.verb = "PATCH", .body = "{}", .type = "application/json"};
        c.url = fileUrl(m_setup.api, m_files[key].id, {{"addParents", grave}, {"removeParents", m_folders.value(u"notes"_s)}, {"fields", "id"}});
        send(c, [this, key](const Answer &a) {
            if (a.status == 404)
                m_files.remove(key);
            else if (!good(a))
                return;
            else
                m_files[key].buried = true;
            m_tasks.removeFirst();
            nextTask();
        });
    });
}

// ---- folders and lists in Drive

void Drive::folder(const QString &role, const std::function<void(const QString &)> &done)
{
    if (m_folders.contains(role))
        return done(m_folders[role]);
    if (role == "root"_L1) {
        const QString q = "trashed=false and mimeType='%1' and appProperties has {key='kind' and value='root'}"_L1.arg(FolderType);
        return listPage(fileUrl(m_setup.api, {}, {{"q", q}, {"orderBy", "createdTime"}, {"fields", "nextPageToken,files(id)"}}), {}, std::make_shared<QJsonArray>(), [this, done](const QJsonArray &all) {
            if (all.isEmpty())
                return createFolder(u"root"_s, u"Duxpad"_s, {}, done);
            m_folders[u"root"_s] = all.first()["id"_L1].toString();
            done(m_folders[u"root"_s]);
        });
    }
    const bool top = role == "computer"_L1;
    folder(top ? u"root"_s : u"computer"_s, [this, role, top, done](const QString &parent) {
        createFolder(role, top ? m_computer : role == "deleted"_L1 ? u"Deleted"_s : role, parent, done);
    });
}
void Drive::createFolder(const QString &role, const QString &name, const QString &parent, const std::function<void(const QString &)> &done)
{
    QJsonObject tags{{"kind", role}}, about{{"name", name}, {"mimeType", FolderType}};
    if (!parent.isEmpty()) {
        about["parents"_L1] = QJsonArray{parent};
        tags["machine"_L1] = m_machine;
    }
    about["appProperties"_L1] = tags;
    Call c{.verb = "POST", .url = fileUrl(m_setup.api, {}, {{"fields", "id"}}), .body = bytes(about), .type = "application/json"};
    send(c, [this, role, done](const Answer &a) {
        if (!good(a))
            return;
        m_folders[role] = object(a.body)["id"_L1].toString();
        done(m_folders[role]);
    });
}
void Drive::listPage(const QUrl &url, const QString &page, std::shared_ptr<QJsonArray> all, const std::function<void(const QJsonArray &)> &done)
{
    Call c;
    c.url = url;
    if (!page.isEmpty())
        c.url.setQuery(url.query(QUrl::FullyEncoded) + "&pageToken="_L1 + QString::fromLatin1(QUrl::toPercentEncoding(page)), QUrl::StrictMode);
    send(c, [this, url, all, done](const Answer &a) {
        if (!good(a))
            return;
        const QJsonObject o = object(a.body);
        for (const QJsonValue &f : o["files"_L1].toArray())
            all->append(f);
        const QString next = o["nextPageToken"_L1].toString();
        if (next.isEmpty())
            done(*all);
        else
            listPage(url, next, all, done);
    });
}
void Drive::list(const QString &machine, const std::function<void(const Listing &)> &done)
{
    const QString q = "trashed=false and appProperties has {key='machine' and value='%1'}"_L1.arg(machine);
    const QUrl url = fileUrl(m_setup.api, {}, {{"q", q}, {"orderBy", "createdTime"}, {"pageSize", "1000"}, {"fields", "nextPageToken,files(id,name,mimeType,md5Checksum,size,parents,appProperties)"}});
    listPage(url, {}, std::make_shared<QJsonArray>(), [done](const QJsonArray &all) {
        Listing l;
        QHash<QString, QString> roles;
        for (const QJsonValue &f : all) {
            const QString role = f["appProperties"_L1]["kind"_L1].toString();
            if (f["mimeType"_L1].toString() != FolderType || role.isEmpty() || l.folders.contains(role))
                continue;
            l.folders[role] = f["id"_L1].toString();
            roles[f["id"_L1].toString()] = role;
        }
        for (const QJsonValue &f : all) {
            const QString role = roles.value(f["parents"_L1][0].toString());
            if (f["mimeType"_L1].toString() != FolderType && !role.isEmpty())
                l.files << Remote{f["id"_L1].toString(), f["name"_L1].toString(), role, f["md5Checksum"_L1].toString().toLatin1(), f["size"_L1].toString().toLongLong()};
        }
        done(l);
    });
}

// ---- restoring

void Drive::findBackups()
{
    if (!m_running || m_refreshToken.isEmpty())
        return;
    const QString q = "trashed=false and mimeType='%1' and appProperties has {key='kind' and value='computer'}"_L1.arg(FolderType);
    Call c;
    c.url = fileUrl(m_setup.api, {}, {{"q", q}, {"orderBy", "createdTime"}, {"pageSize", "1000"}, {"fields", "files(id,name,createdTime,appProperties)"}});
    withToken([this, c] {
        transmit(c, [this](const Answer &a) {
            if (a.status != 200) {
                m_message = u"The list of backups could not be loaded. Try again in a moment."_s;
                emit changed();
                return;
            }
            m_computers.clear();
            for (const QJsonValue &f : object(a.body)["files"_L1].toArray()) {
                const QString id = f["appProperties"_L1]["machine"_L1].toString();
                m_computers << QVariantMap{{"id", id}, {"name", f["name"_L1].toString()}, {"here", id == m_machine}, {"since", f["createdTime"_L1].toString()}};
            }
            emit changed();
        }, false);
    });
}
void Drive::restore(const QString &computer)
{
    static const QRegularExpression plain(u"^[A-Za-z0-9_-]+$"_s);
    if (!m_running || m_refreshToken.isEmpty() || m_restoring || !plain.match(computer).hasMatch())
        return;
    if (m_busy) {
        m_restoreWanted = computer;
        emit changed();
        return;
    }
    m_retry.stop();
    m_busy = m_restoring = true;
    m_message.clear();
    m_restore = std::make_shared<Restore>();
    emit changed();
    list(computer, [this](const Listing &l) {
        QString titlesId;
        for (const Remote &r : l.files) {
            if (r.role == "computer"_L1 && r.name == TitlesKey)
                titlesId = r.id;
            else if (r.role == "notes"_L1 && safeName(r.name) && r.name.endsWith(".md"_L1))
                m_restore->notes << r;
            else if (r.role == "assets"_L1 && safeName(r.name))
                m_restore->assets << r;
        }
        QDir().mkpath(m_dataDir + "/notes"_L1);
        QDir().mkpath(m_dataDir + "/assets"_L1);
        if (titlesId.isEmpty())
            return restoreNext();
        Call c;
        c.url = fileUrl(m_setup.api, titlesId, {{"alt", "media"}});
        send(c, [this](const Answer &a) {
            if (a.status != 404 && !good(a))
                return;
            m_restore->titles = object(a.body);
            restoreNext();
        });
    });
}
// Nothing here is ever overwritten: a note that differs comes back beside the one on this computer.
void Drive::restoreNext()
{
    auto r = m_restore;
    const bool note = !r->notes.isEmpty();
    if (!note && !r->told) {
        r->told = true;
        if (!r->done.isEmpty())
            emit restored(r->done);
    }
    if (!note && r->assets.isEmpty()) {
        m_restoring = false;
        m_restore.reset();
        emit restoreFinished(r->done.size(), r->images, r->failed);
        m_again = true;
        return endRun();
    }
    const Remote f = note ? r->notes.takeFirst() : r->assets.takeFirst();
    const QString folder = m_dataDir + (note ? "/notes/"_L1 : "/assets/"_L1);
    QString name = f.name;
    bool copy = false;
    if (QFileInfo::exists(folder + name)) {
        QFile here(folder + name);
        if (!note || (here.open(QIODevice::ReadOnly) && md5Of(here.readAll()) == f.md5))
            return QMetaObject::invokeMethod(this, [this, epoch = m_epoch] { if (epoch == m_epoch) restoreNext(); }, Qt::QueuedConnection), void();
        copy = true;
        name = f.name.chopped(3) + "-restored-"_L1 + QString::fromLatin1(f.md5.left(8)) + ".md"_L1;
        if (QFileInfo::exists(folder + name)) // brought back before
            return QMetaObject::invokeMethod(this, [this, epoch = m_epoch] { if (epoch == m_epoch) restoreNext(); }, Qt::QueuedConnection), void();
    }
    // Checked before it gets its real name, so that a damaged download is never taken for a note.
    const QString part = m_dataDir + "/.restoring"_L1;
    Call c;
    c.url = fileUrl(m_setup.api, f.id, {{"alt", "media"}});
    c.sink = part;
    send(c, [this, r, f, note, copy, part, name, target = folder + name](const Answer &a) {
        if (a.status != 404 && a.status != 200) {
            good(a);
            return;
        }
        if (a.status == 200 && !a.sinkFailed && a.md5 == f.md5 && !QFileInfo::exists(target) && QFile::rename(part, target)) {
            if (note) {
                const QJsonObject t = r->titles[f.name].toObject();
                const QString title = t["title"_L1].toString();
                r->done << QVariantMap{{"path", target}, {"title", title.isEmpty() ? QString() : copy ? title + " (restored)"_L1 : title}, {"named", copy || t["named"_L1].toBool()}};
            } else {
                ++r->images;
            }
        } else {
            ++r->failed;
            QFile::remove(part);
        }
        restoreNext();
    });
}
