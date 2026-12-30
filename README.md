# FileTransferKit

`FileTransferKit` 是一个基于 Qt 的 FTP/SFTP 统一文件传输封装。它把 FTP 和 SFTP 的上传、下载、删除操作封装成同一套同步接口，并支持远程文件名按 `UTF-8` 或 `GBK` 编码传输。

[v0.3.0 发布包](https://github.com/woniu101/FileTransferKit/releases/tag/v0.3.0) 提供 Windows 和 Linux x86_64 的 Qt 5 静态 SDK 及离线源码。工程支持 qmake 和 CMake。

从 v0.2 升级时，FTP 仍使用 QFtp，SFTP 后端改为 libssh2 和 OpenSSL。请同时替换头文件、静态库和 pri 文件，移除旧 QSsh 链接并全量重编译调用方。SFTP 默认采用 Modern 和严格主机校验，首次自动登记需显式调用 setAutoKnownHostsFile。

## 功能特性

- 统一 FTP/SFTP 调用接口。
- 支持上传、下载、删除文件，以及远程目录列表、创建、删除、重命名和存在判断。
- 支持远程文件名编码：
  - `UTF-8`
  - `GBK`
  - 自定义 `QTextCodec` 名称。
- 同步 `bool` 返回，失败原因通过 `errorString()` 获取。
- 支持进度、连接成功、操作完成信号。
- 可编译为静态库，方便其他项目只包含头文件并链接库文件使用。
- 内置命令行测试程序 `filetransferclienttest`。

## 目录结构

```text
FileTransferKit
├── 3rdparty
│   ├── qftp              # Qt 旧版 QFtp 源码，用于 FTP
│   └── Sftp              # libssh2 头文件、静态依赖和许可证
├── examples
│   └── filetransferclienttest
├── src
│   ├── FileTransferClient.h
│   ├── FileTransferClient.cpp
│   └── SftpSession.cpp
├── scripts
├── tests
├── CMakeLists.txt
├── FileTransferKit.pro
├── FileTransferKit.pri
└── FileTransferKitSources.pri
```

## SFTP 部署前配置

在要求预置公钥的严格模式下，首次连接前从服务器管理员处获取并核对服务器公钥，按 OpenSSH known_hosts 格式保存。端口 22 使用主机名或 IP，其他端口使用 `[host]:port`。双地址部署时分别登记。请使用只包含已核对公钥的独立清单，账号口令不要写入工程或发布包。

自动模式无需手工预置文件。首次连接时无法独立识别冒充者，请在可信网络中完成首次登记。以下示例不需要环境变量。

```cpp
using Mode = FileTransferClient::SftpCompatibilityMode;
FileTransferClient stClient;
stClient.setConnectionInfo(FileTransferClient::Sftp, strHost, nPort, strUser, strPassword);
stClient.setSftpCompatibilityMode(bLegacyServer ? Mode::LegacyRsa : Mode::Modern);
stClient.setAutoKnownHostsFile(QDir(QCoreApplication::applicationDirPath()).filePath("Config/known_hosts"));
if (!stClient.uploadFile(strLocalPath, strRemotePath))
{
    qWarning() << stClient.errorString();
}
```

| 设置 | 行为 |
| --- | --- |
| `Modern` | 允许 Ed25519、ECDSA、RSA-SHA2。显式选择后，旧环境变量不能再放宽这个实例的策略 |
| `LegacyRsa` | 仅给确需兼容的设备使用。在现代算法之后追加 ssh-rsa，服务端升级后应改回 Modern |
| `setAutoKnownHostsFile(path)` | 指定可写清单路径。首次按地址和端口自动登记，公钥变化或无法持久化时在发送口令前拒绝连接。可直接复用已有 OpenSSH 清单 |
| `setKnownHostsFile(path)` | 建议传入绝对路径。显式路径无法读取、清单含不支持的标记或公钥未匹配时，认证前终止连接，不尝试其他文件 |

- 旧调用方未设置模式时，默认使用 Modern。为兼容已有部署，仍读取 `FTK_SFTP_LEGACY_RSA_ENDPOINTS` 中逐个列出的 `host:port`，多项用逗号分隔。显式模式属于当前实例，切换地址时仍然有效。若主备策略不同，分别创建客户端或每次切换地址时同时设置对应模式。
- 两种清单设置以后一次调用为准。自动模式以文件锁及原子替换保护并发登记，需保留清单，服务器更换公钥后由管理员核对并更新对应条目。未设置清单或传入空字符串时，优先读取 `FTK_SFTP_KNOWN_HOSTS`，未指定则使用当前用户的 `~/.ssh/known_hosts`。两个设置互相独立。
- 改变策略或清单路径会释放旧的 SFTP 会话，下次操作重新握手。若在同步信号回调中修改，当前操作结束后释放。同路径清单内容更新后需主动调用 `close()` 再连接。
- 每次新握手并验证公钥成功后，Qt 信息日志记录地址、端口和实际主机签名算法。口令认证及 SFTP 初始化成功后才发出 `connected()`。

FTP 默认端口 21，SFTP 默认端口 22。测试程序兼容原参数，也支持把密码参数写为 `-`，从标准输入接收一行 UTF-8 口令，避免出现在命令行参数中。

## API 用法

头文件：

```cpp
#include "FileTransferClient.h"
```

上传文件示例：

```cpp
FileTransferClient client;
client.setConnectionInfo(
    FileTransferClient::Sftp,
    "sftp-gbk.example.com",
    22,
    "your_user",
    "your_password"
);
client.setFileNameEncoding(FileTransferClient::GbkFileNameEncoding);

if (!client.uploadFile("D:/test/中文.txt", "中文.txt")) {
    qWarning() << client.errorString();
}
```

可用接口：

```cpp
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
```

目录条目结构：

```cpp
struct FileTransferEntry {
    QString name;
    QString path;
    bool isDirectory;
    qint64 size; // 未提供大小时为 -1
};
```

目录管理示例：

```cpp
if (!client.createDirectory("upload")) {
    qWarning() << client.errorString();
}

const QList<FileTransferEntry> entries = client.listDirectory("upload");
if (!client.errorString().isEmpty()) {
    qWarning() << client.errorString();
}

if (client.fileExists("upload/report.txt")) {
    client.rename("upload/report.txt", "upload/report-old.txt");
}
```

连接配置：

```cpp
enum Protocol {
    Ftp,
    Sftp
};

enum FileNameEncoding {
    Utf8FileNameEncoding,
    GbkFileNameEncoding
};

void setConnectionInfo(
    Protocol protocol,
    const QString &host,
    quint16 port,
    const QString &userName,
    const QString &password
);

void setFileNameEncoding(FileNameEncoding encoding);
void setFileNameCodecName(const QByteArray &codecName);
void setTimeoutMs(int timeoutMs);
```

信号：

```cpp
void progress(qint64 done, qint64 total);
void connected();
void operationFinished(bool ok, const QString &error);
```

路径规则：

- `localPath` 是本地文件完整路径或当前进程工作目录下的相对路径。
- `remotePath` 是服务端上的完整远程路径或相对路径。
- 不自动拼接文件名，调用方传什么远程路径，就上传到什么远程路径。
- 上传默认覆盖已有文件。

## 测试程序

测试程序位置：

```text
bin/filetransferclienttest
bin/filetransferclienttest.exe
```

参数格式：

```text
filetransferclienttest <ftp|sftp> <host> <user> <password> <utf8|gbk> <local-file> <remote-file> [port] [--remove]
filetransferclienttest manage <ftp|sftp> <host> <user> <password> <utf8|gbk> <local-file> <remote-directory> [port]
filetransferclienttest cleanup <ftp|sftp> <host> <user> <password> <utf8|gbk> <remote-directory> [port]
```

参数说明：

| 参数 | 说明 |
| --- | --- |
| `<ftp|sftp>` | 使用 FTP 或 SFTP |
| `<host>` | 服务端 IP 或域名 |
| `<user>` | 用户名 |
| `<password>` | 密码 |
| `<utf8|gbk>` | 远程文件名编码 |
| `<local-file>` | 本地待上传文件 |
| `<remote-file>` | 上传后的远程文件路径或文件名 |
| `[port]` | 可选端口；FTP 默认 `21`，SFTP 默认 `22` |
| `[--remove]` | 可选；上传并下载校验成功后删除远程文件 |

测试程序执行流程：

1. 上传 `<local-file>` 到 `<remote-file>`。
2. 再把 `<remote-file>` 下载到本地临时目录。
3. 比较下载文件和本地源文件内容是否一致。
4. 默认保留远程文件，方便测试者到服务端确认。
5. 如果传入 `--remove`，校验成功后删除远程文件。

`manage` 模式用于回归测试 v0.2 的远程文件管理接口。它会在指定的空目录中依次执行：

1. 创建目录并验证空目录列表。
2. 上传一个中文文件名的测试文件。
3. 列出目录并检查文件存在。
4. 重命名文件，再次检查文件存在。
5. 删除文件和目录。

测试成功后会自动清理创建的远程目录和文件。`remote-directory` 必须是一个不存在的目录。

`cleanup` 模式用于删除指定测试目录下的一级文件及目录本身，不会递归删除子目录。

成功输出示例：

```text
Uploading...
Progress: 0/5780
Progress: 5780/5780
Downloading...
Progress: 0/5780
Progress: 5780/5780
Remote file kept: 测试2.txt
OK: 测试2.txt
```

## 测试命令示例

Windows 示例：

```bat
bin\filetransferclienttest.exe ftp ftp.example.com your_user your_password gbk README.md 统一封装_ftp_gbk.txt
bin\filetransferclienttest.exe sftp sftp-gbk.example.com your_user your_password gbk README.md 统一封装_sftp_gbk.txt
bin\filetransferclienttest.exe sftp sftp-utf8.example.com your_user your_password utf8 README.md 统一封装_sftp_utf8.txt
```

Linux 示例：

```sh
./bin/filetransferclienttest ftp ftp.example.com your_user your_password gbk README.md 统一封装_ftp_gbk.txt
./bin/filetransferclienttest sftp sftp-gbk.example.com your_user your_password gbk README.md 统一封装_sftp_gbk.txt
./bin/filetransferclienttest sftp sftp-utf8.example.com your_user your_password utf8 README.md 统一封装_sftp_utf8.txt
```

目录管理回归测试：

```sh
./bin/filetransferclienttest manage ftp ftp.example.com your_user your_password gbk README.md ftk_manage_ftp
./bin/filetransferclienttest manage sftp sftp-gbk.example.com your_user your_password gbk README.md ftk_manage_sftp_gbk
./bin/filetransferclienttest manage sftp sftp-utf8.example.com your_user your_password utf8 README.md 测试目录_sftp_utf8
```

指定端口示例：

```sh
./bin/filetransferclienttest sftp sftp-gbk.example.com your_user your_password gbk 测试.txt 测试2.txt 2222
```

测试完成后删除远程文件：

```sh
./bin/filetransferclienttest ftp ftp.example.com your_user your_password gbk 测试.txt 测试2.txt --remove
```

指定端口并删除远程文件：

```sh
./bin/filetransferclienttest sftp sftp-gbk.example.com your_user your_password gbk 测试.txt 测试2.txt 2222 --remove
```

## Linux 构建与接入

源码工程包含 Linux x86_64 的静态依赖。Qt 使用 Core、Network 两个模块。以下命令在工程根目录运行，先把 Qt 5 的 qmake 所在目录加入 PATH。

```sh
mkdir -p build/ModernQt build/ModernTests
(cd build/ModernQt && qmake ../../FileTransferKit.pro CONFIG+=release && make -j4)
(cd build/ModernTests && qmake ../../tests/SftpRegression.pro CONFIG+=release && make -j4)
```

也可用 CMake 3.10 及以上版本。两个构建系统都输出到根目录的 lib 和 bin，请分开构建。

```sh
mkdir -p build/ModernCMake
cd build/ModernCMake
cmake -DCMAKE_PREFIX_PATH="$(qmake -query QT_INSTALL_PREFIX)" -DCMAKE_BUILD_TYPE=Release ../..
cmake --build . -- -j4
cmake --build . --target SftpRegression -- -j4
```

使用静态 SDK 时保留目录结构，重新编译调用方。FileTransferClient 保留原有方法、枚举和信号，新增两个可选设置方法和一个枚举。私有成员已经改变，旧头文件和新静态库不能混用。最终链接需要 FileTransferKit、libssh2、libcrypto，以下 pri 会带入依赖。

```qmake
FILETRANSFERKIT_ROOT = $$PWD/../FileTransferKit
include($$FILETRANSFERKIT_ROOT/FileTransferKit.pri)
```

要将源文件直接编入 qmake 项目，改用 `FileTransferKitSources.pri`。用 CMake 从源码集成时可使用以下配置。

```cmake
find_package(Qt5 REQUIRED COMPONENTS Core Network)
add_subdirectory(../FileTransferKit FileTransferKitBuild EXCLUDE_FROM_ALL)
target_link_libraries(myapp PRIVATE FileTransferKit)
```

### 生成本地验证包

使用上面的 qmake 构建目录和 Qt 5.12.8 Linux x86_64 环境，运行 `bash scripts/PackageSftpLinux.sh`。若 PATH 中有多个版本，通过 QMAKE 指定 qmake 的完整路径。生成的两个压缩包与 SftpChecksums.txt 位于 dist 下。

- FileTransferKit-linux-x86_64-sdk.tar.gz 提供 qmake 静态库接入文件，应用仍需自行提供 Qt。
- SftpCheck-linux-x86_64.tar.gz 用于内部验证，包含测试程序、Qt Core、Network 和 ICU。解压后用 `./SftpCheck/Run.sh` 代替下文的 `./build/ModernTests/SftpRegression`。主机清单及口令由运行环境提供。正式分发前需要核对各依赖的许可和分发要求。

### 离线重建依赖

常规构建不需要下载。重新编译第三方库时，准备 Linux x86_64、GCC、make、Perl 和 CMake 3.18 以上版本。把以下两个源码包存入 `dist/SftpSources/`，也可把缓存目录作为脚本第一个参数。脚本校验 SHA-256，构建目录位于 build 下，不写系统目录。

- [OpenSSL 3.5.10](https://github.com/openssl/openssl/releases/download/openssl-3.5.10/openssl-3.5.10.tar.gz) 保存为 `openssl-3.5.10.tar.gz`。
- [libssh2 固定提交](https://codeload.github.com/libssh2/libssh2/tar.gz/a9fdbce806e0e8d1f117e9aaf4458902988b6860) 保存为 `libssh2-a9fdbce806e0e8d1f117e9aaf4458902988b6860.tar.gz`。头文件版本为 1.11.2_DEV，属于开发快照。生产发布前复核上游正式版和变更。

```sh
CMAKE=/path/to/cmake JOBS=4 bash scripts/BuildSftpLinux.sh
```

### Windows

Windows x64 Release 离线编译和回归请参阅 [Windows.md](Windows.md)。在 x64 Native Tools 命令行设置 QTDIR 后执行 `scripts\BuildWindows.bat`。Windows 预编译 SDK 使用 VS 2019、Qt 5.9.0 msvc2015_64 和动态 CRT（/MD）。

## 回归测试

`SftpRegression` 使用登录目录下新建的随机目录，不要将它指向没有测试授权的服务器。先确认主机公钥，口令由标准输入读取。以下示例在 Bash 中运行。

```bash
read -rs -p 'SFTP password: ' password
printf '\n'
printf '%s\n' "$password" | ./build/ModernTests/SftpRegression sftp.example.com your_user 22 \
    --mode modern --known-hosts "$HOME/.ssh/known_hosts"
unset password
```

使用 `--mode modern` 或 `--mode legacy-rsa` 指定实例策略。`--known-hosts` 可独立指定公钥文件。不传这两个参数时沿用已有的环境变量和默认值。显式选择模式时会测试切换策略及恢复，旧服务器测试期间切到 Modern 出现预期的握手拒绝时会打印 Mode switch rejected。

默认要求直接重命名覆盖成功。`--allow-refusal` 允许旧服务拒绝覆盖，测试会先检查旧内容和临时文件仍在，再删除本次测试的旧文件并重命名。`--gbk` 使用 GBK 编码远端中文文件名。上述参数只影响测试程序。

| 场景 | 本轮结果 |
| --- | --- |
| Windows x64、VS 2019、Qt 5.9.0 | 静态 SDK 打包成功，FTP 回环 21 项通过 |
| Ubuntu 18.04 x86_64、Qt 5.12.8 | qmake、CMake 编译通过，FTP 回环 21 项通过 |
| 银河麒麟高级服务器版 V10 x86_64 | FTP 回环 21 项通过，覆盖 UTF-8、GBK 及混合列表编码 |
| Ubuntu 客户端访问麒麟服务器版 V10 默认 SSH | UTF-8、GBK 各 4 路并发通过，支持直接覆盖。GBK 仅验证文件名字节往返 |
| 麒麟服务器版 V10 x86_64、glibc 2.28 | 随包提供 Qt 与 ICU，本机 4 路并发通过 |
| 旧 WeOnlyDo 服务 | 逐端点启用旧签名后 UTF-8 并发通过，普通 rename 成功，直接覆盖返回远端状态码 5 |
| 实例隔离 | 同进程 5 个客户端并发验证。麒麟两种模式都协商 ssh-ed25519，旧设备仅兼容模式协商 ssh-rsa，错误主机清单被拒绝 |
| 故障恢复 | 空清单及缺失文件拒绝登录，恢复正确清单后重新握手，本机模拟握手超时约 350 ms，下一次操作恢复，下载不存在的文件保留本地原内容 |

每个工作线程分别校验空文件、1 MiB + 37 字节的分块读写、目录与大小、存在判断、进度和完成信号、会话复用、显式关闭后重连和清理。使用外部上传适配器的源码副本额外验证了首地址不可用、备用地址上传、临时名发布、同名替换和下载内容。未进行长期压力测试或完整业务回放。

## 会话和文件语义

- 同步接口在工作线程调用，单个实例只在所属线程串行使用。并发任务各自创建实例。连接成功时发出 connected，复用连接时不重复发出。
- SFTP 使用口令认证，复用已建立的连接。主动关闭、变更连接信息或传输失败后，下次调用重连。超时设置覆盖连接和分块操作，默认 300000 毫秒。发生超时不会自动重放上传、删除、重命名。
- 上传直接写入指定路径。若消费者不能看到半包，先上传同目录临时文件，确认长度后调用 rename。优先使用服务端的 posix-rename 扩展，不支持时使用普通重命名。库不会自动删除已有目标。旧服务器的删除再改名存在短暂无目标的窗口，调用方要保留本地队列直到发布成功。
- SFTP 下载通过 QSaveFile 提交，失败时保留原有本地文件。
- FTP 继续使用 QFtp，保持原文件名转换和连接复用方式。

## 注意事项

- 如果服务端文件名编码是 GBK，测试程序和业务代码都要选择 `gbk` / `GbkFileNameEncoding`。
- 如果服务端文件名编码是 UTF-8，选择 `utf8` / `Utf8FileNameEncoding`。
- 远程路径是否支持中文，最终取决于服务端实际使用的文件名编码和操作系统配置。
- `listDirectory()` 成功但目录为空时，返回空列表且 `errorString()` 为空；列表失败时也会返回空列表，但 `errorString()` 会包含错误原因。
- `fileExists()` 通过列出父目录后匹配文件名实现，以兼容部分不支持 SFTP `LSTAT` 的服务端。
- 某些 FTP 服务端会用 UTF-8 返回 `LIST` 结果，即使命令参数采用 GBK。本库会优先识别有效 UTF-8 列表响应，再回退到配置的文件名编码。
- Windows 命令行显示中文可能受代码页影响，但不代表传输失败，以测试程序最终的 `OK` 结果为准。
