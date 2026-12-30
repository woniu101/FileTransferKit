#include "FileTransferClient.h"

#include <QEventLoop>
#include <QFile>
#include <QScopedValueRollback>
#include <QTextCodec>
#include <QTimer>

#include "qftp.h"
#include "qurlinfo.h"
#include "SftpSession.h"

namespace
{
const int DefaultTimeoutMs = 300000;
const quint16 DefaultFtpPort = 21;
const quint16 DefaultSftpPort = 22;

QString remotePathJoin(const QString &directory, const QString &name)
{
    if (directory.isEmpty())
        return name;
    if (directory == QLatin1String("/"))
        return directory + name;
    return directory.endsWith(QLatin1Char('/'))
        ? directory + name : directory + QLatin1Char('/') + name;
}

QString remoteParentPath(const QString &path)
{
    const int slash = path.lastIndexOf(QLatin1Char('/'));
    if (slash < 0)
        return QString();
    if (slash == 0)
        return QLatin1String("/");
    return path.left(slash);
}

QString remoteBaseName(const QString &path)
{
    QString normalized = path;
    while (normalized.length() > 1 && normalized.endsWith(QLatin1Char('/')))
        normalized.chop(1);
    const int slash = normalized.lastIndexOf(QLatin1Char('/'));
    return slash < 0 ? normalized : normalized.mid(slash + 1);
}
}

FileTransferClient::FileTransferClient(QObject *parent)
    : QObject(parent),
      m_protocol(Sftp),
      m_port(0),
      m_timeoutMs(DefaultTimeoutMs),
      m_fileNameCodecName("UTF-8"),
      m_ftp(0)
{
}

FileTransferClient::~FileTransferClient()
{
    close();
}

void FileTransferClient::setProtocol(Protocol protocol)
{
    if (m_protocol == protocol)
        return;
    close();
    m_protocol = protocol;
}

FileTransferClient::Protocol FileTransferClient::protocol() const
{
    return m_protocol;
}

void FileTransferClient::setHost(const QString &host)
{
    if (m_host != host)
    {
        resetSftp();
        m_host = host;
    }
}

void FileTransferClient::setPort(quint16 port)
{
    if (m_port != port)
    {
        resetSftp();
        m_port = port;
    }
}

void FileTransferClient::setUserName(const QString &userName)
{
    if (m_userName != userName)
    {
        resetSftp();
        m_userName = userName;
    }
}

void FileTransferClient::setPassword(const QString &password)
{
    if (m_password != password)
    {
        resetSftp();
        m_password = password;
    }
}

void FileTransferClient::setTimeoutMs(int timeoutMs)
{
    m_timeoutMs = timeoutMs > 0 ? timeoutMs : DefaultTimeoutMs;
}

void FileTransferClient::setFileNameEncoding(FileNameEncoding encoding)
{
    setFileNameCodecName(encoding == GbkFileNameEncoding ? QByteArray("GBK") : QByteArray("UTF-8"));
}

void FileTransferClient::setFileNameCodecName(const QByteArray &codecName)
{
    m_fileNameCodecName = QTextCodec::codecForName(codecName)
        ? codecName : QByteArray("UTF-8");
}

void FileTransferClient::setSftpCompatibilityMode(SftpCompatibilityMode mode)
{
    if (!m_bExplicitSftpMode || m_enSftpMode != mode)
    {
        resetSftp();
        m_enSftpMode = mode;
        m_bExplicitSftpMode = true;
    }
}

void FileTransferClient::setKnownHostsFile(const QString& filePath)
{
    configureKnownHosts(filePath, false);
}

void FileTransferClient::setAutoKnownHostsFile(const QString& filePath)
{
    // 空路径不能隐式修改用户的系统 SSH 清单。
    configureKnownHosts(filePath, !filePath.trimmed().isEmpty());
}

void FileTransferClient::configureKnownHosts(const QString& filePath, bool bAcceptNew)
{
    if (m_strKnownHostsFile != filePath || m_bAcceptNewHosts != bAcceptNew)
    {
        resetSftp();
        m_bAcceptNewHosts = bAcceptNew;
        m_strKnownHostsFile = filePath;
    }
}

FileTransferClient::SftpCompatibilityMode FileTransferClient::resolveSftpMode() const
{
    if (m_bExplicitSftpMode)
    {
        return m_enSftpMode;
    }

    // 沿用既有部署的逐地址配置。显式 Modern 不允许被进程环境覆盖。
    const QByteArray endpoint = m_host.toUtf8() + ':' + QByteArray::number(effectivePort());
    const bool isLegacy = qgetenv("FTK_SFTP_LEGACY_RSA_ENDPOINTS").split(',').contains(endpoint);
    return isLegacy ? SftpCompatibilityMode::LegacyRsa : SftpCompatibilityMode::Modern;
}

