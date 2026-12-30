#include <future>
#include <vector>

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QFile>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTextStream>
#include <QUuid>

#include "FileTransferClient.h"

namespace
{
constexpr int kWorkers = 4;
constexpr int kTimeoutMs = 350;
constexpr int kTransferTimeoutMs = 20000;
constexpr int kBytes = 1024 * 1024 + 37;

struct Server
{
    QString strHost;
    QString strUser;
    QString strPassword;
    quint16 nPort;
    QString strKnownHosts;
    QString strMode;
};

bool writeFile(const QString& path, const QByteArray& bytes)
{
    QFile stFile(path);
    return stFile.open(QIODevice::WriteOnly) && stFile.write(bytes) == bytes.size() && stFile.flush();
}

bool matches(const QString& path, const QByteArray& bytes)
{
    QFile stFile(path);
    return stFile.open(QIODevice::ReadOnly) && stFile.readAll() == bytes && stFile.error() == QFile::NoError;
}

// 本地监听但不发送 SSH 欢迎语，检验超时后同一客户端能否恢复。
bool checkTimeout(FileTransferClient& client)
{
    QTcpServer stServer;
    if (!stServer.listen(QHostAddress::LocalHost, 0))
    {
        return false;
    }
    client.setTimeoutMs(kTimeoutMs);
    client.setConnectionInfo(FileTransferClient::Sftp, "127.0.0.1", stServer.serverPort(), "test", "");
    QElapsedTimer stTimer;
    stTimer.start();
    client.listDirectory(".");
    const qint64 elapsed = stTimer.elapsed();
    qInfo() << "Timeout" << elapsed << "ms" << client.errorString();
    return elapsed >= kTimeoutMs / 2 && elapsed < 3000 && !client.errorString().isEmpty();
}

void configure(FileTransferClient& client, const Server& server)
{
    client.setConnectionInfo(FileTransferClient::Sftp, server.strHost, server.nPort,
                             server.strUser, server.strPassword);
    client.setTimeoutMs(kTransferTimeoutMs);
    if (!server.strMode.isEmpty())
    {
        using Mode = FileTransferClient::SftpCompatibilityMode;
        client.setSftpCompatibilityMode(server.strMode == "legacy-rsa" ? Mode::LegacyRsa : Mode::Modern);
    }
    client.setKnownHostsFile(server.strKnownHosts);
}

// 复用同一客户端，确保变更清单会丢弃已认证连接，显式无效清单不会回退。
bool checkTrust(const Server& server)
{
    QTemporaryDir stDir;
    const QString path = stDir.filePath(QStringLiteral("空清单"));
    if (!stDir.isValid() || !writeFile(path, {}))
    {
        return false;
    }
    FileTransferClient stClient;
    configure(stClient, server);
    int connections = 0;
    QObject::connect(&stClient, &FileTransferClient::connected, [&]() { ++connections; });
    stClient.listDirectory(".");
    if (!stClient.errorString().isEmpty() || connections != 1)
    {
        qCritical() << "Initial connection failed" << stClient.errorString();
        return false;
    }

    configure(stClient, server);
    stClient.listDirectory(".");
    if (!stClient.errorString().isEmpty() || connections != 1)
    {
        return false;
    }
    stClient.setKnownHostsFile(path);
    stClient.listDirectory(".");
    if (!stClient.errorString().contains(QStringLiteral("主机密钥")) || connections != 1)
    {
        return false;
    }
    stClient.setKnownHostsFile(stDir.filePath("missing"));
    stClient.listDirectory(".");
    if (!stClient.errorString().contains(QStringLiteral("无法读取")) || connections != 1)
    {
        return false;
    }
    stClient.setKnownHostsFile(server.strKnownHosts);
    stClient.listDirectory(".");
    return stClient.errorString().isEmpty() && connections == 2;
}

// 多个实例竞争首次登记，后续切换到严格模式必须能直接复用自动生成的清单。
bool checkAutoTrust(const Server& server)
{
    QTemporaryDir stDir;
    if (!stDir.isValid())
    {
        return false;
    }
    const QString path = stDir.filePath(QStringLiteral("自动/known_hosts"));
    std::vector<std::future<bool>> workers;
    for (int i = 0; i < kWorkers; ++i)
    {
        workers.push_back(std::async(std::launch::async, [&]()
        {
            FileTransferClient stClient;
            configure(stClient, server);
            stClient.setAutoKnownHostsFile(path);
            stClient.listDirectory(".");
            return stClient.errorString().isEmpty();
        }));
    }
    for (auto& worker : workers)
    {
        if (!worker.get())
        {
            return false;
        }
    }

    QFile stFile(path);
    if (!stFile.open(QIODevice::ReadOnly))
    {
        return false;
    }
    const QByteArray entry = stFile.readAll();
    stFile.close();
    if (entry.count('\n') != 1 || entry.count(' ') != 2)
    {
        return false;
    }
    FileTransferClient stClient;
    configure(stClient, server);
    stClient.setKnownHostsFile(path);
    stClient.listDirectory(".");
    if (!stClient.errorString().isEmpty())
    {
        return false;
    }
    // 模拟公钥发生变化，不能覆盖旧记录或复用原会话。
    QByteArray changed = entry;
    const int index = changed.lastIndexOf(' ') + 1;
    changed[index] = changed.at(index) == 'A' ? 'B' : 'A';
    if (!writeFile(path, changed))
    {
        return false;
    }
    stClient.setAutoKnownHostsFile(path);
    stClient.listDirectory(".");
    if (!stClient.errorString().contains(QStringLiteral("主机密钥")) || !matches(path, changed))
    {
        return false;
    }
    stClient.setAutoKnownHostsFile(path + "/blocked");
    stClient.listDirectory(".");
    if (!stClient.errorString().contains(QStringLiteral("清单目录")) || !matches(path, changed))
    {
        return false;
    }
    // 切回严格模式，已存在但未登记目标的清单不能被补写。
    if (!writeFile(path, "# test\n"))
    {
        return false;
    }
    stClient.setKnownHostsFile(path);
    stClient.listDirectory(".");
    if (!stClient.errorString().contains(QStringLiteral("主机密钥")) || !matches(path, "# test\n"))
    {
        return false;
    }
    stClient.setAutoKnownHostsFile(path);
    stClient.listDirectory(".");
    const bool ok = stClient.errorString().isEmpty() && matches(path, "# test\n" + entry);
    qInfo() << "Automatic host verification, concurrent registration, mismatch and strict policy" << ok;
    return ok;
}

// 服务端可以同时支持两种模式，也可以仅支持旧签名。切换后不得复用旧会话。
bool checkModeChange(const Server& server)
{
    using Mode = FileTransferClient::SftpCompatibilityMode;
    FileTransferClient stClient;
    configure(stClient, server);
    int connections = 0;
    QObject::connect(&stClient, &FileTransferClient::connected, [&]() { ++connections; });
    stClient.listDirectory(".");
    if (!stClient.errorString().isEmpty() || connections != 1)
    {
        return false;
    }
    const bool isLegacy = server.strMode == "legacy-rsa";
    stClient.setSftpCompatibilityMode(isLegacy ? Mode::Modern : Mode::LegacyRsa);
    stClient.listDirectory(".");
    const bool isRejected = !stClient.errorString().isEmpty();
    if (isRejected)
    {
        qInfo() << "Mode switch rejected" << stClient.errorString();
        if (!isLegacy || connections != 1 || !stClient.errorString().contains(QStringLiteral("握手")))
        {
            return false;
        }
    }
    else if (connections != 2)
    {
        return false;
    }
    configure(stClient, server);
    stClient.listDirectory(".");
    return stClient.errorString().isEmpty() && connections == (isRejected ? 2 : 3);
}

bool transfer(FileTransferClient& client, const QString& dir, const QString& local,
              const QByteArray& bytes, bool allowRefusal)
{
    const QString part = dir + QStringLiteral("/中文.part");
    const QString final = dir + QStringLiteral("/中文.bin");
    const QString output = local + ".out";
    if (!writeFile(local, {}) || !client.uploadFile(local, part) || !client.rename(part, final)
        || !client.downloadFile(final, output) || !matches(output, {}))
    {
        return false;
    }
    if (!writeFile(local, bytes) || !client.uploadFile(local, part) || !client.fileExists(part))
    {
        return false;
    }
    const bool replaced = client.rename(part, final);
    if (!replaced)
    {
        qInfo() << "Overwrite refused" << client.errorString();
        if (!allowRefusal || !client.fileExists(part) || !client.downloadFile(final, output)
            || !matches(output, {}) || !client.removeFile(final) || !client.rename(part, final))
        {
            return false;
        }
    }
    const auto entries = client.listDirectory(dir);
    if (entries.size() != 1 || entries.first().path != final || entries.first().size != bytes.size()
        || !client.downloadFile(final, output) || !matches(output, bytes))
    {
        return false;
    }
    // 下载失败必须保留原文件，下一次操作应能重新连接。
    if (client.downloadFile(part, output) || client.errorString().isEmpty() || !matches(output, bytes)
        || !client.fileExists(final))
    {
        return false;
    }
    client.close();
    return client.removeFile(final);
}

bool runWorker(const Server& server, int index, bool allowRefusal, bool gbk)
{
    QTemporaryDir stDir;
    FileTransferClient stClient;
    if (!stDir.isValid() || (index == 0 && !checkTimeout(stClient)))
    {
        return false;
    }
    configure(stClient, server);
    if (gbk)
    {
        stClient.setFileNameEncoding(FileTransferClient::GbkFileNameEncoding);
    }
    int connections = 0;
    int completed = 0;
    int transfers = 0;
    QObject::connect(&stClient, &FileTransferClient::connected, [&]() { ++connections; });
    QObject::connect(&stClient, &FileTransferClient::operationFinished, [&](bool, const QString&) { ++completed; });
    QObject::connect(&stClient, &FileTransferClient::progress, [&](qint64 done, qint64 total)
    {
        if (done == kBytes && total == kBytes)
        {
            ++transfers;
        }
    });
    const QString dir = "FTK-" + QUuid::createUuid().toString().mid(1, 36);
    if (!stClient.createDirectory(dir))
    {
        qCritical() << "mkdir" << index << stClient.errorString();
        return false;
    }
    QByteArray bytes(kBytes, Qt::Uninitialized);
    for (int i = 0; i < bytes.size(); ++i)
    {
        bytes[i] = char((i + index) % 256);
    }
    const bool ok = transfer(stClient, dir, stDir.filePath("data"), bytes, allowRefusal);
    if (!ok)
    {
        qCritical() << "Transfer failed" << dir << stClient.errorString();
        // 只清理本次创建的两个文件，不递归删除。
        for (const auto& entry : stClient.listDirectory(dir))
        {
            if ((entry.name == QStringLiteral("中文.part") || entry.name == QStringLiteral("中文.bin"))
                && !stClient.removeFile(entry.path))
            {
                qWarning() << "Cleanup failed" << dir << stClient.errorString();
            }
        }
    }
    const bool cleaned = stClient.removeDirectory(dir);
    qInfo() << "worker" << index << "connections" << connections << "operations" << completed
            << "transfers" << transfers << "cleaned" << cleaned << stClient.errorString();
    // 首次连接、读取不存在的文件后重连、显式关闭后重连。旧服务端拒绝覆盖会额外重连一次。
    const bool reused = (connections == 3 && completed == 13)
        || (allowRefusal && connections == 4 && completed == 17);
    return ok && cleaned && reused && transfers == 2;
}
}

