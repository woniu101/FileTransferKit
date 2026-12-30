"""在 MSVC x64 开发命令行构建离线依赖、Qt 测试程序和 SDK。"""
import argparse
import getpass
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import platform
import zipfile

ROOT = Path(__file__).resolve().parents[1]
SDK = ROOT / '3rdparty/Sftp'
LIB = SDK / 'windows-x86_64/lib'
CACHE = ROOT / 'dist/SftpSources'
SSL = 'openssl-3.5.10'
SSH = 'libssh2-a9fdbce806e0e8d1f117e9aaf4458902988b6860'
HASHES = {
    SSL: '809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03',
    SSH: '5cf914e86a5099a86f6627114a3098706bb0c8d6f64cc78349af9d1431bcb3fb'
}


def require(ok, reason):
    if not ok:
        raise RuntimeError(reason)


def run(*args, cwd=ROOT, **kw):
    print('>', subprocess.list2cmdline(list(map(str, args))), flush=True)
    subprocess.run(list(map(str, args)), cwd=cwd, check=True, **kw)


def verify():
    for name, expected in HASHES.items():
        path = CACHE / (name + '.tar.gz')
        require(hashlib.sha256(path.read_bytes()).hexdigest() == expected, 'Bad SHA256: ' + str(path))
        print('SHA256 OK', name)


def workspace():
    build = ROOT / 'build'
    build.mkdir(exist_ok=True)
    return Path(tempfile.mkdtemp(prefix='win-', dir=build))


def check_msvc():
    for tool in ('cl', 'nmake', 'dumpbin'):
        require(shutil.which(tool), 'Use x64 Native Tools Command Prompt: missing ' + tool)
    require(os.getenv('VSCMD_ARG_TGT_ARCH', '').lower() in ('x64', 'amd64'), 'Expected MSVC x64')
    require(re.fullmatch(r'[A-Za-z]:[\\a-zA-Z0-9_.-]+', str(ROOT)), 'Extract to a short path like D:\\FTK')


def build_deps():
    verify()
    for tool in ('perl', 'cmake', 'tar'):
        require(shutil.which(tool), 'Missing ' + tool)
    work = workspace()
    print('Build directory:', work)
    for name in HASHES:
        run('tar', '-xzf', CACHE / (name + '.tar.gz'), cwd=work)
    ssl = work / SSL
    crypto = ssl / 'libcrypto.lib'
    # 在临时副本中让静态 OpenSSL 与 MSVC 版 Qt Release 共用动态 CRT。
    conf = ssl / 'Configurations/10-main.conf'
    source = conf.read_bytes()
    require(source.count(b'"/MT /Zl"') == 1, 'Unexpected OpenSSL CRT flags')
    conf.write_bytes(source.replace(b'"/MT /Zl"', b'"/MD"'))
    require('MSWin32' in subprocess.check_output(['perl', '-e', 'print $^O']).decode(),
            'Use native Strawberry Perl, not MSYS or Cygwin')
    run('perl', 'Configure', 'VC-WIN64A', 'no-shared', 'no-tests', 'no-module', 'no-engine',
        'no-autoload-config', 'no-asm', '--prefix=' + str(work / 'local'), cwd=ssl)
    require(b'/MD' in (ssl / 'makefile').read_bytes(), 'OpenSSL Makefile does not use /MD')
    run('nmake', '/NOLOGO', 'build_generated', cwd=ssl)
    run('nmake', '/NOLOGO', 'libcrypto.lib', cwd=ssl)
    require(crypto.is_file(), 'Missing libcrypto.lib')
    out = work / 'ssh'
    # 固定 FindOpenSSL 的 MSVC 查找变量，避免链接另一套系统 OpenSSL。
    run('cmake', '-S', work / SSH, '-B', out, '-G', 'NMake Makefiles',
        '-DCMAKE_BUILD_TYPE=Release', '-DBUILD_SHARED_LIBS=OFF', '-DBUILD_STATIC_LIBS=ON',
        '-DBUILD_TESTING=OFF', '-DBUILD_EXAMPLES=OFF', '-DLIBSSH2_BUILD_DOCS=OFF',
        '-DCMAKE_C_FLAGS=/DLIBSSH2_RSA_SHA1_ENABLE', '-DCRYPTO_BACKEND=OpenSSL',
        '-DOPENSSL_USE_STATIC_LIBS=ON', '-DCMAKE_DISABLE_FIND_PACKAGE_ZLIB=TRUE',
        '-DOPENSSL_INCLUDE_DIR:PATH=' + (ssl / 'include').as_posix(),
        '-DOPENSSL_CRYPTO_LIBRARY:FILEPATH=' + crypto.as_posix(),
        '-DLIB_EAY_RELEASE:FILEPATH=' + crypto.as_posix(),
        '-DLIB_EAY_DEBUG:FILEPATH=' + crypto.as_posix())
    run('cmake', '--build', out)
    libs = [crypto, out / 'src/libssh2.lib']
    for lib in libs:
        require(lib.is_file(), 'Missing ' + str(lib))
        flags = subprocess.check_output(['dumpbin', '/directives', str(lib)]).upper()
        require(b'MSVCRT' in flags and b'LIBCMT' not in flags, 'Expected /MD: ' + str(lib))
    LIB.mkdir(parents=True, exist_ok=True)
    for lib in libs:
        shutil.copy2(lib, LIB)


