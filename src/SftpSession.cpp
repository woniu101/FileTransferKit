#include "SftpSession.h"

#include <memory>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QNetworkProxy>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTextCodec>
#include <QDebug>

namespace
{
constexpr int kBlockSize = 64 * 1024;
constexpr int kMaxNameBytes = 4096;
constexpr int kCleanupMs = 250;

// 进程内各工作线程共享初始化，只在所有会话结束后清理。
struct SshRuntime
{
    const int result = libssh2_init(0);

    ~SshRuntime()
    {
        if (result == 0)
        {
            libssh2_exit();
        }
    }
};
}

SftpSession::SftpSession(FileTransferClient& client, FileTransferClient::SftpCompatibilityMode mode,
                         const QString& knownHostsFile, bool bAcceptNew)
    : m_client(client),
      m_enMode(mode),
      m_strKnownHostsFile(knownHostsFile),
      m_bAcceptNewHosts(bAcceptNew)
{
    m_stSocket.setProxy(QNetworkProxy::NoProxy);
}

SftpSession::~SftpSession()
{
    close();
}

void SftpSession::close()
{
    if (m_pSession)
    {
        // 断线后的清理不能再占用一次完整的业务超时时间。
        libssh2_session_set_timeout(m_pSession, kCleanupMs);
        if (m_pHandle)
        {
            const int rc = libssh2_sftp_close_handle(m_pHandle);
            if (rc != 0)
            {
                qWarning() << "FileTransferKit: SFTP close handle" << rc;
            }
            m_pHandle = nullptr;
        }
        if (m_pSftp)
        {
            const int rc = libssh2_sftp_shutdown(m_pSftp);
            if (rc != 0)
            {
                qWarning() << "FileTransferKit: SFTP shutdown" << rc;
            }
            m_pSftp = nullptr;
        }
        if (libssh2_userauth_authenticated(m_pSession))
        {
            const int rc = libssh2_session_disconnect(m_pSession, "FileTransferKit");
            if (rc != 0)
            {
                qWarning() << "FileTransferKit: SSH disconnect" << rc;
            }
        }
        const int rc = libssh2_session_free(m_pSession);
        if (rc != 0)
        {
            qWarning() << "FileTransferKit: SSH free" << rc;
        }
        m_pSession = nullptr;
    }
    m_stSocket.abort();
}

bool SftpSession::fail(const QString& reason)
{
    m_strError = reason;
    return false;
}

bool SftpSession::check(int code, const QString& operation)
{
    if (code == 0)
    {
        return true;
    }
    if (code == LIBSSH2_ERROR_KEX_FAILURE)
    {
        return fail(QObject::tr("SSH 握手失败，无法协商密钥交换或主机签名算法，错误码 %1").arg(code));
    }
    if (code == LIBSSH2_ERROR_TIMEOUT || code == LIBSSH2_ERROR_SOCKET_TIMEOUT)
    {
        return fail(QObject::tr("SFTP %1超时，错误码 %2").arg(operation).arg(code));
    }
    if (code == LIBSSH2_ERROR_SFTP_PROTOCOL && m_pSftp)
    {
        return fail(QObject::tr("SFTP %1失败，远端状态码 %2")
                    .arg(operation).arg(libssh2_sftp_last_error(m_pSftp)));
    }
    return fail(QObject::tr("SSH %1失败，错误码 %2").arg(operation).arg(code));
}

bool SftpSession::prepareCall()
{
    // 所有分块共用一次操作的预算，libssh2 的 0 表示无限等待。
    const qint64 remaining = m_nTimeoutMs - m_stTimer.elapsed();
    if (remaining <= 0)
    {
        return fail(QObject::tr("SFTP 操作超时"));
    }
    libssh2_session_set_timeout(m_pSession, static_cast<long>(remaining));
    return true;
}