void FileTransferClient::setConnectionInfo(Protocol protocol, const QString &host, quint16 port,
    const QString &userName, const QString &password)
{
    setProtocol(protocol);
    setHost(host);
    setPort(port);
    setUserName(userName);
    setPassword(password);
}

bool FileTransferClient::uploadFile(const QString &localPath, const QString &remotePath)
{
    m_errorString.clear();
    const bool ok = m_protocol == Ftp
        ? ftpUploadFile(localPath, remotePath) : runSftp(Operation::Upload, remotePath, localPath);
    finishOperation(ok);
    return ok;
}

bool FileTransferClient::downloadFile(const QString &remotePath, const QString &localPath)
{
    m_errorString.clear();
    const bool ok = m_protocol == Ftp
        ? ftpDownloadFile(remotePath, localPath) : runSftp(Operation::Download, remotePath, localPath);
    finishOperation(ok);
    return ok;
}

bool FileTransferClient::removeFile(const QString &remotePath)
{
    m_errorString.clear();
    const bool ok = m_protocol == Ftp ? ftpRemoveFile(remotePath) : runSftp(Operation::Remove, remotePath);
    finishOperation(ok);
    return ok;
}

QList<FileTransferEntry> FileTransferClient::listDirectory(const QString &remotePath)
{
    m_errorString.clear();
    QList<FileTransferEntry> entries;
    const bool ok = m_protocol == Ftp
        ? ftpListDirectory(remotePath, &entries) : runSftp(Operation::List, remotePath, QString(), &entries);
    finishOperation(ok);
    return ok ? entries : QList<FileTransferEntry>();
}

bool FileTransferClient::createDirectory(const QString &remotePath)
{
    m_errorString.clear();
    const bool ok = m_protocol == Ftp ? ftpCreateDirectory(remotePath) : runSftp(Operation::Mkdir, remotePath);
    finishOperation(ok);
    return ok;
}

bool FileTransferClient::removeDirectory(const QString &remotePath)
{
    m_errorString.clear();
    const bool ok = m_protocol == Ftp ? ftpRemoveDirectory(remotePath) : runSftp(Operation::Rmdir, remotePath);
    finishOperation(ok);
    return ok;
}

bool FileTransferClient::rename(const QString &oldRemotePath, const QString &newRemotePath)
{
    m_errorString.clear();
    const bool ok = m_protocol == Ftp
        ? ftpRename(oldRemotePath, newRemotePath) : runSftp(Operation::Rename, oldRemotePath, newRemotePath);
    finishOperation(ok);
    return ok;
}

bool FileTransferClient::fileExists(const QString &remotePath)
{
    m_errorString.clear();
    const bool exists = m_protocol == Ftp ? ftpFileExists(remotePath) : sftpFileExists(remotePath);
    finishOperation(exists);
    return exists;
}

void FileTransferClient::close()
{
    resetSftp();
    destroyFtp(true);
}

QString FileTransferClient::errorString() const
{
    return m_errorString;
}

bool FileTransferClient::ftpUploadFile(const QString &localPath, const QString &remotePath)
{
    QFile localFile(localPath);
    if (!localFile.exists())
        return setError(QString::fromLatin1("Local file does not exist: %1").arg(localPath)), false;
    if (!localFile.open(QIODevice::ReadOnly))
        return setError(QString::fromLatin1("Cannot open local file: %1").arg(localFile.errorString())), false;
    if (!ensureFtpConnected()) {
        close();
        return false;
    }
    const int commandId = m_ftp->put(&localFile, encodeFtpString(remotePath), QFtp::Binary);
    const bool ok = waitForFtpCommand(commandId, QString::fromLatin1("FTP upload failed."));
    closeFtpAfterOperation();
    return ok;
}

