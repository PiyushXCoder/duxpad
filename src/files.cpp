#include "files.h"
#include "model.h"
#include "safety.h"
#include <QUrl>
#include <QDir>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTimer>
#include <dlfcn.h>

Files::Files(QObject *parent) : QObject(parent)
{
    // Atomic saves replace the file, so also watch the folder and re-add the file.
    // The folder may be busy with other files, so a burst of changes counts once.
    m_settle.setSingleShot(true);
    m_settle.setInterval(50);
    connect(&m_settle, &QTimer::timeout, this, [this] {
        rearm();
        if (!m_path.isEmpty())
            emit changed(m_path);
    });
    auto notify = [this] {
        if (!m_settle.isActive())
            m_settle.start();
    };
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, notify);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, notify);
}
void Files::rearm()
{
    if (!m_path.isEmpty() && QFile::exists(m_path) && !m_watcher.files().contains(m_path))
        m_watcher.addPath(m_path);
}
void Files::watch(const QString &path)
{
    if (path == m_path)
        return;
    const QStringList old = m_watcher.files() + m_watcher.directories();
    if (!old.isEmpty())
        m_watcher.removePaths(old);
    m_path = path;
    if (path.isEmpty())
        return;
    const QString dir = QFileInfo(path).absolutePath();
    if (QFile::exists(dir))
        m_watcher.addPath(dir);
    rearm();
}
QString Files::env(const QString &name) const { return qEnvironmentVariable(name.toUtf8().constData()); }
QVariantMap Files::read(const QString &path) const
{
    const QFileInfo info(path);
    if (info.exists() && !dux::isPlainFile(path)) // opening a pipe or device could block forever
        return {{"ok", false}, {"text", QString()}, {"error", info.isFile() ? "huge" : "notfile"}};
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {{"ok", false}, {"text", QString()}, {"error", f.exists() ? "unreadable" : "missing"}};
    const QByteArray data = f.readAll();
    const QString text = QString::fromUtf8(data);
    // Refuse anything that would not survive being written back.
    if (data.contains('\0') || text.toUtf8() != data)
        return {{"ok", false}, {"text", QString()}, {"error", "binary"}};
    return {{"ok", true}, {"text", text}, {"error", QString()}};
}
bool Files::write(const QString &path, const QString &text)
{
    const QFileInfo info(path);
    if (info.exists() && !info.isFile())
        return false;
    // Follow symlinks, however many, instead of replacing them.
    QSaveFile f(info.isSymLink() && info.exists() ? info.canonicalFilePath() : info.isSymLink() ? info.symLinkTarget() : path);
    const QByteArray data = text.toUtf8();
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.commit();
}
bool Files::exists(const QString &path) const { return QFile::exists(path); }
double Files::size(const QString &path) const { return QFileInfo::exists(path) ? double(QFileInfo(path).size()) : -1; }
bool Files::mkpath(const QString &path) const { return QDir().mkpath(path); }
void Files::giveBackMemory() const
{
    // Some builds of the shell replace the C library's allocator with jemalloc, which malloc_trim does not reach.
    using Control = int (*)(const char *, void *, size_t *, void *, size_t);
    if (const auto control = reinterpret_cast<Control>(dlsym(RTLD_DEFAULT, "mallctl"))) {
        control("arena.4096.purge", nullptr, nullptr, nullptr, 0); // 4096 means every arena
        return;
    }
#ifdef __GLIBC__
    malloc_trim(0);
#endif
}
void Files::makePrivate(const QString &folder) const { QFile::setPermissions(folder, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner); }
QString Files::trouble(const QString &text, bool plain) const { return dux::trouble(text, plain); }
QString Files::canonical(const QString &path) const { return QFileInfo(path).canonicalFilePath(); }
QString Files::linkTarget(const QString &href, const QString &folder) const
{
    const QUrl url = QUrl::fromLocalFile(folder + u'/').resolved(QUrl(href));
    if (url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("mailto"))
        return url.toString(QUrl::FullyEncoded);
    if (!url.isLocalFile() || !url.host().isEmpty())
        return {};
    const QFileInfo f(url.toLocalFile());
    // A note must not be able to start a program.
    if (f.isDir() || (f.isFile() && !f.isExecutable() && f.suffix().compare(QLatin1String("desktop"), Qt::CaseInsensitive)))
        return QUrl::fromLocalFile(f.canonicalFilePath()).toString(QUrl::FullyEncoded);
    return {};
}
bool Files::trash(const QString &path) const { return QFile::moveToTrash(path); }
bool Files::rename(const QString &from, const QString &to) const { return !QFile::exists(to) && QFile::rename(from, to); }
QStringList Files::list(const QString &folder) const { return QDir(folder).entryList(QDir::Files, QDir::Name); }
QString Files::folderOf(const QString &path) const { return QFileInfo(path).absolutePath(); }
QString Files::nameOf(const QString &path) const { return QFileInfo(path).fileName(); }
QString Files::plainToMarkdown(const QString &text) const
{
    dux::Blocks blocks;
    for (const QString &line : QString(text).replace(QLatin1String("\r\n"), QLatin1String("\n")).split(u'\n')) {
        dux::Block b;
        dux::Span s;
        s.text = line;
        if (!line.isEmpty())
            b.spans << s;
        blocks << b;
    }
    return dux::toMarkdown(blocks);
}
QString Files::markdownToPlain(const QString &markdown) const
{
    QStringList lines;
    for (const dux::Block &b : dux::fromMarkdown(markdown))
        lines << (b.type == dux::Block::CodeBlock ? b.code : dux::plainText(b.spans).replace(dux::LineSep, u'\n'));
    return lines.join(u'\n');
}
