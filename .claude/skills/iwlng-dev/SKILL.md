---
name: iwlng-dev
description: Rules and workflow for changing the iwlng(4) FreeBSD driver for the Intel Wireless-AC 9560 in this repo. Use for any edit, review, port or debugging task that touches sys/dev/iwlng, sys/modules/iwlng, tools/genreg.py, tools/kcheck.sh or share/man/man4/iwlng.4, and when porting code from OpenBSD iwm(4) or Linux iwlwifi.
---

# iwlng driver development

The rules are in `docs/DEVELOPMENT.md` and the workflow is in
`CONTRIBUTING.md`. **Read both before your first edit in a session**, then
follow them. This file only adds what you, as the agent, must do on top of
them.

## Before editing

- Find the layer the change belongs in, using the file table in
  `docs/DEVELOPMENT.md` §2. Keep to that layering.
- For any function you change, grep its callers in `sys/dev/iwlng/`. Check
  that each caller's locking matches what the function expects: look for
  `IWL_LOCK_ASSERT`, and check whether the function sleeps (it calls
  `msleep`, `firmware_get`, or `malloc(M_WAITOK)`).
- If the change touches a firmware command or notification, open the
  upstream definition (OpenBSD `sys/dev/pci/if_iwm.c` / `if_iwmreg.h`, or
  Linux `drivers/net/wireless/intel/iwlwifi/fw/api/`) and compare the
  layout field by field. Do not guess at structure layouts, offsets or
  command versions. If you cannot see the source, say so and stop.

## Rules you must never break

These are summarised from `docs/DEVELOPMENT.md` §1. The summary does not
replace that section.

- No LinuxKPI and no `linux/*` headers.
- Never edit `sys/dev/iwlng/if_iwlngreg.h` by hand. Change `tools/genreg.py`
  instead.
- Every firmware struct you add or change gets a `CTASSERT` size check in
  `if_iwlng.c`, with the size taken from upstream.
- Firmware fields go through `htole*`/`le*toh`. Lengths and indices that
  come from the device are bounds-checked.
- Don't call anything that sleeps from the interrupt path or with the
  net80211 com lock held. The lock order is com lock, then `sc_mtx`.
- Do not add PCI IDs outside the table in `README.md`.
- Never copy GPL-only iwlwifi code. Keep the upstream copyright notices.

## After editing

1. Compile-check. On a non-FreeBSD host you need a FreeBSD source tree
   (ask the user for `SYSDIR` if you can't find one):
   `SYSDIR=<freebsd-src>/sys tools/kcheck.sh`. It has to print `OK` with no
   warnings. On FreeBSD, run `make` in `sys/modules/iwlng` instead.
2. If you added or changed a tunable, sysctl, debug bit or feature, update
   `share/man/man4/iwlng.4` (and bump `.Dd`) and the feature lists in
   `README.md` in the same change.
3. Commit messages follow `CONTRIBUTING.md` (`iwlng: ...` subject, a body
   explaining why, and the upstream source if the code was ported).

## Reporting back

- You cannot test on hardware. Say that the change was compile-checked only
  (or not built at all, if kcheck could not run). Never write that it
  "works".
- Name any firmware API version or upstream revision you checked against.
- Point out every place where behaviour depends on firmware behaviour that
  you could not check.
