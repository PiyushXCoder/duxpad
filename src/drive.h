// Backs notes up to the user's Google Drive, one way, and restores them. Everything here is asynchronous,
// because it runs inside the shell. Duxpad can only see files it made itself (the drive.file permission).
//
// In Drive: Duxpad/<computer>/{notes,assets,Deleted} and titles.json. Folders are found by private
// properties, not by name, so renaming them in Drive is harmless.
#pragma once
#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <functional>
#include <memory>

class QNetworkReply;
class QTcpServer;

class Drive : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed) // unavailable (built without a Google client), off, signingIn, ready, working, restoring, waiting, expired
    Q_PROPERTY(QString message READ message NOTIFY changed) // what went wrong, in plain words
    Q_PROPERTY(QString account READ account NOTIFY changed)
    Q_PROPERTY(double lastBackup READ lastBackup NOTIFY changed) // ms since 1970, 0 if never
    Q_PROPERTY(int pending READ pending NOTIFY changed)
    Q_PROPERTY(bool inKeyring READ inKeyring NOTIFY changed)
    Q_PROPERTY(QVariantList computers READ computers NOTIFY changed) // { id, name, here, since }
public:
    struct Setup // replaced by the tests
    {
        QUrl auth{"https://accounts.google.com/o/oauth2/v2/auth"};
        QUrl token{"https://oauth2.googleapis.com/token"};
        QUrl api{"https://www.googleapis.com/drive/v3"};
        QUrl upload{"https://www.googleapis.com/upload/drive/v3"};
        QString secretTool{"secret-tool"};
        QString machine, computer; // empty: this computer's
        int quietMs = 60 * 1000;        // after the last save
        int longestMs = 10 * 60 * 1000; // while saving never pauses
        int scanMs = 60 * 60 * 1000;    // looks for changes made by other apps
        int firstMs = 15 * 1000;        // after starting
        int retryMs = 30 * 1000;        // doubles each time, up to scanMs
        int signInMs = 10 * 60 * 1000;
        qint64 largeBytes = 5 * 1024 * 1024; // bigger files are streamed and can be resumed
    };
    explicit Drive(QObject *parent = nullptr);
    ~Drive() override;
    void setSetup(const Setup &setup) { m_setup = setup; }

    bool running() const { return m_running; }
    QString state() const;
    QString message() const { return m_message; }
    QString account() const { return m_account; }
    double lastBackup() const { return m_lastBackup; }
    int pending() const { return m_tasks.size(); }
    bool inKeyring() const { return m_tokenPlace == QLatin1String("keyring"); }
    QVariantList computers() const { return m_computers; }

    Q_INVOKABLE int start(const QString &dataDir, const QString &stateDir);
    Q_INVOKABLE void stop(int ticket); // does nothing if someone else started it since
    Q_INVOKABLE void noteSaved();
    Q_INVOKABLE void backUpNow();
    Q_INVOKABLE void connectAccount();
    Q_INVOKABLE void cancelConnect();
    Q_INVOKABLE void disconnectAccount(); // keeps what is in Drive
    Q_INVOKABLE void findBackups();
    Q_INVOKABLE void restore(const QString &computer);

signals:
    void changed();
    void openPage(const QUrl &url);
    void trouble(const QString &message); // once per problem, until a backup succeeds
    void restored(const QVariantList &notes); // { path, title, named }; images may still be arriving
    void restoreFinished(int notes, int images, int failed);

