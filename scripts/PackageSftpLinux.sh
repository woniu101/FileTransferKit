#!/usr/bin/env bash
# 从当前工程的构建结果组装开发包和离线验证包，排除现场账号及主机清单。
set -euo pipefail
cd "$(dirname "$0")/.."
qtlibs=$("${QMAKE:-qmake}" -query QT_INSTALL_LIBS)
mkdir -p dist build
stage=$(mktemp -d "$PWD/build/Package.XXXXXXXX")
sdk="$stage/FileTransferKit"
kit="$stage/SftpCheck"
mkdir -p "$sdk"/{lib,src,3rdparty} "$kit"/{lib,Licenses}
cp FileTransferKit.pri SftpDependencies.pri README.md "$sdk/"
cp src/FileTransferClient.h "$sdk/src/"
cp lib/libFileTransferKit.a "$sdk/lib/"
mkdir -p "$sdk/3rdparty/Sftp"
cp -R 3rdparty/Sftp/{LICENSE-*,include,linux-x86_64} "$sdk/3rdparty/Sftp/"
cp bin/filetransferclienttest build/ModernTests/SftpRegression README.md "$kit/"
cp 3rdparty/Sftp/LICENSE-* "$kit/Licenses/"
cp -L "$qtlibs"/{libQt5Core.so.5,libQt5Network.so.5,libicudata.so.56,libicui18n.so.56,libicuuc.so.56} "$kit/lib/"
cat > "$kit/Run.sh" <<'RUN'
#!/usr/bin/env bash
set -eu
root=$(cd "$(dirname "$0")" && pwd)
export LD_LIBRARY_PATH="$root/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
exec "$root/SftpRegression" "$@"
RUN
chmod +x "$kit/Run.sh"
tar -C "$stage" -czf dist/FileTransferKit-linux-x86_64-sdk.tar.gz FileTransferKit
tar -C "$stage" -czf dist/SftpCheck-linux-x86_64.tar.gz SftpCheck
(cd dist && sha256sum FileTransferKit-linux-x86_64-sdk.tar.gz SftpCheck-linux-x86_64.tar.gz > SftpChecksums.txt)
echo "$stage"