bool SftpSession::negotiateHostKey(const QString& host, quint16 port)
{
    // 只在显式许可的会话中追加旧签名，现代签名始终优先。
    QByteArray methods("ssh-ed25519,ecdsa-sha2-nistp256,ecdsa-sha2-nistp384,ecdsa-sha2-nistp521,"
                       "rsa-sha2-512,rsa-sha2-256");
    if (m_enMode == FileTransferClient::SftpCompatibilityMode::LegacyRsa)
    {
        methods.append(",ssh-rsa");
    }
    if (!check(libssh2_session_method_pref(m_pSession, LIBSSH2_METHOD_HOSTKEY, methods.constData()),
               QObject::tr("设置服务器签名算法")))
    {
        return false;
    }
    const auto socket = static_cast<libssh2_socket_t>(m_stSocket.socketDescriptor());
    if (!prepareCall() || !check(libssh2_session_handshake(m_pSession, socket), QObject::tr("握手"))
        || !verifyHost(host, port))
    {
        return false;
    }
    // 只有通过主机公钥校验后才记录实际协商结果，避免将兼容模式误作已选算法。
    const char *pMethod = libssh2_session_methods(m_pSession, LIBSSH2_METHOD_HOSTKEY);
    if (!pMethod || !*pMethod)
    {
        return fail(QObject::tr("SSH 未返回协商后的主机签名算法"));
    }
    qInfo() << "FileTransferKit: verified SSH host" << host << "port" << port << "signature" << pMethod;
    return true;
}

bool SftpSession::verifyHost(const QString& host, quint16 port)
{
    QString path = m_strKnownHostsFile;
    if (path.isEmpty())
    {
        path = QFile::decodeName(qgetenv("FTK_SFTP_KNOWN_HOSTS"));
    }
    if (path.isEmpty())
    {
        path = QDir::home().filePath(".ssh/known_hosts");
    }
    // 非标准端口只接受显式的 [host]:port 记录，避免借用同地址其他服务的密钥。
    const QByteArray name = port == 22 ? host.toUtf8() : QString("[%1]:%2").arg(host).arg(port).toUtf8();
    if (!m_bAcceptNewHosts)
    {
        return checkHostFile(path, name);
    }

    // 不能把分隔符、通配符或 OpenSSH 标记写入主机名字段。
    static const QRegularExpression s_hostPattern(QStringLiteral("\\A[A-Za-z0-9_.:%-]+\\z"));
    if (!s_hostPattern.match(host).hasMatch())
    {
        return fail(QObject::tr("自动登记 SSH 主机需要有效的 IP 或主机名"));
    }
    const QFileInfo stInfo(path);
    if (!QDir().mkpath(stInfo.absolutePath()))
    {
        return fail(QObject::tr("无法创建 SSH 主机清单目录 %1").arg(stInfo.absolutePath()));
    }
    // 锁覆盖读取、核对、首次登记，避免多个工作线程或进程互相覆盖。
    QLockFile stLock(path + ".lock");
    constexpr int kLockTimeoutMs = 3000;
    const qint64 remaining = m_nTimeoutMs - m_stTimer.elapsed();
    if (remaining <= 0 || !stLock.tryLock(int(qMin<qint64>(remaining, kLockTimeoutMs))))
    {
        return fail(QObject::tr("无法锁定 SSH 主机清单 %1，错误码 %2").arg(path).arg(stLock.error()));
    }
    return checkHostFile(path, name);
}

bool SftpSession::checkHostFile(const QString& path, const QByteArray& name)
{
    QFile file(path);
    QByteArray entries;
    const QFileInfo stInfo(path);
    if (!m_bAcceptNewHosts || stInfo.exists() || stInfo.isSymLink())
    {
        if (!file.open(QIODevice::ReadOnly))
        {
            return fail(QObject::tr("无法读取 SSH 主机清单 %1，%2").arg(path, file.errorString()));
        }
        entries = file.readAll();
        if (file.error() != QFile::NoError)
        {
            return fail(QObject::tr("读取 SSH 主机清单失败，%1").arg(file.errorString()));
        }
        file.close();
    }

    using Hosts = std::unique_ptr<LIBSSH2_KNOWNHOSTS, decltype(&libssh2_knownhost_free)>;
    Hosts hosts(libssh2_knownhost_init(m_pSession), libssh2_knownhost_free);
    if (!hosts)
    {
        return fail(QObject::tr("SSH 主机清单初始化失败"));
    }
    for (const QByteArray& raw : entries.split('\n'))
    {
        const QByteArray line = raw.trimmed();
        if (line.isEmpty() || line.startsWith('#'))
        {
            continue;
        }
        if (line.contains('\0') || line.startsWith('@')
            || libssh2_knownhost_readline(hosts.get(), line.constData(),
            line.size(), LIBSSH2_KNOWNHOST_FILE_OPENSSH) < 0)
        {
            return fail(QObject::tr("SSH 主机清单含不支持的条目，请指定独立的 known_hosts 文件"));
        }
    }

    size_t length = 0;
    int type = 0;
    const char *pKey = libssh2_session_hostkey(m_pSession, &length, &type);
    if (!pKey || !length)
    {
        return fail(QObject::tr("SSH 未返回服务器公钥"));
    }
    // 匹配时不限制密钥类型，换算法导致的公钥变化也必须拒绝。
    const int rc = libssh2_knownhost_checkp(hosts.get(), name.constData(), -1, pKey, length,
        LIBSSH2_KNOWNHOST_TYPE_PLAIN | LIBSSH2_KNOWNHOST_KEYENC_RAW, nullptr);
    if (m_bAcceptNewHosts && rc == LIBSSH2_KNOWNHOST_CHECK_NOTFOUND)
    {
        return recordHost(path, entries, name, QByteArray(pKey, int(length)), type);
    }
    if (rc != LIBSSH2_KNOWNHOST_CHECK_MATCH)
    {
        return fail(QObject::tr("SSH 主机密钥未登记或不匹配，%1，请核对 %2，校验码 %3")
                    .arg(QString::fromUtf8(name), path).arg(rc));
    }
    return true;
}

