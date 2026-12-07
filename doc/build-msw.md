Microsoft Windows: building Espers
==================================

### Navigation of these documents
- [Back to General Readme](../README.md)

Ready-made Windows binaries are attached to the
[community releases](https://github.com/MERP-Solutions/Espers/releases). This page
is for building them yourself. The result is a 64-bit `Espersd.exe` and
`Espers-fractal-qt.exe`, each a single file that needs Windows 10 or later.

The build runs in [MSYS2](https://www.msys2.org/), in the **UCRT64** shell (not the
plain "MSYS" one), and is the same script the automated build uses:
[contrib/ci/windows/build.sh](../contrib/ci/windows/build.sh).

1. Install MSYS2 and open "MSYS2 UCRT64".
2. Install the tools:
```
pacman -Syu
pacman -S --needed base-devel perl zip git \
    mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-miniupnpc \
    mingw-w64-ucrt-x86_64-qt5-static mingw-w64-ucrt-x86_64-qt5-tools
```
3. Get the source with Unix line endings and build:
```
git clone -c core.autocrlf=false https://github.com/MERP-Solutions/Espers.git
cd Espers
contrib/ci/windows/build.sh deps      # OpenSSL, Boost, Berkeley DB, qrencode; about 15 minutes, once
contrib/ci/windows/build.sh daemon    # src/Espersd.exe
contrib/ci/windows/build.sh qt        # release/Espers-fractal-qt.exe
```

Why four libraries are built from source instead of taken from MSYS2:

- **Berkeley DB 6.2.32** is the version earlier Espers releases used. `wallet.dat`
  files are not portable between Berkeley DB versions.
- **OpenSSL 3.5** and **Boost 1.83**: MSYS2 always ships the newest releases, and
  the code does not build against OpenSSL 4 or current Boost.
- **qrencode**: MSYS2 has no static library of it.

The versions are set at the top of the script and can be overridden through the
environment (`OPENSSL_VERSION`, `BOOST_VERSION`, `BDB_VERSION`, `QRENCODE_VERSION`).

The older 32-bit setup with libraries under `C:/deps` still works: those paths are
the defaults in `Espers-qt.pro` and `src/makefile/makefile.mingw`.
