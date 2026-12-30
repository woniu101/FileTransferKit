#!/usr/bin/env bash
# 从离线源码包重建 Linux x86_64 静态依赖，不安装到系统目录。
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
cache=$(cd "${1:-$root/dist/SftpSources}" && pwd)
dest="$root/3rdparty/Sftp"
cmake_bin=${CMAKE:-cmake}
jobs=${JOBS:-4}
openssl=openssl-3.5.10
ssh=libssh2-a9fdbce806e0e8d1f117e9aaf4458902988b6860
[[ $(uname -sm) == 'Linux x86_64' ]] || { echo "需要 Linux x86_64" >&2; exit 1; }
(
    cd "$cache"
    sha256sum --check <<SUM
809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03  $openssl.tar.gz
5cf914e86a5099a86f6627114a3098706bb0c8d6f64cc78349af9d1431bcb3fb  $ssh.tar.gz
SUM
)
mkdir -p "$root/build"
work=$(mktemp -d "$root/build/Sftp.XXXXXXXX")
echo "构建目录 $work"
tar -xzf "$cache/$openssl.tar.gz" -C "$work"
tar -xzf "$cache/$ssh.tar.gz" -C "$work"
(
    cd "$work/$openssl"
    ./Configure linux-x86_64 -fPIC no-shared no-tests no-module no-autoload-config no-engine \
        --prefix=/usr/local --libdir=lib
    make -j"$jobs" build_generated
    make -j"$jobs" libcrypto.a
)
# 可选旧服务器签名支持仅编入依赖，具体启用范围由 SftpSession 按端点控制。
"$cmake_bin" -S "$work/$ssh" -B "$work/ssh-build" \
    -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON -DBUILD_TESTING=OFF -DBUILD_EXAMPLES=OFF \
    -DLIBSSH2_BUILD_DOCS=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_FLAGS=-DLIBSSH2_RSA_SHA1_ENABLE -DCRYPTO_BACKEND=OpenSSL -DOPENSSL_USE_STATIC_LIBS=ON \
    -DOPENSSL_INCLUDE_DIR="$work/$openssl/include" -DOPENSSL_CRYPTO_LIBRARY="$work/$openssl/libcrypto.a" \
    -DCMAKE_DISABLE_FIND_PACKAGE_ZLIB=TRUE
"$cmake_bin" --build "$work/ssh-build" -j "$jobs"
mkdir -p "$dest/linux-x86_64/lib" "$dest/include"
cp "$work/$ssh"/include/libssh2*.h "$dest/include/"
cp "$work/$ssh/COPYING" "$dest/LICENSE-libssh2"
cp "$work/$openssl/LICENSE.txt" "$dest/LICENSE-OpenSSL"
cp "$work/ssh-build/src/libssh2.a" "$work/$openssl/libcrypto.a" "$dest/linux-x86_64/lib/"