bool SftpSession::recordHost(const QString& path, const QByteArray& entries, const QByteArray& name,
                             const QByteArray& key, int type)
{
    // RSA 公钥格式固定为 ssh-rsa，与本次协商到的签名算法无关。
    QByteArray algorithm;
    switch (type)
    {
    case LIBSSH2_HOSTKEY_TYPE_RSA:
        algorithm = "ssh-rsa";
        break;
    case LIBSSH2_HOSTKEY_TYPE_ED25519:
        algorithm = "ssh-ed25519";
        break;
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_256:
        algorithm = "ecdsa-sha2-nistp256";
        break;
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_384:
        algorithm = "ecdsa-sha2-nistp384";
        break;
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_521:
        algorithm = "ecdsa-sha2-nistp521";
        break;
    default:
        return fail(QObject::tr("不支持自动登记的 SSH 主机公钥类型 %1").arg(type));
    }

    QByteArray updated = entries;
    if (!updated.isEmpty() && !updated.endsWith('\n'))
    {
        updated += '\n';
    }
    updated += name + ' ' + algorithm + ' ' + key.toBase64() + '\n';
    // 原子提交完成前禁止发送口令，写入失败时不能退化为未校验连接。
    QSaveFile stOutput(path);
    if (!stOutput.open(QIODevice::WriteOnly)
        || !stOutput.setPermissions(QFile::ReadOwner | QFile::WriteOwner)
        || stOutput.write(updated) != updated.size() || !stOutput.commit())
    {
        return fail(QObject::tr("无法保存 SSH 主机密钥 %1，%2").arg(path, stOutput.errorString()));
    }
    qInfo() << "FileTransferKit: recorded new SSH host" << name << path;
    return true;
}

bool SftpSession::authenticate(const QString& user, const QString& password)
{
    const QByteArray login = user.toUtf8();
    QByteArray secret = password.toUtf8();
    const int rc = libssh2_userauth_password_ex(m_pSession, login.constData(), login.size(),
        secret.constData(), secret.size(), nullptr);
    secret.fill(0);
    return check(rc, QObject::tr("口令认证"));
}

bool SftpSession::open(const QString& host, quint16 port, const QString& user, const QString& password,
                       int timeoutMs, const QByteArray& codec)
{
    static const SshRuntime s_runtime;
    m_strError.clear();
    m_nTimeoutMs = timeoutMs;
    m_stTimer.start();
    m_pCodec = QTextCodec::codecForName(codec);
    if (s_runtime.result || !m_pCodec)
    {
        return fail(QObject::tr("SFTP 初始化失败，错误码 %1，编码 %2")
                    .arg(s_runtime.result).arg(QString::fromLatin1(codec)));
    }
    if (m_pSftp && m_stSocket.state() == QAbstractSocket::ConnectedState)
    {
        return true;
    }
    close();
    // Qt 只负责建立 TCP 连接和持有描述符，不能让 Qt 缓冲 SSH 数据。
    m_stSocket.connectToHost(host, port, QIODevice::ReadWrite | QIODevice::Unbuffered);
    if (!m_stSocket.waitForConnected(timeoutMs))
    {
        return fail(QObject::tr("SFTP 连接 %1:%2 失败，%3").arg(host).arg(port).arg(m_stSocket.errorString()));
    }
    m_pSession = libssh2_session_init();
    if (!m_pSession)
    {
        return fail(QObject::tr("无法创建 SSH 会话"));
    }
    libssh2_session_set_blocking(m_pSession, 1);
    if (!negotiateHostKey(host, port) || !prepareCall() || !authenticate(user, password) || !prepareCall())
    {
        return false;
    }
    m_pSftp = libssh2_sftp_init(m_pSession);
    if (!m_pSftp)
    {
        const int rc = libssh2_session_last_errno(m_pSession);
        return check(rc ? rc : LIBSSH2_ERROR_SFTP_PROTOCOL, QObject::tr("建立 SFTP 子系统"));
    }
    emit m_client.connected();
    return true;
}

