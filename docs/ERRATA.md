# Commit message errata

Published history is not rewritten. This file corrects upstream citations in
commit messages that are already pushed. Later commits use the corrected
names and give the upstream revision, as [CONTRIBUTING.md](../CONTRIBUTING.md)
asks.

## Reference revisions

Use these in `Obtained from:` lines for code ported from the current
reference trees:

| Source | Revision |
|---|---|
| OpenBSD `sys/dev/pci/if_iwm.c` | r1.419 |
| Linux `drivers/net/wireless/intel/iwlwifi` | v7.4-rc7 (6320ee84a358) |
| FreeBSD `sys` (net80211, iwm, iwx, rtwn) | 424aad0e426e |

## Corrections

| Commit | Says | Should say |
|---|---|---|
| 74419f2 (M08) | `OpenBSD if_iwm.c iwm_phy_ctxt_task, iwm_update_chw` | `OpenBSD if_iwm.c r1.419 iwm_phy_ctxt_task, iwm_updatechan`. `iwl_update_chw()` itself is modelled on FreeBSD `rtwn_update_chw()` (`dev/rtwn/if_rtwn.c`). |
| 69b0bc9 (M10) | `Linux iwlwifi pcie/tx.c iwl_txq_stop / iwl_wake_queue` | `Linux iwlwifi pcie/internal.h iwl_txq_stop / iwl_trans_pcie_wake_queue` (no `iwl_wake_queue` exists). |
| 2e6c8d3 (M13) | `OpenBSD if_iwm.c iwm_set_rate_table, ieee80211_min_basic_rate` | `OpenBSD if_iwm.c r1.419 iwm_set_rate_table`; `ieee80211_min_basic_rate` is an OpenBSD net80211 function that `if_iwm.c` only calls. |
| 8f76288..d1bb3ba (M01-M17) | No upstream revision | OpenBSD sources are `if_iwm.c` r1.419, Linux and FreeBSD as in the table above. |
