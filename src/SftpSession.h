#pragma once

#include <QElapsedTimer>
#include <QTcpSocket>
#include <libssh2.h>
#include <libssh2_sftp.h>

#include "FileTransferClient.h"

class QTextCodec;

// 一个客户端独占一个会话。所有同步操作应在所属工作线程执行。
class SftpSession final
{
public:
    SftpSession(FileTransferClient& client, FileTransferClient::SftpCompatibilityMode mode,
                const QString& knownHostsFile, bool bAcceptNew);
    ~SftpSession();

    void close();
    bool open(const QString& host, quint16 port, const QString& user, const QString& password,
              int timeoutMs, const QByteArray& codec);
    bool upload(const QString& local, const QString& remote);
    bool download(const QString& remote, const QString& local);
    bool list(const QString& directory, QList<FileTransferEntry>& entries);
    bool remove(const QString& remote, bool directory);
    bool createDirectory(const QString& remote);
    bool rename(const QString& from, const QString& to);
    QString error() const { return m_strError; }

private:
    Q_DISABLE_COPY(SftpSession)
    bool negotiateHostKey(const QString& host, quint16 port);
    bool verifyHost(const QString& host, quint16 port);
    bool checkHostFile(const QString& path, const QByteArray& name);
    bool recordHost(const QString& path, const QByteArray& entries, const QByteArray& name,
                    const QByteArray& key, int type);
    bool authenticate(const QString& user, const QString& password);
    bool encode(const QString& path, QByteArray& bytes);
    bool prepareCall();
    bool fail(const QString& reason);
    bool check(int code, const QString& operation);
    bool openHandle(const QString& path, unsigned long flags, bool directory = false);
    bool closeHandle();
    bool writeBlock(const QByteArray& block);

    FileTransferClient& m_client;
    const FileTransferClient::SftpCompatibilityMode m_enMode;
    const QString m_strKnownHostsFile;
    const bool m_bAcceptNewHosts;
    QTcpSocket m_stSocket;
    QElapsedTimer m_stTimer;
    LIBSSH2_SESSION *m_pSession = nullptr;
    LIBSSH2_SFTP *m_pSftp = nullptr;
    LIBSSH2_SFTP_HANDLE *m_pHandle = nullptr;
    QTextCodec *m_pCodec = nullptr;
    int m_nTimeoutMs = 0;
    QString m_strError;
};
