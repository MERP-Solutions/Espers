Espers [ESP] - Windows 64-bit binaries
======================================

These binaries are built automatically from the public source tree by GitHub
Actions (.github/workflows/build.yml, contrib/ci/windows/build.sh). Verify the
download against the .sha256 file published next to it before running anything.

They are not code-signed: Windows SmartScreen will warn about an unknown
publisher the first time you start them.

Contents
--------
  Espers-fractal-qt.exe  Desktop wallet.
  Espersd.exe            Headless daemon / command line RPC client.

Both are single files without an installer and need Windows 10 or later
(64-bit). Berkeley DB 6.2.32 is linked in, the same version as earlier
official Espers releases.

Before you upgrade
------------------
  1. Close the old wallet.
  2. BACK UP wallet.dat. Default location: %APPDATA%\ESP\wallet.dat
     Keep the copy somewhere other than that folder.
  3. Start the new wallet and let it sync.

Earlier official Windows wallets were 32-bit; this build is 64-bit. Opening
an existing data folder with it has not been tested yet, which is one more
reason for the backup in step 2.

Source and license
------------------
MIT license, see COPYING. Source: the repository this release was published
from.