private:
    struct Call
    {
        QByteArray verb = "GET";
        QUrl url = {};
        QByteArray body = {}, type = {};
        QList<QPair<QByteArray, QByteArray>> headers = {};
        QString file = {}; // send this file instead of body, from offset on
        qint64 offset = 0;
        QString sink = {}; // write a good answer here instead of keeping it in memory
        bool signedIn = true;
    };
    struct Answer
    {
        int status = 0; // 0: never got one
        QByteArray body, location, range, md5;
        int retryAfter = 0;
        bool sinkFailed = false;
    };
    using Done = std::function<void(const Answer &)>;
    struct Entry // a file this computer has uploaded
    {
        QString id;
        QByteArray md5;
        qint64 size = -1, mtime = -1;
        bool buried = false; // in the Deleted folder
    };
    struct Remote // a file as Drive lists it
    {
        QString id, name, role;
        QByteArray md5;
        qint64 size = -1;
    };
    struct Listing
    {
        QHash<QString, QString> folders; // role -> id
        QList<Remote> files;
    };
    struct Resume
    {
        QUrl url;
        qint64 size = -1, mtime = -1;
    };

    void send(const Call &call, const Done &done, bool second = false);
    void transmit(const Call &call, const Done &done, bool second);
    void withToken(const std::function<void()> &then);
    bool good(const Answer &answer); // if not, ends the run and plans the next
    void wait(const QString &kind, const QString &message, bool tell, int afterMs = 0);
    void expire(const QString &message);

    void serve();
    void exchange(const QString &code);
    void learnAccount();
    void signInFailed(const QString &message);
    void secretTool(const QStringList &args, const QByteArray &input, const std::function<void(bool, QByteArray)> &done);
    void keepToken(const std::function<void()> &then);
    void loadToken();
    void forgetToken();

    void run();
    void plan();
    void nextTask();
    void finishRun();
    void endRun();
    void upload(const QString &key);
    void uploadBytes(const QString &key, const QString &id, const QByteArray &data, Entry entry);
    void uploadLarge(const QString &key, const QString &id, Entry entry);
    void sendLarge(const QString &key, Entry entry, const Resume &resume, qint64 offset);
    void uploaded(const QString &key, Entry entry, const Answer &answer);
    void bury(const QString &key);
    void list(const QString &machine, const std::function<void(const Listing &)> &done);
    void listPage(const QUrl &url, const QString &page, std::shared_ptr<QJsonArray> all, const std::function<void(const QJsonArray &)> &done);
    void reconcile(const Listing &listing);
    void folder(const QString &role, const std::function<void(const QString &)> &done);
    void createFolder(const QString &role, const QString &name, const QString &parent, const std::function<void(const QString &)> &done);
    void restoreNext();

    QByteArray titles() const; // empty if they can't be read
    QString pathOf(const QString &key) const;
    QUrl fileUrl(const QUrl &base, const QString &id, const QList<QPair<QString, QString>> &query = {}) const;
    void readState();
    void writeState();
    void cancelAll();

    Setup m_setup;
    QNetworkAccessManager *m_net = nullptr;
    QList<QPointer<QNetworkReply>> m_replies;
    int m_epoch = 0; // answers from before the last cancelAll() are ignored
    int m_ticket = 0;
    bool m_running = false;
    QString m_dataDir, m_stateDir, m_machine, m_computer;

    QString m_refreshToken, m_accessToken, m_tokenPlace, m_account, m_accountId;
    QDateTime m_accessUntil;
    bool m_expired = false;
    QPointer<QTcpServer> m_server;
    QString m_signInState, m_verifier, m_returnTo;
    QTimer m_signInTimer;
    bool m_signingIn = false;

    QTimer m_quiet, m_longest, m_scan, m_retry;
    int m_tries = 0;
    QString m_message, m_told;
    double m_lastBackup = 0;

    bool m_busy = false, m_again = false, m_relisted = false, m_check = false;
    int m_skipped = 0;
    QStringList m_tasks; // a key to upload, or "-" and a key to bury
    QHash<QString, Entry> m_files;
    QHash<QString, Entry> m_remote;
    QHash<QString, QString> m_folders;
    QHash<QString, Resume> m_resume;
    QElapsedTimer m_listed;

    QVariantList m_computers;
    QString m_restoreWanted;
    bool m_restoring = false;
    struct Restore
    {
        QList<Remote> notes, assets;
        QJsonObject titles;
        QVariantList done;
        int images = 0, failed = 0;
        bool told = false;
    };
    std::shared_ptr<Restore> m_restore;
};
