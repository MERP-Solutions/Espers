Espers [ESP] - Linux x86_64 binaries
====================================

These binaries are built automatically from the public source tree by GitHub
Actions (.github/workflows/build.yml). Verify the download against the
.sha256 file published next to it before running anything.

Contents
--------
  Espersd            Headless daemon. Statically linked against Boost,
                     OpenSSL and Berkeley DB 6.2.32; needs only the system
                     C/C++ runtime (glibc, libstdc++).
  Espers-fractal-qt  Qt 5 desktop wallet. Berkeley DB 6.2.32 is linked in;
                     Qt, Boost, OpenSSL and qrencode come from the Ubuntu
                     release named in the archive file name.

Runtime packages for the Qt wallet
----------------------------------
Ubuntu 24.04:
  sudo apt-get install libqt5widgets5t64 libqt5network5t64 libqrencode4 \
    libboost-filesystem1.83.0 libboost-program-options1.83.0 \
    libboost-thread1.83.0 libboost-chrono1.83.0t64

Ubuntu 22.04:
  sudo apt-get install libqt5widgets5 libqt5network5 libqrencode4 \
    libboost-filesystem1.74.0 libboost-program-options1.74.0 \
    libboost-thread1.74.0 libboost-chrono1.74.0

If the wallet does not start, list what is missing with:
  ldd ./Espers-fractal-qt | grep "not found"

Before you upgrade
------------------
  1. Stop the old wallet and BACK UP wallet.dat (default: ~/.ESP/wallet.dat).
  2. Keep the backup somewhere other than the data directory.
  3. Start the new binary and let it sync.

wallet.dat files are tied to the Berkeley DB version. These builds use 6.2.32,
the same as earlier official Espers releases. A wallet that was opened with a
self-compiled build using a newer Berkeley DB cannot be opened by these
binaries.

Source and license
------------------
MIT license, see COPYING. Source: the repository this release was published
from.
