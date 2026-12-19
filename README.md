# iwl-ng — native FreeBSD driver for the Intel Wireless-AC 9560

`iwlng(4)` is a native FreeBSD `net80211(4)` driver for the Intel
Wireless-AC 9560 (the "CNVi" 9000-series MAC paired with the Jefferson Peak
RF module, found in 8th/9th-gen Intel laptops). It does **not** use
LinuxKPI. It talks to Intel's firmware directly through FreeBSD's
`bus_dma(9)`, `firmware(9)` and `net80211(4)` interfaces.

> **Status: early, untested on hardware.** The driver compiles warning-free
> against current FreeBSD (`main`, `__FreeBSD_version` 1600032) kernel
> headers with `-Wall -Wextra -Werror`, and its firmware-ABI struct layouts
> are pinned with compile-time asserts. It has **not yet been run on a real
> 9560.** Expect bugs, and please report what you see (see *Debugging*).

## Supported hardware

| PCI ID (8086:xxxx) | Notes |
|---|---|
| `9df0` | Cannon Point-LP (e.g. Whiskey Lake / Comet Lake U) |
| `a370` | Cannon Point-H |
| `31dc` | Gemini Lake (shared clock, 670 µs XTAL latency) |
| `30dc`, `271c` | Listed by iwlwifi as 9560; not checked against OpenBSD |

The 9560 variants sold for 400/500-series chipsets (`02f0`, `06f0`, `34f0`,
`a0f0`, `43f0`, `4df0`, `3df0`) are a different design (22000-family "Qu"
MAC with gen2 TX queues) and are **not** supported.

## Features

* Station (client) mode, one VAP
* 802.11a/b/g/n: HT20 and HT40, short GI, up to 2 spatial streams
* Firmware scan offload (UMAC scan, adaptive dwell)
* Rate control by net80211 (`ieee80211_ratectl`), programmed into the
  firmware's link-quality retry table; a fixed legacy rate or HT MCS can
  be set with `ifconfig wlan0 ucastrate`
* A-MPDU **receive** (block-ack sessions in firmware, reordering by
  net80211), hardware A-MSDU de-aggregation
* A-MPDU **transmit** (ADDBA by net80211, one aggregation queue per TID
  in firmware); `hw.iwlng.ampdu_tx=0` (loader tunable) turns it off
* WEP/WPA/WPA2 through net80211 software crypto
* Firmware paging, PHY calibration DB, NVM/OTP parsing (MAC address,
  channel list, LAR regulatory), smart FIFO
* Thermal protection: on critical temperature (CT-kill) the radio is
  turned off for a back-off time (`dev.iwlng.N.ctkill_backoff`, 5 s)
* BT coexistence: fixed Wi-Fi-priority mode
* Automatic recovery from firmware crashes (error log dump + restart, at
  most 3 restarts in a row less than 60 s apart)
* rfkill switch handling, suspend/resume via net80211

## Not (yet) supported

* Hardware crypto offload
* 802.11ac (VHT) — the 9560 can do it; this driver is HT-only for now
* 802.11 power save: `ifconfig wlan0 powersave` is not supported (the device
  itself may still idle in low-power states)
* Background scanning while associated, monitor/hostap/IBSS modes
* MSI-X (MSI or legacy INTx is used)

## Firmware

The driver loads (in this order):

1. the name in the loader tunable `hw.iwlng.firmware` (if set),
2. `iwlwifi-9000-pu-b0-jf-b0-46.ucode` — Linux-firmware's 9000 image, as
   shipped by the `wifi-firmware-iwlwifi-kmod-9000` package, or as a raw file
   in `/boot/firmware/`,
3. `iwm9000fw` — the older (API 34) image used by FreeBSD's `iwm(4)`.

Version 46 is the target; it is the same image OpenBSD's `iwm(4)` uses for
this card. The code checks firmware capability bits rather than versions, so
API 34 should also work, but it is less exercised.

## Building

On FreeBSD (with `/usr/src` installed):

```sh
cd sys/modules/iwlng
make
sudo make install          # installs if_iwlng.ko into /boot/modules
```

Loading:

```sh
sudo kldload if_iwlng
sudo ifconfig wlan0 create wlandev iwlng0
sudo ifconfig wlan0 up scan
```

or persistently in `/etc/rc.conf`:

```sh
kld_list="if_iwlng"
wlans_iwlng0="wlan0"
ifconfig_wlan0="WPA SYNCDHCP"
```

If `iwm(4)` or LinuxKPI `iwlwifi(4)` is loaded too, `iwlng` probes with a
slightly higher priority and claims the device first. To avoid surprises,
don't load both.

### Compile-checking from Linux/macOS

`tools/kcheck.sh` builds the sources with clang and FreeBSD kernel flags
against a FreeBSD source tree, without a FreeBSD host:

```sh
git clone --depth 1 https://github.com/freebsd/freebsd-src
SYSDIR=$PWD/freebsd-src/sys tools/kcheck.sh
```

## Debugging

* `sysctl dev.iwlng.0.debug=0xffffffff` turns on all debug messages. The
  bits are listed in `if_iwlngvar.h` (`IWL_DEBUG_*`).
* On a firmware crash the driver prints the LMAC/UMAC error log
  (error id, branch link and interrupt link addresses, last host command).
  Please include it in bug reports.
* `sysctl dev.iwlng.0.restarts` shows how often the device was restarted
  after a firmware crash.
* `sysctl dev.iwlng.0.frame_release` counts the firmware's RX reorder
  (frame release) notifications, which the driver ignores.
* `hw.iwlng.disable_11n=1` (loader tunable) falls back to 11a/b/g.

## Source layout

| File | Contents |
|---|---|
| `sys/dev/iwlng/if_iwlng.c` | PCI attach, net80211 glue, state machine, TX/RX paths, notification dispatch |
| `sys/dev/iwlng/iwlng_pcie.c` | PCIe transport: register/periphery access, power-up, DMA rings, firmware upload, host-command queue, interrupts |
| `sys/dev/iwlng/iwlng_fw.c` | Firmware TLV parsing, CPU2 paging, PHY calibration DB, NVM parsing, channel list |
| `sys/dev/iwlng/iwlng_mvm.c` | Firmware commands: PHY/MAC contexts, binding, stations, time events, power, smart FIFO, regulatory, scan, rate table |
| `sys/dev/iwlng/if_iwlngvar.h` | Softc and internal interfaces |
| `sys/dev/iwlng/if_iwlngreg.h` | Firmware/hardware interface definitions, **generated** by `tools/genreg.py` |
| `sys/modules/iwlng/Makefile` | Kernel module build |
| `share/man/man4/iwlng.4` | Manual page |

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) for how to build, test and submit a
change, and [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) for the code rules.

## Credits and licensing

The driver is BSD-3-Clause (see `LICENSE`). The firmware interface and
much of the hardware bring-up logic follow OpenBSD's `iwm(4)` (ISC license;
Stefan Sperling, genua gmbh, Fixup Software, Damien Bergamini), which is
itself based on the BSD-licensed parts of Intel's Linux iwlwifi driver.
Those notices are kept in the source files concerned. FreeBSD's own `iwm(4)`
was used as a reference for the net80211 integration.
