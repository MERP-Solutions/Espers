#!/usr/bin/env bash
# Build Espers for 64-bit Windows in an MSYS2 UCRT64 shell.
#
# Used by .github/workflows/build.yml and usable by hand:
#
#   pacman -S --needed base-devel perl zip \
#       mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-miniupnpc \
#       mingw-w64-ucrt-x86_64-qt5-static mingw-w64-ucrt-x86_64-qt5-tools
#   contrib/ci/windows/build.sh deps      # OpenSSL, Boost, Berkeley DB, qrencode: once
#   contrib/ci/windows/build.sh daemon    # src/Espersd.exe
#   contrib/ci/windows/build.sh qt        # release/Espers-fractal-qt.exe
#
# miniupnpc and a static Qt 5 come from MSYS2. The other libraries are built
# from source into $ESPERS_DEPS (default: ./.deps):
#   - qrencode: MSYS2 has no static library of it;
#   - OpenSSL 3.5 LTS: the code and Boost 1.83 do not build against OpenSSL 4;
#   - Boost 1.83: the code targets Boost 1.74 - 1.83;
#   - Berkeley DB 6.2.32, the version of earlier Espers releases, because
#     wallet.dat files are not portable between versions.
set -euo pipefail

OPENSSL_VERSION="${OPENSSL_VERSION:-3.5.10}"
BOOST_VERSION="${BOOST_VERSION:-1.83.0}"
BDB_VERSION="${BDB_VERSION:-6.2.32}"
QRENCODE_VERSION="${QRENCODE_VERSION:-4.1.1}"
ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
DEPS="${ESPERS_DEPS:-$ROOT/.deps}"
JOBS="${JOBS:-$(nproc)}"

if [ "${MSYSTEM:-}" != "UCRT64" ]; then
    echo "Run this from an MSYS2 UCRT64 shell (MSYSTEM=${MSYSTEM:-unset})" >&2
    exit 1
fi

# Native Windows tools (qmake, the compiler) want C:/... paths
win() { cygpath -m "$1"; }

boost_suffix() {
    # e.g. libboost_system-mt-s-x64.a -> -mt-s-x64
    local lib
    lib="$(ls "$DEPS"/boost/lib/libboost_system*.a | head -n 1)"
    lib="$(basename "$lib" .a)"
    echo "${lib#libboost_system}"
}

build_openssl() {
    if [ -f "$DEPS/openssl/lib/libcrypto.a" ]; then
        echo "OpenSSL already built"; return
    fi
    local dir="openssl-${OPENSSL_VERSION}"
    mkdir -p "$DEPS/src" && cd "$DEPS/src"
    curl -fsSL --retry 3 -o openssl.tar.gz \
        "https://github.com/openssl/openssl/releases/download/${dir}/${dir}.tar.gz"
    tar xzf openssl.tar.gz
    cd "$dir"
    ./Configure mingw64 no-shared no-tests no-docs --prefix="$DEPS/openssl" --openssldir="$DEPS/openssl/ssl" --libdir=lib
    make -j"$JOBS" build_sw
    make install_sw
    cd "$DEPS" && rm -rf "src/$dir" src/openssl.tar.gz
}

build_boost() {
    if ls "$DEPS"/boost/lib/libboost_system*.a >/dev/null 2>&1; then
        echo "Boost already built"; return
    fi
    local dir="boost_${BOOST_VERSION//./_}"
    mkdir -p "$DEPS/src" && cd "$DEPS/src"
    curl -fsSL --retry 3 -o boost.tar.gz \
        "https://archives.boost.io/release/${BOOST_VERSION}/source/${dir}.tar.gz"
    tar xzf boost.tar.gz
    cd "$dir"
    ./bootstrap.sh --with-toolset=gcc --with-libraries=system,filesystem,program_options,thread,chrono
    ./b2 -j"$JOBS" -d0 toolset=gcc address-model=64 variant=release link=static runtime-link=static \
        threading=multi cxxstd=11 --layout=tagged --prefix="$(win "$DEPS/boost")" install
    cd "$DEPS" && rm -rf "src/$dir" src/boost.tar.gz
}

build_bdb() {
    if [ -f "$DEPS/bdb/lib/libdb_cxx.a" ]; then
        echo "Berkeley DB already built"; return
    fi
    local dir="db-${BDB_VERSION}.NC"
    mkdir -p "$DEPS/src" && cd "$DEPS/src"
    curl -fsSL --retry 3 -o db.tar.gz "https://download.oracle.com/berkeley-db/${dir}.tar.gz"
    tar xzf db.tar.gz
    cd "$dir/build_unix"
    # Berkeley DB 6.2 is 2017 code: keep current compilers on the language
    # level it was written for and do not turn its old habits into errors.
    ../dist/configure --enable-mingw --enable-cxx --disable-shared --disable-replication \
        --prefix="$DEPS/bdb" \
        CFLAGS="-O2 -std=gnu11 -Wno-error=implicit-function-declaration -Wno-error=implicit-int -Wno-error=int-conversion -Wno-error=incompatible-pointer-types" \
        CXXFLAGS="-O2 -std=gnu++11"
    local short="${BDB_VERSION%.*}"                      # 6.2.32 -> 6.2
    make -j"$JOBS" "libdb-${short}.a" "libdb_cxx-${short}.a"
    make install_include install_lib
    # The build files link -ldb_cxx; make sure the unversioned names exist
    for lib in db db_cxx; do
        [ -f "$DEPS/bdb/lib/lib${lib}.a" ] || cp "$DEPS/bdb/lib/lib${lib}-${short}.a" "$DEPS/bdb/lib/lib${lib}.a"
    done
    cd "$DEPS" && rm -rf "src/$dir" src/db.tar.gz
}

