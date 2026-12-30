#ifndef FILETRANSFERCLIENT_H
#define FILETRANSFERCLIENT_H

#include <memory>

#include <QObject>
#include <QList>
#include <QString>
#include <QByteArray>

class QFtp;
class SftpSession;

struct FileTransferEntry
{
    FileTransferEntry()
        : isDirectory(false),
          size(-1)
    {
    }

    QString name;
    QString path;
    bool isDirectory;
    qint64 size;
};

// 在所属工作线程同步调用。并行传输使用独立客户端，切换连接参数时释放旧会话。
class FileTransferClient : public QObject
{
    Q_OBJECT
public:
    enum Protocol { Ftp, Sftp };
    enum FileNameEncoding { Utf8FileNameEncoding, GbkFileNameEncoding };

    // LegacyRsa 仅在现代主机签名无法协商时兼容旧服务器，仍须校验公钥。
    enum class SftpCompatibilityMode
    {
        Modern,
        LegacyRsa
    };

    explicit FileTransferClient(QObject *parent = 0);
    ~FileTransferClient();

    void setProtocol(Protocol protocol);
    Protocol protocol() const;

    void setHost(const QString &host);
    void setPort(quint16 port);
    void setUserName(const QString &userName);
    void setPassword(const QString &password);
    void setTimeoutMs(int timeoutMs);
    void setFileNameEncoding(FileNameEncoding encoding);
    void setFileNameCodecName(const QByteArray &codecName);

    // 显式设置优先于环境变量。改变配置后下一次操作重新握手。
    void setSftpCompatibilityMode(SftpCompatibilityMode mode);
    // 传空字符串恢复环境变量或当前用户的默认 SSH 清单。
    void setKnownHostsFile(const QString& filePath);
    // 仅在可信网络首次登记。与严格模式共用文件格式，后调用的设置生效。
    void setAutoKnownHostsFile(const QString& filePath);

    void setConnectionInfo(Protocol protocol, const QString &host, quint16 port,
        const QString &userName, const QString &password);

    bool uploadFile(const QString &localPath, const QString &remotePath);
    bool downloadFile(const QString &remotePath, const QString &localPath);
    bool removeFile(const QString &remotePath);
    QList<FileTransferEntry> listDirectory(const QString &remotePath);
    bool createDirectory(const QString &remotePath);
    bool removeDirectory(const QString &remotePath);
    bool rename(const QString &oldRemotePath, const QString &newRemotePath);
    bool fileExists(const QString &remotePath);
    void close();

    QString errorString() const;

signals:
    void progress(qint64 done, qint64 total);
    void connected();
    void operationFinished(bool ok, const QString &error);

private:
    bool ftpUploadFile(const QString &localPath, const QString &remotePath);
    bool ftpDownloadFile(const QString &remotePath, const QString &localPath);
    bool ftpRemoveFile(const QString &remotePath);
    bool ftpListDirectory(const QString &remotePath, QList<FileTransferEntry> *entries);
    bool ftpCreateDirectory(const QString &remotePath);
    bool ftpRemoveDirectory(const QString &remotePath);
    bool ftpRename(const QString &oldRemotePath, const QString &newRemotePath);
    bool ftpFileExists(const QString &remotePath);
    bool ensureFtpConnected();
    bool waitForFtpCommand(int commandId, const QString &defaultError);
    void closeFtpAfterOperation();
    void destroyFtp(bool abortTransfer);

    enum class Operation { Upload, Download, Remove, List, Mkdir, Rmdir, Rename };
    bool runSftp(Operation operation, const QString& path, const QString& other = QString(),
                 QList<FileTransferEntry> *pEntries = nullptr);
    bool sftpFileExists(const QString& path);
    void resetSftp();
    SftpCompatibilityMode resolveSftpMode() const;

    QString encodeFtpString(const QString &input) const;
    QString decodeFtpString(const QString &input) const;
    void setError(const QString &error);
    void finishOperation(bool ok);
    quint16 effectivePort() const;

    Protocol m_protocol;
    QString m_host;
    quint16 m_port;
    QString m_userName;
    QString m_password;
    int m_timeoutMs;
    QByteArray m_fileNameCodecName;
    QString m_errorString;
    QFtp *m_ftp;
    std::unique_ptr<SftpSession> m_pSftp;
    bool m_bSftpBusy = false;
    bool m_bClosePending = false;
    SftpCompatibilityMode m_enSftpMode = SftpCompatibilityMode::Modern;
    bool m_bExplicitSftpMode = false;
    bool m_bAcceptNewHosts = false;
    QString m_strKnownHostsFile;
    void configureKnownHosts(const QString& filePath, bool bAcceptNew);
};

#endif // FILETRANSFERCLIENT_H
