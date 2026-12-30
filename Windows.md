# Windows x64 离线构建与验证

Windows x64 参考环境为 VS 2019、Qt 5.9.0 msvc2015_64、Python 3.10.18。建议解压到 D:\FTK，工程根目录应能看到 FileTransferKit.pro。
路径使用短英文目录，不含空格。脚本不联网、不安装系统软件，仅构建 Release。

## 1. 本机工具

- Visual Studio 2019 或 2022 的 C++ 桌面开发工具、Windows SDK。打开对应的 **x64 Native Tools Command Prompt**。
- Qt 5 MSVC x64，预编译 SDK 使用 Qt 5.9.0。不要混用 MinGW、32 位或 Debug。
- PATH 中需有 CMake 3.20 或更高、Windows tar.exe、原生 Strawberry Perl 64 位、Python 3.8 至 3.11 的 python.exe。
- 包已带 OpenSSL、libssh2 源码和 pyftpdlib 1.5.9 测试模块及许可证。无需 pip、NASM 或单独的 FTP 服务。没有包含编译器、Qt、Perl、Python 安装程序。
- 从 Git 获取工程后可直接执行 BuildQtWindows.bat 使用预编译依赖。重建依赖时请从离线源码包复制 dist/SftpSources。脚本校验两个压缩包的 SHA256。

## 2. 一键构建

在上述开发命令行运行，按实际安装路径修改 QTDIR。它应指向包含 bin\qmake.exe 的目录。

```bat
cd /d D:\FTK
set "QTDIR=C:\Qt\5.12.8\msvc2017_64"
scripts\BuildWindows.bat
```

查看根目录 BuildWindows.log，末尾应有 ALL PASS 21、SDK 路径及 OK。每次运行重写该日志。
脚本使用新建的 build 子目录，不会复用旧 Makefile。构建 OpenSSL 禁用汇编，在校验后只修改解压副本的 CRT 配置为 /MD。
libssh2 使用相同 OpenSSL 后端。默认采用 Modern，旧服务器按目标显式启用兼容模式。
脚本分别使用 qmake、nmake 构建静态库和测试程序，自动执行回环 FTP，最后生成开发 SDK。SFTP 单独执行。

| 产物 | 位置 |
|---|---|
| 后端依赖 | 3rdparty/Sftp/windows-x86_64/lib 下的 libcrypto.lib、libssh2.lib |
| 客户端 | lib/FileTransferKit.lib |
| 通用测试及 SFTP 回归 | bin/filetransferclienttest.exe、bin/SftpRegression.exe |
| 静态开发 SDK | dist/FileTransferKit-windows-x86_64-release.zip |

SDK 用于已有 MSVC x64 Qt5 Release 工程，通过 FileTransferKit.pri 集成。保留三个静态库及目录结构。SDK 不含运行时 Qt DLL 或测试程序。
如需分步排错，依次执行以下命令。依赖已编译时可从第二步继续。

```bat
scripts\BuildSftpWindows.bat
scripts\BuildQtWindows.bat
scripts\TestFtpWindows.bat
scripts\PackageSftpWindows.bat
```

## 3. 测试范围

FTP 服务只监听 127.0.0.1 的随机端口，使用随机凭据和临时目录。三组命令编码和列表编码分别为 UTF-8/UTF-8、GBK/GBK、GBK/UTF-8。
每组覆盖中文目录和文件管理、重命名、空文件、1 MiB 加 37 字节的二进制文件和四进程并发传输，核对服务端文件哈希、客户端下载内容及目录清理。

SFTP 需要可访问的测试服务器。使用允许在登录目录创建和删除测试子目录的专用账号。
先从管理员获取已核验的 OpenSSH known_hosts，确保地址和端口与连接参数一致。测试脚本会隐藏输入口令，不要在命令行写密码。
以下是两种独立场景，按现场修改账号、路径、地址和端口。旧服务器才使用第二行。

```bat
scripts\TestSftpWindows.bat --host sftp.example.com --port 22 --user TEST_USER --known-hosts D:\Keys\known_hosts
scripts\TestSftpWindows.bat --host legacy.example.com --port 22 --user TEST_USER --known-hosts D:\Keys\known_hosts --mode legacy-rsa --allow-refusal
```

可加 --gbk 验证 GBK 文件名字节往返。--allow-refusal 用于允许服务器拒绝同名替换。
SFTP 回归会在远端新建 FTK- 开头的随机目录，覆盖四线程、主机清单、超时重连、传输和重命名。
异常中断时请检查本次测试遗留的目录。不要使用生产账号。该测试不包含在一键构建中。
如需反馈编译问题，提供 BuildWindows.log、Qt 版本、MSVC 版本，注意脱敏。不要回传用户口令或私钥。