build_qrencode() {
    if [ -f "$DEPS/qrencode/lib/libqrencode.a" ]; then
        echo "qrencode already built"; return
    fi
    local dir="libqrencode-${QRENCODE_VERSION}"
    local v=(${QRENCODE_VERSION//./ })
    mkdir -p "$DEPS/src" && cd "$DEPS/src"
    curl -fsSL --retry 3 -o qrencode.tar.gz \
        "https://github.com/fukuchi/libqrencode/archive/refs/tags/v${QRENCODE_VERSION}.tar.gz"
    tar xzf qrencode.tar.gz
    cd "$dir"
    # Nine C files; the same definitions its CMake build passes
    gcc -O2 -std=gnu11 -c \
        -DSTATIC_IN_RELEASE=static -DHAVE_STRDUP=1 \
        -DMAJOR_VERSION="${v[0]}" -DMINOR_VERSION="${v[1]}" -DMICRO_VERSION="${v[2]}" \
        -DVERSION="\"${QRENCODE_VERSION}\"" \
        bitstream.c mask.c mmask.c mqrspec.c qrencode.c qrinput.c qrspec.c rsecc.c split.c
    mkdir -p "$DEPS/qrencode/lib" "$DEPS/qrencode/include"
    ar rcs "$DEPS/qrencode/lib/libqrencode.a" ./*.o
    cp qrencode.h "$DEPS/qrencode/include/"
    cd "$DEPS" && rm -rf "src/$dir" src/qrencode.tar.gz
}

build_daemon() {
    cd "$ROOT/src"
    make -j"$JOBS" -f makefile/makefile.mingw \
        TARGET_PLATFORM=x86_64 CC=gcc CXX=g++ USE_UPNP=- \
        BOOST_LIB_SUFFIX="$(boost_suffix)" \
        BOOST_INCLUDE_PATH="$DEPS/boost/include" BOOST_LIB_PATH="$DEPS/boost/lib" \
        BDB_INCLUDE_PATH="$DEPS/bdb/include" BDB_LIB_PATH="$DEPS/bdb/lib" \
        OPENSSL_INCLUDE_PATH="$DEPS/openssl/include" OPENSSL_LIB_PATH="$DEPS/openssl/lib" \
        MINIUPNPC_INCLUDE_PATH=/ucrt64/include MINIUPNPC_LIB_PATH=/ucrt64/lib DEPSDIR=/ucrt64/include \
        LDFLAGS="-Wl,--dynamicbase -Wl,--nxcompat -static -static-libgcc -static-libstdc++"
    ls -l Espersd.exe
}

build_qt() {
    # The Qt project links src/leveldb/libleveldb.a, which the daemon build creates
    [ -f "$ROOT/src/leveldb/libleveldb.a" ] || build_daemon
    cd "$ROOT"
    local sys deps lrelease
    sys="$(win /ucrt64)"
    deps="$(win "$DEPS")"
    # lrelease compiles the translations; the static Qt may or may not ship it
    lrelease="$sys/qt5-static/bin/lrelease.exe"
    [ -f "$lrelease" ] || lrelease="$sys/bin/lrelease.exe"
    [ -f "$lrelease" ] || { echo "lrelease.exe not found (install mingw-w64-ucrt-x86_64-qt5-tools)" >&2; exit 1; }
    /ucrt64/qt5-static/bin/qmake.exe Espers-qt.pro "CONFIG+=release" "WIN64=1" "USE_UPNP=1" "USE_QRCODE=1" \
        "QMAKE_LRELEASE=$lrelease" \
        "BOOST_LIB_SUFFIX=$(boost_suffix)" \
        "BOOST_INCLUDE_PATH=$deps/boost/include" "BOOST_LIB_PATH=$deps/boost/lib" \
        "BDB_INCLUDE_PATH=$deps/bdb/include" "BDB_LIB_PATH=$deps/bdb/lib" \
        "OPENSSL_INCLUDE_PATH=$deps/openssl/include" "OPENSSL_LIB_PATH=$deps/openssl/lib" \
        "MINIUPNPC_INCLUDE_PATH=$sys/include" "MINIUPNPC_LIB_PATH=$sys/lib" \
        "QRENCODE_INCLUDE_PATH=$deps/qrencode/include" "QRENCODE_LIB_PATH=$deps/qrencode/lib"
    make -j"$JOBS"
    ls -l release/Espers-fractal-qt.exe
}

case "${1:-}" in
    deps)   build_openssl; build_boost; build_bdb; build_qrencode ;;
    daemon) build_daemon ;;
    qt)     build_qt ;;
    *)      echo "usage: $0 deps|daemon|qt" >&2; exit 1 ;;
esac
