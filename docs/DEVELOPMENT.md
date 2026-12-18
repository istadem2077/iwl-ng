# iwlng(4) development rules

Rules for writing code in this driver. Where FreeBSD already has a rule, this
file links to it instead of repeating it. Its man pages and handbooks have
the final say; this file only adds what is specific to `iwlng`.

**Reference documents**

* [style(9)](https://man.freebsd.org/cgi/man.cgi?query=style&sektion=9): kernel C style
* [FreeBSD Architecture Handbook](https://docs.freebsd.org/en/books/arch-handbook/): newbus, PCI, bus resources, DMA
* [FreeBSD Developers' Handbook](https://docs.freebsd.org/en/books/developers-handbook/)
* [Committer's Guide](https://docs.freebsd.org/en/articles/committers-guide/): commit messages and review practice
* [style.mdoc(5)](https://man.freebsd.org/cgi/man.cgi?query=style.mdoc&sektion=5): manual pages

---

## 1. Hard rules

These come from the design of the project. A change that breaks one of them
is rejected.

1. **No LinuxKPI.** Use only native FreeBSD kernel interfaces:
   [bus_dma(9)](https://man.freebsd.org/cgi/man.cgi?query=bus_dma&sektion=9),
   [firmware(9)](https://man.freebsd.org/cgi/man.cgi?query=firmware&sektion=9),
   [ieee80211(9)](https://man.freebsd.org/cgi/man.cgi?query=ieee80211&sektion=9) and so on.
   Do not include `linux/*` headers or depend on `linuxkpi`/`lkpi_*` symbols.
2. **Build cleanly.** Every change builds with `-Wall -Wextra -Werror` both
   ways: `make` in `sys/modules/iwlng` and `tools/kcheck.sh`. Fix the code
   that causes a warning. Do not add `-Wno-*` flags or pragmas to hide it.
3. **`if_iwlngreg.h` is generated.** Never edit it by hand. Change
   `tools/genreg.py` and regenerate from OpenBSD's `if_iwmreg.h`, then commit
   the generator and the header together.
4. **Pin the firmware ABI.** Every struct that is sent to or read from the
   firmware has a `CTASSERT(sizeof(...) == N)` next to the existing ones at
   the top of `if_iwlng.c`. Take `N` from the upstream definition (OpenBSD
   `iwm(4)` or Linux `iwlwifi`), not from what the compiler reports.
5. **Firmware data is little-endian.** Convert every field you read or write
   with `htole16/32`/`le16/32toh`
   ([byteorder(9)](https://man.freebsd.org/cgi/man.cgi?query=byteorder&sektion=9)),
   even though the only target is amd64.
6. **Do not trust what comes from the device.** Lengths, indices, queue
   numbers and counts in RX packets, notifications and NVM sections must be
   checked against buffer and array bounds before use. The same goes for TLVs
   in the firmware file.
7. **Check capabilities, not versions.** Choose a command layout with
   `iwl_fw_has_api()` / `iwl_fw_has_capa()` and the firmware's command-version
   table. Never compare the firmware version number.
8. **Keep the licence notices.** Code adapted from OpenBSD `iwm(4)` (ISC) or
   from the BSD-licensed parts of Linux `iwlwifi` keeps its original notices
   in that file (see the header of `if_iwlngvar.h`). Never copy code from
   GPL-only `iwlwifi` files.
9. **Supported hardware: 9560 "Jefferson Peak" CNVi only** (see the table in
   `README.md`). Do not add PCI IDs for 22000-family "Qu" parts (`02f0`,
   `06f0`, `34f0`, `a0f0`, `43f0`, `4df0`, `3df0`, ...). They need gen2 TX
   queues, which this driver does not have.

## 2. Code style

Follow [style(9)](https://man.freebsd.org/cgi/man.cgi?query=style&sektion=9).
The points that matter most here:

* Tabs for indentation, 4 spaces for continuation lines, 80 columns.
* The function return type goes on its own line, and the name starts in
  column 0 so `grep '^iwl_foo'` finds it.
* `return (x);` with parentheses.
* Declare variables at the top of the block. Do not initialise them in the
  declaration when the value comes from a function call.
* Use a tab between `#define` and the macro name, as in the existing headers.
* Comments are `/* ... */`. Write them as full sentences and explain *why*.
* Names: functions and types use `iwl_`, macros `IWL_`. Files have the
  prefix `iwlng_`; `if_iwlng.c` / `if_iwlng*.h` are the exceptions.
* Every non-static function has a prototype in `if_iwlngvar.h`. Everything
  else is `static`.
* New files start with the `SPDX-License-Identifier: BSD-3-Clause` header
  that the other files use.

### Which file a change goes in

| Layer | File |
|---|---|
| PCI attach/detach, net80211 glue, state machine, TX/RX, notification dispatch | `if_iwlng.c` |
| Register/periphery access, power, DMA rings, firmware upload, host-command queue, interrupts | `iwlng_pcie.c` |
| Firmware file parsing, paging, PHY DB, NVM | `iwlng_fw.c` |
| Builders for single firmware commands | `iwlng_mvm.c` |

Lower layers do not call upward: `iwlng_pcie.c` knows nothing about
net80211, and `iwlng_mvm.c` builds and sends commands but does not drive the
state machine.

## 3. Locking and context

See [locking(9)](https://man.freebsd.org/cgi/man.cgi?query=locking&sektion=9),
[mutex(9)](https://man.freebsd.org/cgi/man.cgi?query=mutex&sektion=9),
[msleep(9)](https://man.freebsd.org/cgi/man.cgi?query=msleep&sektion=9),
[taskqueue(9)](https://man.freebsd.org/cgi/man.cgi?query=taskqueue&sektion=9),
[callout(9)](https://man.freebsd.org/cgi/man.cgi?query=callout&sektion=9).

* `sc_mtx` (`IWL_LOCK`/`IWL_UNLOCK`) is the single driver lock. It protects
  the softc, the rings and all access to the hardware.
* A function that expects the lock to be held starts with
  `IWL_LOCK_ASSERT(sc)`.
* Host commands wait for the firmware with `msleep()` on `sc_mtx`. Only call
  them from contexts that are allowed to sleep: never from the interrupt
  handler, and never with any other non-sleepable lock held.
* **Lock order: net80211 com lock, then `sc_mtx`.** net80211 calls
  `iv_newstate` with the com lock held. `iwl_newstate()` drops it with
  `IEEE80211_UNLOCK` before doing firmware work and takes it again before
  returning. New net80211 callbacks follow the same pattern. Never call into
  net80211 with `sc_mtx` held when that call may take the com lock.
* Do not hold `sc_mtx` across a call that may sleep without a mutex:
  `firmware_get()`, `malloc(M_WAITOK)`, `bus_dma_tag_create()`,
  `taskqueue_drain()`. Drop the lock first, as `iwl_firmware_get()` does.
* Long or sleeping work requested by the interrupt or RX path (restart,
  rfkill, beacon miss, block-ack setup) goes to `sc_tq` as a task. Use
  `callout_init_mtx()` with `sc_mtx` for timers.
* Detach and stop: set `IWL_FLAG_DETACHING` / `IWL_FLAG_STOPPED` first, then
  drain the tasks and callouts, then free resources. A task must check these
  flags before it touches hardware.
* Test locking changes on a kernel built with `WITNESS` and `INVARIANTS`.

## 4. DMA and hardware access

See [bus_dma(9)](https://man.freebsd.org/cgi/man.cgi?query=bus_dma&sektion=9) and
[bus_space(9)](https://man.freebsd.org/cgi/man.cgi?query=bus_space&sektion=9).

* Allocate through `iwl_dma_contig_alloc()` / `iwl_dma_contig_free()` and
  the existing ring helpers. Do not create a new tag type unless the
  constraints really are different.
* Every buffer shared with the device gets a `bus_dmamap_sync()` with the
  right `PRE*` operation before the device sees it and the `POST*` operation
  before the CPU reads it. A missing sync may work on amd64 and still be a
  bug.
* Keep the address limits that tags already have (e.g.
  `BUS_SPACE_MAXADDR_32BIT`). They describe what the hardware can address.
* Access the periphery (PRPH) and device memory only inside
  `iwl_nic_lock()` / `iwl_nic_unlock()`. Check the return value: the NIC
  lock can fail while the device is asleep or broken.
* Bounded waits use `iwl_poll_bit()` or `DELAY()` with a timeout. A loop that
  can spin forever on a register is not allowed.
* Treat `0xffffffff` from a register read as "device gone". Do not write it
  back anywhere.

## 5. Firmware

See [firmware(9)](https://man.freebsd.org/cgi/man.cgi?query=firmware&sektion=9).

* Firmware search order: `hw.iwlng.firmware`, then `IWL_FW_NAME_9000`, then
  `IWL_FW_NAME_9000_ALT`. The target is API 46. Code paths for newer or older
  APIs must still work with API 34 (`iwm9000fw`), or must check for the API
  and refuse to start cleanly.
* The firmware image is released only in `iwl_fw_info_free()`. Every error
  path after a successful load must lead there. Do not add other
  `firmware_put()` calls.
* A firmware error is recovered by dumping the error log and running
  `sc_restart_task`. Do not add new `panic()`s or `KASSERT`s for conditions
  that the firmware or the device can trigger. Use `KASSERT` only for driver
  invariants.

## 6. net80211 integration

See [ieee80211(9)](https://man.freebsd.org/cgi/man.cgi?query=ieee80211&sektion=9) and the
related pages: `ieee80211_node(9)`, `ieee80211_output(9)`,
`ieee80211_input(9)`, `ieee80211_proto(9)`, `ieee80211_radiotap(9)`.

* net80211 does rate control, software crypto and RX reordering. Do not
  rebuild any of these in the driver.
* Send frames up with `ieee80211_input_mimo()`/`ieee80211_input_mimo_all()`
  and the RX status filled in. Fill radiotap headers only when
  `ieee80211_radiotap_active_vap()` returns true.
* On TX, every mbuf passed in is either queued to the hardware or freed and
  counted as an error. When completed, frames are handed back with
  `ieee80211_tx_complete()`.
* When adding a mode or capability (VHT, TX A-MPDU, hardware crypto, power
  save), advertise it in `ic_caps`/`ic_htcaps`/etc. only once it fully
  works. Update the man page and the README feature list in the same change.

## 7. Configuration and debugging

* Debug output uses `IWL_DPRINTF(sc, IWL_DEBUG_<area>, ...)`. If there is
  no matching area, add a bit to the `IWL_DEBUG_*` enum and document it in
  `iwlng.4`.
* Messages that always print (`device_printf`) are only for things the
  user has to know about: attach info, firmware crashes, rfkill, fatal
  errors. Never print from the TX/RX fast path without a rate limit
  ([ppsratecheck(9)](https://man.freebsd.org/cgi/man.cgi?query=ppsratecheck&sektion=9)).
* Global tunables go under `hw.iwlng.*` and per-device knobs under
  `dev.iwlng.N.*` ([sysctl(9)](https://man.freebsd.org/cgi/man.cgi?query=sysctl&sektion=9)).
  Every new tunable or sysctl is documented in `share/man/man4/iwlng.4`.

## 8. Documentation

* `share/man/man4/iwlng.4` follows
  [style.mdoc(5)](https://man.freebsd.org/cgi/man.cgi?query=style.mdoc&sektion=5)
  and must pass `mandoc -Tlint`. Bump `.Dd` whenever the content changes.
* `README.md` lists the supported hardware, features and limitations. Keep it
  in step with the code.
