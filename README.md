Espers [ESP] 2016-2025 integration/staging tree
===============================================


Project Status
-------------------------
This repository is a community-maintained continuation of
[CryptoCoderz/Espers](https://github.com/CryptoCoderz/Espers). Feature development
upstream has been quiet since October 2024. The aim here is to keep the existing
Espers chain usable: builds that work on current systems, downloadable binaries,
and bug fixes. Changes that affect consensus are only made with prior testing and
advance notice to the community.


Project Website
-------------------------
https://espers.io/ (may be unavailable)


Navigation of these documents
--------------------------
- General Readme (You are here)
- [Community Releases](https://github.com/MERP-Solutions/Espers/releases)
- [Upstream Releases (historical)](https://github.com/CryptoCoderz/Espers/releases)
- [Features/Specifications](doc/README.md)
- [Installation Guide](INSTALL.md)
- [Network Recovery](doc/network-recovery.md)
- [Asset Attributions](doc/assets-attribution.md)


License
-------
Espers [ESP] is released under the terms of the MIT license. See [COPYING](COPYING) for more
information or see https://opensource.org/licenses/MIT.

Assistance and Contact
--------------------
We strive to be an open and friendly community that is eager to help each other through 
the journey of the Espers [ESP] project development. If at any time someone needs assistance
or just a community member to talk to, please feel free to join our Discord at https://discord.gg/cn3AfPS

Development Process
-------------------
The `master` branch is regularly built and tested, but is not guaranteed to be
completely stable. [Tags](https://github.com/CryptoCoderz/Espers/tags) are created
regularly to indicate new official, stable release versions of Espers [ESP].

The contribution workflow is described in [CONTRIBUTING.md](CONTRIBUTING.md).

The developer Discord should be used to discuss complicated or controversial changes 
before working on a patch set.

Developer Discord can be found by clicking (Joining): [Espers Discord](https://discord.gg/cn3AfPS).

Testing
-------
Testing and code review is the bottleneck for development; we get more development tasks
than we can review, build, and test on short notice. Please be patient and help out by testing
other people's pull requests and our test builds as they become available.
Remember this is a security-critical project where any mistake might cost people
the loss of their Espers which is something we strive to prevent at all costs.

### Automated Builds

Every push and pull request is built by GitHub Actions
([workflow](.github/workflows/build.yml)): the daemon and the Qt wallet for Linux
x86_64, against Berkeley DB 6.2.32 so that existing `wallet.dat` files keep
working. The daemon is then started offline and checked by
[contrib/ci/smoke-test.sh](contrib/ci/smoke-test.sh), and
[functional tests](contrib/ci/functional/test_network_recovery.py) run a private
regtest network to check block relay, sync, reorganize and staking without Demi-nodes.

To publish binaries, start the "Build" workflow by hand (Actions, "Run workflow")
and give it a release tag such as `v0.8.9.1-c1-rc1`, or push such a tag. The
workflow creates a *draft* release with the Linux and Windows archives and their
SHA-256 files; tags containing `-rc` are marked as pre-release, and
`doc/release-notes/<tag without -rcN>.md` is used as the description. A maintainer
reviews and publishes the draft.

A release created in the GitHub web interface works too: creating it creates the
tag, the build runs, and the archives are attached to that release as long as it
has no files yet.

### Automated Testing

Developers are strongly encouraged to write [unit tests](/doc/unit-tests.md) for new code, and to
submit new unit tests for old code. Unit tests can be compiled and run
(assuming they weren't disabled in configure) with: `make check`

### Manual Quality Assurance (QA) Testing

Changes should be tested by somebody other than the developer who wrote the
code. This is especially important for large or high-risk changes. It is useful
to add a test plan to the pull request description if testing the changes is
not straightforward.