int main(int argc, char **argv)
{
    QCoreApplication stApp(argc, argv);
    QCommandLineParser stParser;
    stParser.addHelpOption();
    stParser.addPositionalArgument("host", QObject::tr("服务器地址"));
    stParser.addPositionalArgument("user", QObject::tr("账号，口令通过标准输入读取"));
    stParser.addPositionalArgument("port", QObject::tr("端口"));
    stParser.addOption({"known-hosts", QObject::tr("当前实例使用的主机公钥清单"), "file"});
    stParser.addOption({"mode", QObject::tr("实例签名策略，modern 或 legacy-rsa"), "mode"});
    stParser.addOption({"gbk", QObject::tr("使用 GBK 文件名")});
    stParser.addOption({"allow-refusal", QObject::tr("允许服务器拒绝同名覆盖")});
    stParser.process(stApp);
    const QStringList args = stParser.positionalArguments();
    const QString mode = stParser.value("mode");
    if (args.size() != 3 || !args.at(2).toUShort() || (!mode.isEmpty() && mode != "modern" && mode != "legacy-rsa")
        || (stParser.isSet("mode") && mode.isEmpty())
        || (stParser.isSet("known-hosts") && stParser.value("known-hosts").isEmpty()))
    {
        stParser.showHelp(2);
    }
    QTextStream stInput(stdin);
    stInput.setCodec("UTF-8");
    const Server stServer = {args.at(0), args.at(1), stInput.readLine(), args.at(2).toUShort(),
                             stParser.value("known-hosts"), mode};
    if (stServer.strPassword.isEmpty() || !checkTrust(stServer) || !checkAutoTrust(stServer)
        || (!mode.isEmpty() && !checkModeChange(stServer)))
    {
        qCritical() << "Missing password or unexpected host verification / mode change result";
        return 1;
    }
    std::vector<std::future<bool>> workers;
    for (int i = 0; i < kWorkers; ++i)
    {
        workers.push_back(std::async(std::launch::async, runWorker, std::cref(stServer), i,
                                     stParser.isSet("allow-refusal"), stParser.isSet("gbk")));
    }
    bool ok = true;
    for (auto& worker : workers)
    {
        ok = worker.get() && ok;
    }
    return ok ? 0 : 1;
}