bool FileTransferClient::ftpDownloadFile(const QString &remotePath, const QString &localPath)
{
    QFile localFile(localPath);
    if (!localFile.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return setError(QString::fromLatin1("Cannot open local file: %1").arg(localFile.errorString())), false;
    if (!ensureFtpConnected()) {
        close();
        return false;
    }
    const int commandId = m_ftp->get(encodeFtpString(remotePath), &localFile, QFtp::Binary);
    const bool ok = waitForFtpCommand(commandId, QString::fromLatin1("FTP download failed."));
    closeFtpAfterOperation();
    return ok;
}

bool FileTransferClient::ftpRemoveFile(const QString &remotePath)
{
    if (!ensureFtpConnected()) {
        close();
        return false;
    }
    const int commandId = m_ftp->remove(encodeFtpString(remotePath));
    const bool ok = waitForFtpCommand(commandId, QString::fromLatin1("FTP remove failed."));
    closeFtpAfterOperation();
    return ok;
}

bool FileTransferClient::ftpListDirectory(const QString &remotePath, QList<FileTransferEntry> *entries)
{
    if (!ensureFtpConnected()) {
        close();
        return false;
    }

    QMetaObject::Connection listConnection = connect(m_ftp, &QFtp::listInfo,
        this, [&](const QUrlInfo &info) {
            if (info.name() == QLatin1String(".") || info.name() == QLatin1String(".."))
                return;
            FileTransferEntry entry;
            entry.name = decodeFtpString(info.name());
            entry.path = remotePathJoin(remotePath, entry.name);
            entry.isDirectory = info.isDir();
            entry.size = info.size();
            entries->append(entry);
        });
    const int commandId = m_ftp->list(encodeFtpString(remotePath));
    const bool ok = waitForFtpCommand(commandId, QString::fromLatin1("FTP list directory failed."));
    disconnect(listConnection);
    closeFtpAfterOperation();
    return ok;
}

bool FileTransferClient::ftpCreateDirectory(const QString &remotePath)
{
    if (!ensureFtpConnected()) {
        close();
        return false;
    }
    const int commandId = m_ftp->mkdir(encodeFtpString(remotePath));
    const bool ok = waitForFtpCommand(commandId, QString::fromLatin1("FTP create directory failed."));
    closeFtpAfterOperation();
    return ok;
}

bool FileTransferClient::ftpRemoveDirectory(const QString &remotePath)
{
    if (!ensureFtpConnected()) {
        close();
        return false;
    }
    const int commandId = m_ftp->rmdir(encodeFtpString(remotePath));
    const bool ok = waitForFtpCommand(commandId, QString::fromLatin1("FTP remove directory failed."));
    closeFtpAfterOperation();
    return ok;
}

bool FileTransferClient::ftpRename(const QString &oldRemotePath, const QString &newRemotePath)
{
    if (!ensureFtpConnected()) {
        close();
        return false;
    }
    const int commandId = m_ftp->rename(encodeFtpString(oldRemotePath), encodeFtpString(newRemotePath));
    const bool ok = waitForFtpCommand(commandId, QString::fromLatin1("FTP rename failed."));
    closeFtpAfterOperation();
    return ok;
}

bool FileTransferClient::ftpFileExists(const QString &remotePath)
{
    const QString name = remoteBaseName(remotePath);
    if (name.isEmpty()) {
        setError(QString::fromLatin1("Remote path is empty."));
        return false;
    }

    QList<FileTransferEntry> entries;
    if (!ftpListDirectory(remoteParentPath(remotePath), &entries))
        return false;
    foreach (const FileTransferEntry &entry, entries) {
        if (entry.name == name)
            return true;
    }
    setError(QString::fromLatin1("Remote path does not exist: %1").arg(remotePath));
    return false;
}

bool FileTransferClient::ensureFtpConnected()
{
    if (!m_ftp) {
        m_ftp = new QFtp(this);
        connect(m_ftp, &QFtp::dataTransferProgress, this, &FileTransferClient::progress);
    }
    if (m_ftp->state() == QFtp::LoggedIn)
        return true;

    m_ftp->abortRightNow();
    m_ftp->connectToHost(m_host, effectivePort());
    const int loginId = m_ftp->login(encodeFtpString(m_userName), encodeFtpString(m_password));
    const bool ok = waitForFtpCommand(loginId, QString::fromLatin1("FTP login failed."));
    if (ok)
        emit connected();
    return ok;
}

bool FileTransferClient::waitForFtpCommand(int commandId, const QString &defaultError)
{
    bool finished = false;
    bool hasError = false;
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);

    QMetaObject::Connection finishedConnection = connect(m_ftp, &QFtp::commandFinished,
        this, [&](int id, bool error) {
            if (id != commandId)
                return;
            finished = true;
            hasError = error;
            loop.quit();
        });
    QMetaObject::Connection timeoutConnection = connect(&timer, &QTimer::timeout,
        &loop, [&]() {
            finished = false;
            loop.quit();
        });

    timer.start(m_timeoutMs);
    loop.exec();
    timer.stop();
    disconnect(finishedConnection);
    disconnect(timeoutConnection);

    if (!finished) {
        if (m_ftp)
            m_ftp->abortRightNow();
        setError(QString::fromLatin1("FTP operation timed out."));
        return false;
    }
    if (hasError) {
        const QString ftpError = m_ftp ? m_ftp->errorString() : QString();
        setError(ftpError.isEmpty() ? defaultError : ftpError);
        return false;
    }
    return true;
}

