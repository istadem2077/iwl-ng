# Contributing to iwl-ng

The code rules are in [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md). This file
covers how to build, test and submit a change.

## Before you send a change

1. **Build it on FreeBSD** (`main`, or the oldest `__FreeBSD_version` named
   in `README.md`):
   ```sh
   cd sys/modules/iwlng && make clean && make
   ```
   It has to build with no warnings.
2. **Compile-check it from another host**, if you are not on FreeBSD:
   ```sh
   SYSDIR=/path/to/freebsd-src/sys tools/kcheck.sh
   ```
   This only proves that the code compiles. It is not a test.
3. **Lint the man page** if you changed it: `mandoc -Tlint share/man/man4/iwlng.4`.
4. **If you changed `tools/genreg.py`**, regenerate the header and commit
   both files:
   ```sh
   python3 tools/genreg.py /path/to/openbsd/sys/dev/pci/if_iwmreg.h \
       sys/dev/iwlng/if_iwlngreg.h
   ```
5. **Test on hardware if you can.** Do it on a kernel with debugging enabled
   (`options INVARIANTS, INVARIANT_SUPPORT, WITNESS`; see the
   [Developers' Handbook, kernel debugging](https://docs.freebsd.org/en/books/developers-handbook/kerneldebug/)).
   As a minimum, check:
   * `kldload` / `kldunload` repeated several times, with no leaks or WITNESS warnings
   * `ifconfig wlan0 create`, `up scan`, connecting with WPA2 to 2.4 GHz and 5 GHz networks
   * traffic in both directions (e.g. `iperf3`) for a few minutes
   * rfkill toggle, suspend/resume (`acpiconf -s 3`), `ifconfig wlan0 down/up`
   * `sysctl dev.iwlng.0.debug=0xffffffff` output for the area you changed

   Say in the change description exactly what was tested and on which PCI
   ID and firmware file, or say clearly that it was **not hardware-tested**.

## Commits

Follow the commit message rules in the
[Committer's Guide](https://docs.freebsd.org/en/articles/committers-guide/):

* The subject line has the form `iwlng: <what changed>`, 50–70 characters,
  imperative mood, no full stop.
* Leave a blank line, then a body wrapped at 72 columns. The body explains
  *why*, and how the change was tested.
* Put a single logical change in each commit. Keep style-only changes
  separate from functional ones (see
  [style(9)](https://man.freebsd.org/cgi/man.cgi?query=style&sektion=9)).
* If the code was ported from OpenBSD `iwm(4)` or Linux `iwlwifi`, name the
  upstream file and commit/revision in the body, for example
  `Obtained from: OpenBSD (if_iwm.c r1.4xx)`.
  Wrong citations in commits that are already pushed are corrected in
  [docs/ERRATA.md](docs/ERRATA.md), not by rewriting history.
* If the change updates firmware command structures, say which firmware API
  it was checked against.

## Bug reports

Include:

* `pciconf -lv | grep -A4 iwlng` (the PCI ID and subsystem)
* `uname -a`, and which firmware file was loaded (from `dmesg`)
* the full firmware error dump if there was a crash (LMAC/UMAC error id,
  branch/interrupt link, last host command)
* the debug output with the relevant `IWL_DEBUG_*` bits set

## Licensing

Your contributions are licensed under BSD-3-Clause (`LICENSE`). Do not
submit code taken from GPL-only sources. See rule 8 in
[docs/DEVELOPMENT.md](docs/DEVELOPMENT.md#1-hard-rules).