bool SftpSession::encode(const QString& path, QByteArray& bytes)
{
    if (path.isEmpty() || path.contains(QChar::Null) || !m_pCodec->canEncode(path))
    {
        return fail(QObject::tr("远端路径为空、含空字符或无法用所选编码表示"));
    }
    bytes = m_pCodec->fromUnicode(path);
    return !bytes.contains('\0') || fail(QObject::tr("远端路径编码含空字节"));
}

bool SftpSession::openHandle(const QString& path, unsigned long flags, bool directory)
{
    QByteArray name;
    if (!encode(path, name) || !prepareCall())
    {
        return false;
    }
    m_pHandle = libssh2_sftp_open_ex(m_pSftp, name.constData(), name.size(), flags, 0644,
        directory ? LIBSSH2_SFTP_OPENDIR : LIBSSH2_SFTP_OPENFILE);
    if (!m_pHandle)
    {
        const int rc = libssh2_session_last_errno(m_pSession);
        return check(rc ? rc : LIBSSH2_ERROR_SFTP_PROTOCOL, QObject::tr("打开远端路径"));
    }
    return true;
}

bool SftpSession::closeHandle()
{
    if (!prepareCall())
    {
        return false;
    }
    const int rc = libssh2_sftp_close_handle(m_pHandle);
    m_pHandle = nullptr;
    return check(rc, QObject::tr("关闭远端句柄"));
}

bool SftpSession::writeBlock(const QByteArray& block)
{
    int offset = 0;
    while (offset < block.size())
    {
        if (!prepareCall())
        {
            return false;
        }
        const auto written = libssh2_sftp_write(m_pHandle, block.constData() + offset, block.size() - offset);
        if (written <= 0)
        {
            return written == 0 ? fail(QObject::tr("远端写入未取得进展"))
                                : check(int(written), QObject::tr("写入"));
        }
        offset += int(written);
    }
    return true;
}

bool SftpSession::upload(const QString& local, const QString& remote)
{
    QFile file(local);
    if (!file.open(QIODevice::ReadOnly))
    {
        return fail(QObject::tr("打开上传文件失败，%1").arg(file.errorString()));
    }
    const qint64 total = file.size();
    if (!openHandle(remote, LIBSSH2_FXF_WRITE | LIBSSH2_FXF_CREAT | LIBSSH2_FXF_TRUNC))
    {
        return false;
    }
    qint64 done = 0;
    while (done < total)
    {
        const QByteArray block = file.read(qMin<qint64>(kBlockSize, total - done));
        if (block.isEmpty())
        {
            return fail(QObject::tr("上传文件读取失败或提前结束，%1").arg(file.errorString()));
        }
        if (!writeBlock(block))
        {
            return false;
        }
        done += block.size();
        emit m_client.progress(done, total);
    }
    if (file.size() != total)
    {
        return fail(QObject::tr("上传期间本地文件大小改变"));
    }
    return closeHandle();
}