void FileTransferClient::closeFtpAfterOperation()
{
    if (!m_ftp)
        return;

    // 连续操作复用已认证连接，避免 FileZilla 在 QUIT 后立即重连时偶发数据连接失败。
    if (m_ftp->state() == QFtp::Unconnected)
        destroyFtp(false);
}

void FileTransferClient::destroyFtp(bool abortTransfer)
{
    if (!m_ftp)
        return;
    if (abortTransfer)
        m_ftp->abortRightNow();
    delete m_ftp;
    m_ftp = 0;
}

bool FileTransferClient::sftpFileExists(const QString& remotePath)
{
    const QString name = remoteBaseName(remotePath);
    if (name.isEmpty())
    {
        setError(tr("远端路径为空"));
        return false;
    }

    // 旧服务器可能不支持 LSTAT，沿用列出父目录后匹配文件名的行为。
    QList<FileTransferEntry> entries;
    if (!runSftp(Operation::List, remoteParentPath(remotePath), QString(), &entries))
    {
        return false;
    }
    for (const FileTransferEntry& entry : qAsConst(entries))
    {
        if (entry.name == name)
        {
            return true;
        }
    }
    setError(tr("远端路径不存在，%1").arg(remotePath));
    return false;
}

void FileTransferClient::resetSftp()
{
    // 连接、进度信号的同步槽可能请求关闭，不能在回调中析构使用中的会话。
    if (m_bSftpBusy)
    {
        m_bClosePending = true;
        return;
    }
    m_pSftp.reset();
}

bool FileTransferClient::runSftp(Operation operation, const QString& path, const QString& other,
                                 QList<FileTransferEntry> *pEntries)
{
    if (m_bSftpBusy)
    {
        setError(tr("同一个 SFTP 客户端不能嵌套执行操作"));
        return false;
    }
    QScopedValueRollback<bool> guard(m_bSftpBusy, true);
    if (!m_pSftp)
    {
        m_pSftp.reset(new SftpSession(*this, resolveSftpMode(), m_strKnownHostsFile, m_bAcceptNewHosts));
    }
    bool ok = false;
    if (m_pSftp->open(m_host, effectivePort(), m_userName, m_password, m_timeoutMs, m_fileNameCodecName))
    {
        switch (operation)
        {
        case Operation::Upload:
            ok = m_pSftp->upload(other, path);
            break;
        case Operation::Download:
            ok = m_pSftp->download(path, other);
            break;
        case Operation::Remove:
            ok = m_pSftp->remove(path, false);
            break;
        case Operation::List:
            ok = pEntries && m_pSftp->list(path, *pEntries);
            break;
        case Operation::Mkdir:
            ok = m_pSftp->createDirectory(path);
            break;
        case Operation::Rmdir:
            ok = m_pSftp->remove(path, true);
            break;
        case Operation::Rename:
            ok = m_pSftp->rename(path, other);
            break;
        }
    }
    m_errorString.clear();
    if (!ok)
    {
        setError(m_pSftp->error());
    }
    if (!ok || m_bClosePending)
    {
        m_pSftp.reset();
        m_bClosePending = false;
    }
    return ok;
}

QString FileTransferClient::encodeFtpString(const QString &input) const
{
    QTextCodec *codec = QTextCodec::codecForName(m_fileNameCodecName);
    if (!codec)
        codec = QTextCodec::codecForName("UTF-8");
    return QString::fromLatin1(codec->fromUnicode(input));
}

QString FileTransferClient::decodeFtpString(const QString &input) const
{
    const QByteArray bytes = input.toLatin1();
    QTextCodec *utf8Codec = QTextCodec::codecForName("UTF-8");
    if (utf8Codec && QString::fromLatin1(m_fileNameCodecName)
        .compare(QLatin1String("UTF-8"), Qt::CaseInsensitive) != 0) {
        QTextCodec::ConverterState state;
        const QString utf8Value = utf8Codec->toUnicode(bytes.constData(), bytes.size(), &state);
        if (state.invalidChars == 0)
            return utf8Value;
    }

    QTextCodec *codec = QTextCodec::codecForName(m_fileNameCodecName);
    if (!codec)
        codec = utf8Codec;
    return codec ? codec->toUnicode(bytes) : QString::fromUtf8(bytes);
}

void FileTransferClient::setError(const QString &error)
{
    m_errorString = error.isEmpty() ? QString::fromLatin1("Unknown file transfer error.") : error;
}

void FileTransferClient::finishOperation(bool ok)
{
    emit operationFinished(ok, ok ? QString() : m_errorString);
}

quint16 FileTransferClient::effectivePort() const
{
    if (m_port != 0)
        return m_port;
    return m_protocol == Ftp ? DefaultFtpPort : DefaultSftpPort;
}
