# Pinned Mbed TLS subset

`pristine/` holds the files of Mbed TLS 3.6.8 (the long-term support branch) that the co-op pair link
(`runtime/coop_link.c`, [docs/sim-online/link.md](../../docs/sim-online/link.md)) needs: DTLS 1.2 with the one cipher
suite `TLS-ECJPAKE-WITH-AES-128-CCM-8`. They are copied unmodified from `mbedtls-3.6.8.tar.bz2` (SHA-256
`bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b`, from the `mbedtls-3.6.8-sha256sum.txt` of the
[3.6.8 release](https://github.com/Mbed-TLS/mbedtls/releases/tag/mbedtls-3.6.8)), and each is pinned by SHA-256 in
`pins.json`. `LICENSE` is the distribution's: Apache-2.0 OR GPL-2.0-or-later, used here under Apache-2.0.

`mbedtls/mbedtls_config.h` is ours. It configures the subset and takes the place of the library's file of that name,
which is not copied; this folder comes before `pristine/include` on the include path.

`tools/mbedtls_units.py` lists the files for the build and checks every pin. Run by itself it downloads the release
archive, checks it against `archive_sha256` and compares every file with it (`--archive FILE` for one on disk).

To move to a newer release: take the archive's hash from the release's own sha256sum file, copy the same files from
it, write `pins.json` again, and update the version here and in `THIRD_PARTY_NOTICES.md`. A file the new release needs
in addition shows as a failed compile or link. Then run `tests/coop_link_test.py`. Do not edit pristine files. Follow
Mbed TLS's security advisories: this code reads datagrams from the network.