bool SftpSession::download(const QString& remote, const QString& local)
{
    // 只有完整下载且远端关闭成功后才替换本地旧文件。
    QSaveFile file(local);
    if (!file.open(QIODevice::WriteOnly))
    {
        return fail(QObject::tr("打开下载目标失败，%1").arg(file.errorString()));
    }
    if (!openHandle(remote, LIBSSH2_FXF_READ) || !prepareCall())
    {
        return false;
    }
    LIBSSH2_SFTP_ATTRIBUTES attrs = {};
    const int rc = libssh2_sftp_fstat(m_pHandle, &attrs);
    if (rc && !(rc == LIBSSH2_ERROR_SFTP_PROTOCOL
        && libssh2_sftp_last_error(m_pSftp) == LIBSSH2_FX_OP_UNSUPPORTED))
    {
        return check(rc, QObject::tr("获取文件大小"));
    }
    const qint64 total = !rc && (attrs.flags & LIBSSH2_SFTP_ATTR_SIZE) ? qint64(attrs.filesize) : -1;
    QByteArray block(kBlockSize, Qt::Uninitialized);
    qint64 done = 0;
    while (true)
    {
        if (!prepareCall())
        {
            return false;
        }
        const auto count = libssh2_sftp_read(m_pHandle, block.data(), block.size());
        if (count < 0)
        {
            return check(int(count), QObject::tr("读取"));
        }
        if (!count)
        {
            break;
        }
        if (file.write(block.constData(), count) != count)
        {
            return fail(QObject::tr("下载写入失败，%1").arg(file.errorString()));
        }
        done += count;
        emit m_client.progress(done, total);
    }
    if (total >= 0 && done != total)
    {
        return fail(QObject::tr("下载长度不匹配，预期 %1，收到 %2").arg(total).arg(done));
    }
    return closeHandle() && (file.commit() || fail(QObject::tr("提交下载文件失败，%1").arg(file.errorString())));
}

bool SftpSession::list(const QString& directory, QList<FileTransferEntry>& entries)
{
    if (!openHandle(directory.isEmpty() ? QStringLiteral(".") : directory, 0, true))
    {
        return false;
    }
    char name[kMaxNameBytes];
    const QString prefix = directory.isEmpty() || directory.endsWith('/') ? directory : directory + '/';
    while (true)
    {
        if (!prepareCall())
        {
            return false;
        }
        LIBSSH2_SFTP_ATTRIBUTES attrs = {};
        const int count = libssh2_sftp_readdir(m_pHandle, name, sizeof(name), &attrs);
        if (count < 0)
        {
            return check(count, QObject::tr("读取目录"));
        }
        if (!count)
        {
            return closeHandle();
        }
        FileTransferEntry entry;
        entry.name = m_pCodec->toUnicode(name, count);
        if (entry.name == "." || entry.name == "..")
        {
            continue;
        }
        entry.path = prefix + entry.name;
        entry.isDirectory = (attrs.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS) && LIBSSH2_SFTP_S_ISDIR(attrs.permissions);
        entry.size = (attrs.flags & LIBSSH2_SFTP_ATTR_SIZE) ? qint64(attrs.filesize) : -1;
        entries.append(entry);
    }
}

bool SftpSession::remove(const QString& remote, bool directory)
{
    QByteArray path;
    if (!encode(remote, path) || !prepareCall())
    {
        return false;
    }
    const int rc = directory ? libssh2_sftp_rmdir_ex(m_pSftp, path.constData(), path.size())
                             : libssh2_sftp_unlink_ex(m_pSftp, path.constData(), path.size());
    return check(rc, directory ? QObject::tr("删除目录") : QObject::tr("删除文件"));
}

bool SftpSession::createDirectory(const QString& remote)
{
    QByteArray path;
    return encode(remote, path) && prepareCall()
        && check(libssh2_sftp_mkdir_ex(m_pSftp, path.constData(), path.size(), 0755), QObject::tr("创建目录"));
}

bool SftpSession::rename(const QString& from, const QString& to)
{
    QByteArray source;
    QByteArray target;
    if (!encode(from, source) || !encode(to, target) || !prepareCall())
    {
        return false;
    }
    int rc = libssh2_sftp_posix_rename_ex(m_pSftp, source.constData(), source.size(),
                                         target.constData(), target.size());
    // 仅在服务端明确不支持扩展时改用标准重命名。超时后不能盲目重发或删除旧文件。
    if (rc == LIBSSH2_ERROR_SFTP_PROTOCOL
        && libssh2_sftp_last_error(m_pSftp) == LIBSSH2_FX_OP_UNSUPPORTED)
    {
        if (!prepareCall())
        {
            return false;
        }
        rc = libssh2_sftp_rename_ex(m_pSftp, source.constData(), source.size(),
                                   target.constData(), target.size(), 0);
    }
    return check(rc, QObject::tr("重命名"));
}
