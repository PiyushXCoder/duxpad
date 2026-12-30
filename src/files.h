// Small synchronous file helpers for the QML note store.
#pragma once
#include <QFileSystemWatcher>
#include <QObject>
#include <QTimer>
#include <QVariantMap>

class Files : public QObject
{
    Q_OBJECT
public:
    explicit Files(QObject *parent = nullptr);
    Q_INVOKABLE QString env(const QString &name) const;
    Q_INVOKABLE QVariantMap read(const QString &path) const; // ok, text, error
    Q_INVOKABLE bool write(const QString &path, const QString &text);
    Q_INVOKABLE bool exists(const QString &path) const;
    Q_INVOKABLE double size(const QString &path) const;
    Q_INVOKABLE bool mkpath(const QString &path) const;
    Q_INVOKABLE void giveBackMemory() const; // returns freed memory to the system
    Q_INVOKABLE void makePrivate(const QString &folder) const; // only this user may enter
    Q_INVOKABLE QString trouble(const QString &text, bool plain) const; // see safety.h
    Q_INVOKABLE QString canonical(const QString &path) const; // absolute, links resolved; "" if missing
    Q_INVOKABLE QString linkTarget(const QString &href, const QString &folder) const; // "" if not safe to open
    Q_INVOKABLE bool trash(const QString &path) const;
    Q_INVOKABLE bool rename(const QString &from, const QString &to) const;
    Q_INVOKABLE QStringList list(const QString &folder) const;
    Q_INVOKABLE QString folderOf(const QString &path) const;
    Q_INVOKABLE QString nameOf(const QString &path) const;
    Q_INVOKABLE QString plainToMarkdown(const QString &text) const; // every line exactly as typed
    Q_INVOKABLE QString markdownToPlain(const QString &markdown) const;
    Q_INVOKABLE void watch(const QString &path); // one file at a time; empty stops
signals:
    void changed(const QString &path);

private:
    void rearm();
    QFileSystemWatcher m_watcher;
    QString m_path;
    QTimer m_settle;
};