def qt_bin():
    qt = os.getenv('QTDIR')
    qmake = str(Path(qt) / 'bin/qmake.exe') if qt else shutil.which('qmake')
    require(qmake and Path(qmake).is_file(), 'Set QTDIR to the Qt 5 MSVC x64 kit directory')
    def query(key):
        return subprocess.check_output([qmake, '-query', key], text=True).strip()
    version = query('QT_VERSION')
    require(version.startswith('5.') and 'msvc' in query('QMAKE_XSPEC'), 'Qt 5 MSVC required')
    folder = Path(query('QT_INSTALL_BINS'))
    os.environ['PATH'] = str(folder) + os.pathsep + os.environ['PATH']
    print('Using Qt', version, folder)
    return folder


def build_qt():
    qt = qt_bin()
    for name in ('libssh2.lib', 'libcrypto.lib'):
        require((LIB / name).is_file(), 'Run BuildSftpWindows.bat first')
    work = workspace()
    for project in ('src/FileTransferKitLib.pro', 'examples/filetransferclienttest/filetransferclienttest.pro',
                    'tests/SftpRegression.pro'):
        sub = work / Path(project).stem
        sub.mkdir()
        options = ['CONFIG+=release', 'CONFIG-=debug', 'CONFIG-=debug_and_release', 'CONFIG-=build_all']
        if project.startswith('tests/'):
            options.append('DESTDIR=' + (ROOT / 'bin').as_posix())
        run(qt / 'qmake.exe', ROOT / project, *options, cwd=sub)
        run('nmake', '/NOLOGO', cwd=sub)
    run(ROOT / 'bin/SftpRegression.exe', '--help')
    for item in ['lib/FileTransferKit.lib', 'bin/filetransferclienttest.exe', 'bin/SftpRegression.exe']:
        require((ROOT / item).is_file(), 'Missing output: ' + item)


def package():
    dest = ROOT / 'dist/FileTransferKit-windows-x86_64-release.zip'
    dest.parent.mkdir(exist_ok=True)
    files = ['lib/FileTransferKit.lib', 'src/FileTransferClient.h', 'FileTransferKit.pri',
             'SftpDependencies.pri', 'README.md', 'Windows.md', '3rdparty/Sftp/LICENSE-libssh2',
             '3rdparty/Sftp/LICENSE-OpenSSL', '3rdparty/Sftp/windows-x86_64/lib/libcrypto.lib',
             '3rdparty/Sftp/windows-x86_64/lib/libssh2.lib']
    files += [p.relative_to(ROOT).as_posix() for p in (SDK / 'include').glob('*.h')]
    for item in files:
        require((ROOT / item).is_file(), 'Missing ' + item)
    with zipfile.ZipFile(dest, 'w', zipfile.ZIP_DEFLATED) as archive:
        for item in files:
            archive.write(ROOT / item, 'FileTransferKit/' + item)
    print('SDK', dest, hashlib.sha256(dest.read_bytes()).hexdigest())


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('action', choices=['all', 'deps', 'qt', 'verify', 'package', 'ftp', 'sftp'])
    parser.add_argument('--host')
    parser.add_argument('--user')
    parser.add_argument('--port', type=int, default=22)
    parser.add_argument('--known-hosts', type=Path)
    parser.add_argument('--mode', choices=['modern', 'legacy-rsa'], default='modern')
    parser.add_argument('--gbk', action='store_true')
    parser.add_argument('--allow-refusal', action='store_true')
    args = parser.parse_args()
    print('Python', platform.python_version())
    if args.action == 'verify':
        verify()
        return
    if args.action in ('all', 'deps', 'qt'):
        check_msvc()
    if args.action == 'all':
        qt_bin()
    if args.action in ('all', 'deps'):
        build_deps()
    if args.action in ('all', 'qt'):
        build_qt()
    if args.action in ('ftp', 'sftp'):
        qt_bin()
    if args.action in ('all', 'ftp'):
        run(sys.executable, '-B', ROOT / 'tests/FtpLoopback.py')
    if args.action in ('all', 'package'):
        package()
    if args.action == 'sftp':
        require(args.host and args.user and 0 < args.port < 65536 and args.known_hosts
                and args.known_hosts.is_file(), 'Specify --host --user --known-hosts and a valid --port')
        cmd = [ROOT / 'bin/SftpRegression.exe', '--known-hosts', args.known_hosts.resolve(),
               '--mode', args.mode]
        if args.gbk:
            cmd.append('--gbk')
        if args.allow_refusal:
            cmd.append('--allow-refusal')
        password = getpass.getpass('SFTP password: ')
        run(*cmd, '--', args.host, args.user, args.port, input=(password + '\n').encode('utf8'))


if __name__ == '__main__':
    try:
        main()
    except (RuntimeError, OSError, subprocess.CalledProcessError) as error:
        sys.exit('FAILED: ' + str(error))
    print('OK')
