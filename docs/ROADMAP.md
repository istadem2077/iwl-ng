# iwlng roadmap: matching iwlwifi on the 9560

Generated from a gap analysis against OpenBSD `iwm(4)`, Linux `iwlwifi` (mvm) and FreeBSD `net80211` (main), December 2026.
Every milestone is sized to be compile-checked without hardware; each lists what must still be verified on a real 9560.

## Summary

This is an ordered plan to bring iwlng(4) to iwlwifi-level STA capability on the 9560. It has 47 milestones in 5 phases. Each milestone is sized for one engineer in one sitting and can be compile-checked with `make` in sys/modules/iwlng and tools/kcheck.sh (-Wall -Wextra -Werror) against FreeBSD main headers.

Phases:
- **A: defects and robustness** (M01-M08)
- **B: TX throughput, ending in host-driven TX A-MPDU** (M09-M17)
- **C: capabilities: header regen, RX reporting, LDPC/STBC, VHT80, HW CCMP/GCMP** (M18-M28)
- **D: power** (M29-M33)
- **E: everything else** (M34-M47)

**Cross-area questions I settled by reading the code:**
1. **TX aggregation does not need the TX lock split.** iwl_start asserts sc_mtx (if_iwlng.c:2115-2133), and iwl_tx assigns the seqno and commits the TFD under that lock. Agg correctness therefore depends only on SSN reclaim, the QoS TID, seqno-on-commit and agg TX status. The lock split (reviewer 5's dependency) moves to Phase E as an optimisation.
2. **The firmware ADD_STA cannot be issued synchronously from ic_ampdu_rx_start.** net80211 calls it from ht_recv_action_ba_addba_request (ieee80211_ht.c:2519) on the RX delivery path. That path is iwl_deliver, run from the ithread in iwl_notif_intr (iwlng_pcie.c:2166-2191), and DEVELOPMENT.md §3 forbids host commands there. ic_addba_response is called from the same path (ieee80211_ht.c:2633). Both sessions must therefore be set up through sc_tq. RX failures are undone with ieee80211_ampdu_rx_stop_ext (:776), which sends nothing, plus an explicit DELBA via ic_send_action (args tid, initiator and reason, as ht_send_action_ba_delba parses them at :3191-3206). On TX, frames that net80211 has already tagged M_AMPDU_MPDU are routed to the AC queue until the agg queue is live.
3. **Agg-queue sequence numbers must equal the ring index** (iwm IWM_AGG_SSN_TO_TXQ_IDX, if_iwmvar.h:255; iwl_enable_txq sets ring->cur = ssn&0xff at iwlng_pcie.c:1277-1283). So the seqno must be taken with ieee80211_tx_seqno_fetch and only committed with _fetch_incr after the DMA load succeeds (ieee80211_node.h:544-546). Otherwise a map failure leaves a ring/SSN desync. Writing the seqno after software CCMP encap is safe because the CCMP AAD masks the sequence number.
4. **Hardware CCMP RX:** net80211 runs its replay check after A-MPDU reordering, in ccmp_decap (ieee80211_crypto_ccmp.c:340-349). The driver must set DECRYPTED|MIC_STRIP, keep the IV, and leave IV_STRIP and PN_VALIDATED unset, unlike iwx. The exception is non-first HW-split A-MSDU subframes: they share one PN and would otherwise be dropped as replays.
5. **VHT is blocked until the driver stops using ieee80211_node_get_txrate_dot11rate.** For VHT rates it prints a warning and returns 12 (ieee80211_node.c:3194-3207), so the typed-txrate migration (M12) comes before VHT.
6. **Reviewer corrections:**
   - IWL_TX_CMD_SEC_* is already generated (if_iwlngreg.h:2492-2498). Only the IWM_STA_KEY_* defines and the iwm_add_sta_key_* structs are missing.
   - LQ_SS_PARAMS_* and BT-coex notification layouts exist only in Linux headers. genreg.py has no extra-define mechanism, so one has to be added in M18.
   - DEVELOPMENT.md §4 (keep the 32-bit DMA limits) and §6 (no driver-side reordering or rate control) push 36-bit DMA, the driver RX reorder buffer and MiRA rate control into "deferred".
7. **No milestone can be validated on air without hardware.** Every one lists what has to be checked on hardware later.

## Milestones

| ID | Effort | Title | Depends on |
|---|---|---|---|
| M01 | S | Fix RX/TX buffer-handling defects (mbufq leak, TX tag maxsize, sched sync ordering) | - |
| M02 | S | Stop advertising features that do not work (C_PMGT, BT coex claim) | - |
| M03 | M | Harden the firmware-crash path: wake blocked commands, refuse commands after HW_ERR, restart rate limit, command-ring full check | - |
| M04 | S | RX BA session: count pending sessions, send DELBA when the firmware refuses | - |
| M05 | S | CT-kill: radio-off with a timed back-off instead of an immediate restart | M03 |
| M06 | S | rfkill and resume recovery | - |
| M07 | S | Scan: honour IEEE80211_SCAN_ACTIVE (wildcard probes) and bound off-channel time while associated | - |
| M08 | M | Channel switch and width change while associated (ic_set_channel, ic_update_chw, RUN->CSA) | - |
| M09 | M | SSN-based TX reclaim, scheduler byte-count invalidation, per-queue watchdog | M01 |
| M10 | S | Per-AC TX flow control (remove head-of-line blocking across ACs) | M09 |
| M11 | S | Put the real TID in TX_CMD and flag BAR frames | - |
| M12 | M | Typed txrate API, TX-status rate feedback from initial_rate, fixed MCS | M09 |
| M13 | S | LQ retry table robustness (BSS min basic rate, width/SGI fallback, RTS for wide rates) | M12 |
| M14 | M | Aggregation queue rings, agg TX status and BA_NOTIF reclaim (not yet reachable) | M09, M11 |
| M15 | S | Sequence numbers and queue selection for aggregated frames in iwl_tx | M11, M14 |
| M16 | M | Firmware TX-aggregation session control (iwl_sta_tx_agg and the TX side of iwl_ba_task) | M15 |
| M17 | M | Enable host-driven TX A-MPDU: net80211 ADDBA hooks and the HTC_AMPDU advertisement | M10, M12, M16 |
| M18 | S | Regenerate if_iwlngreg.h with the defines and structs that VHT, HW crypto, statistics and STBC need | - |
| M19 | S | RX rate/flag reporting (VHT decode, 40/80 MHz width, SGI, LDPC, STBC), radiotap MCS/VHT fields, per-chain RSSI | M18 |
| M20 | S | HT LDPC and STBC: advertise RX, use TX LDPC/STBC in the LQ when the peer supports it | M13, M18 |
| M21 | M | VHT PHY context (80 MHz, ctrl_pos) and VHT ADD_STA (FAT_EN_80MHZ, MIMO from the VHT MCS map, VHT A-MPDU size), not yet reachable | M08, M18 |
| M22 | M | VHT link-quality table and VHT TX status decode, not yet reachable | M12, M21 |
| M23 | M | Advertise 802.11ac: VHT caps, VHT80 channels, VHT IE in probes, SU beamformee | M19, M20, M22 |
| M24 | M | HW CCMP key install path (ADD_STA_KEY v1/v2), gated off by default | M18 |
| M25 | M | RX hardware-decrypt status handling (DEC_DONE/MIC_OK, net80211 replay check preserved, A-MSDU same-PN rule) | M24 |
| M26 | S | TX CCMP offload and enable hardware CCMP | M25 |
| M27 | S | RX TCP/UDP checksum offload for hardware-decrypted frames | M26 |
| M28 | M | GCMP-128/256 hardware offload | M26 |
| M29 | M | 802.11 station power save in firmware (MAC_PM_POWER_TABLE honouring PMGTON) and device power scheme | M02, M03 |
| M30 | S | Process STATISTICS_NOTIFICATION: real noise floor and beacon average energy | M18 |
| M31 | S | Enable firmware beacon filtering and beacon abort while associated | M29, M30 |
| M32 | S | Program the real multicast list into MCAST_FILTER_CMD | M29 |
| M33 | M | U-APSD client support | M29 |
| M34 | M | Background scan and automatic roaming | M07, M30 |
| M35 | S | Scan type selection (fragmented/mild under load) and net80211 dwell hints | M34 |
| M36 | S | Two-level missed-beacon handling and session-protection-expiry reporting | M03 |
| M37 | M | LAR/MCC part 1: parse the MCC_UPDATE response and fix channel listing under LAR | - |
| M38 | S | LAR/MCC part 2: ic_setregdomain to firmware and the MCC_CHUB_UPDATE notification | M37 |
| M39 | M | TX power: user power limit via REDUCE_TX_POWER_CMD and per-channel max power | M18 |
| M40 | S | Temperature reporting sysctl (DTS measurement notification) | M05, M18 |
| M41 | M | BT coexistence part 1: BT_COEX_NW mode and BT profile notification parsing | M18 |
| M42 | S | BT coexistence part 2: MIMO and LQ restriction under BT load | M41, M22 |
| M43 | M | Monitor mode (listener MAC context, channel tuning) | M08, M19 |
| M44 | S | Keep the last firmware error log (sysctl, devctl) | M03 |
| M45 | M | RX processing budget with taskqueue continuation | M01 |
| M46 | M | Split the TX path off the single driver mutex | M26, M45 |
| M47 | M | MSI-X interrupt mode (single vector) | M06 |

### M01: Fix RX/TX buffer-handling defects (mbufq leak, TX tag maxsize, sched sync ordering)

**Effort:** S · **Depends on:** none

These are latent memory leaks and per-packet drops in the hot path today. Each fix is independent and small.

**Tasks**

- if_iwlng.c iwl_rx_mpdu_mq (~2455): check the return value of mbufq_enqueue(ml, m). On failure, m_freem(m) and counter_u64_add(ic->ic_ierrors, 1) instead of '(void)'. In iwlng_pcie.c iwl_notif_intr (2180-2191), keep the bound but make it explicit (IWL_RX_MQ_RING_COUNT * 8 → a named IWL_RX_DELIVER_MAX). Follow OpenBSD iwm_rx_pkt/ml_enqueue (if_iwm.c ~11040-11090), which never drops silently.
- iwlng_pcie.c iwl_alloc_tx_ring (589-596): for data queues, raise maxsize from MCLBYTES to MJUMPAGESIZE (4096), which covers IEEE80211_MTU_MAX plus the crypto trailer, and keep nsegments = IWL_MAX_SCATTER - 2 and maxsegsz = MCLBYTES. Linux pcie/tx.c limits by TB count, not total size.
- if_iwlng.c iwl_tx (2048-2066): rate-limit the 'can't map mbuf' and 'could not defrag' device_printf calls with ppsratecheck(9) (DEVELOPMENT.md §7).
- iwlng_pcie.c iwl_update_sched (1960-1981): make the order PREWRITE sync after the write, with no POSTWRITE straight after it. Match OpenBSD iwm_update_sched (if_iwm.c ~6545).

**Acceptance**

- make in sys/modules/iwlng and tools/kcheck.sh build clean with -Werror
- Code review: no path in iwl_rx_mpdu_mq returns without m being owned by ml or freed
- Code review: the TX data tag for qid != IWL_DQA_CMD_QUEUE has maxsize >= 2304 + 8 + 8 bytes
- Hardware later: iperf UDP with 64-byte frames at full rate, with vmstat -m / netstat -m stable and no mbuf growth; ifconfig wlan0 mtu 2290 with a ping -s 2200 succeeds

### M02: Stop advertising features that do not work (C_PMGT, BT coex claim)

**Effort:** S · **Depends on:** none

'ifconfig powersave' is accepted today, reinitialises the VAP (ERESTART, ieee80211_ioctl.c:3088-3093) and changes nothing, because iwl_power_mac_update_mode never reads IEEE80211_F_PMGTON. DEVELOPMENT.md §6 requires a capability to be advertised only once it works.

**Tasks**

- if_iwlng.c iwl_preinit (683-689): remove IEEE80211_C_PMGT from ic_caps. M29 adds it back.
- README.md: change 'BT coexistence' to 'BT coexistence: fixed Wi-Fi-priority mode' (iwlng_mvm.c:200-210 iwl_send_bt_init_conf forces IWL_BT_COEX_WIFI). Note that powersave is unsupported. Bump .Dd in share/man/man4/iwlng.4 with the same text.

**Acceptance**

- Build clean; mandoc -Tlint share/man/man4/iwlng.4 is clean
- Hardware later: 'ifconfig wlan0 powersave' returns EOPNOTSUPP or is rejected without dropping the link

### M03: Harden the firmware-crash path: wake blocked commands, refuse commands after HW_ERR, restart rate limit, command-ring full check

**Effort:** M · **Depends on:** none

After a firmware assert, every synchronous command currently waits out its full 1 s timeout. Commands keep going to dead firmware, and a firmware that crashes during bring-up can restart-loop forever.

**Tasks**

- iwlng_pcie.c iwl_intr SW_ERR/HW_ERR branches (2255-2269): after sc_generation++, wake every sleeper on the command ring by calling wakeup(&ring->desc[i]) for i < IWL_TX_RING_COUNT on sc->txq[sc->cmdqid]. Reuse the loop already used in ring reset at iwlng_pcie.c:647. Follow OpenBSD iwm_intr + iwm_stop (if_iwm.c 10549), which sets IWM_FLAG_SHUTDOWN and wakes waiters.
- iwlng_pcie.c iwl_send_cmd (1726): also refuse with ENXIO when IWL_FLAG_HW_ERR is set. In the EWOULDBLOCK branch (1838), return ENXIO when generation != sc->sc_generation.
- iwlng_pcie.c iwl_send_cmd: return EBUSY (or ENOSPC for async) when ring->queued >= IWL_TX_RING_COUNT - 1 before writing the descriptor. Async LQ commands are issued from the interrupt path at if_iwlng.c:2240.
- if_iwlng.c iwl_restart_task (1149-1167): add sc_restart_count and sc_restart_last (ticks). After 3 restarts within 60 s, stop calling ieee80211_restart_all, print once, and leave the device stopped until the next ifconfig down/up. Skip the restart when the crash happened while IWL_FLAG_BUSY or iwl_init_hw was running (new IWL_FLAG_INIT_IN_PROGRESS set in iwl_init). Model on Linux mvm/ops.c iwl_mvm_nic_error (HW_RESTART_REQUESTED) and iwl_mvm_sw_reset.
- if_iwlng.c iwl_restart_task: call ieee80211_cancel_scan(vap) when IEEE80211_F_SCAN is set before restart_all (Linux iwl_mvm_report_scan_aborted).
- if_iwlngvar.h: add the new softc fields and the flag bit. Document a dev.iwlng.N.restarts sysctl counter in iwlng.4.

**Acceptance**

- Build clean
- Code review: every msleep(desc, ...) in iwl_send_cmd has a matching wakeup on the SW_ERR, HW_ERR and iwl_stop_device paths
- Code review: iwl_restart_task cannot call ieee80211_restart_all more than 3 times per 60 s
- Hardware later: force an assert (debugfs equivalent, or send an invalid command with a sysctl debug knob) and check that recovery takes < 2 s with no 1 s command timeouts in dmesg

### M04: RX BA session: count pending sessions, send DELBA when the firmware refuses

**Effort:** S · **Depends on:** none

iwl_ampdu_rx_start accepts the session in net80211 before the firmware ADD_STA runs (if_iwlng.c:1661-1691). On failure, iwl_ba_task only prints (1736-1744), so the peer sends A-MPDUs that are never block-acked. ic_ampdu_rx_start runs in the ithread delivery path (verified: ieee80211_ht.c:2519 via iwlng_pcie.c iwl_deliver), so it cannot sleep, and the fix has to be the async-with-rollback pattern.

**Tasks**

- if_iwlng.c iwl_ampdu_rx_start: count pending starts by including popcount(sc_ba_start_tidmask) in the IWL_MAX_RX_BA_SESSIONS check at :1672.
- iwlng_mvm.c iwl_sta_rx_agg (1076-1120): return the BAID through a new out-parameter and store it in iwl_node (in_rx_baid[tid]) for later FRAME_RELEASE diagnostics.
- if_iwlng.c iwl_ba_task (1712-1750): on iwl_sta_rx_agg failure, take a node ref on vap->iv_bss, drop IWL_LOCK, call ieee80211_ampdu_rx_stop_ext(ni, tid) and then ic->ic_send_action(ni, IEEE80211_ACTION_CAT_BA, IEEE80211_ACTION_BA_DELBA, args) with uint16_t args[3] = {tid, 0 /* recipient */, IEEE80211_REASON_UNSPECIFIED}. Argument layout per ht_send_action_ba_delba, ieee80211_ht.c:3191-3206. This replaces OpenBSD's ieee80211_addba_req_refuse (iwm_sta_rx_agg, if_iwm.c ~3440) and its device reset on error (iwm_ba_task 3714-3719).

**Acceptance**

- Build clean
- Code review: no host command is issued from iwl_ampdu_rx_start/iwl_ampdu_rx_stop; IEEE80211_LOCK and sc_mtx are not held across ic_send_action
- Hardware later: with a sysctl debug knob that forces iwl_sta_rx_agg to fail, a sniffer shows a DELBA after the ADDBA response

### M05: CT-kill: radio-off with a timed back-off instead of an immediate restart

**Effort:** S · **Depends on:** M03

A CT-kill notification currently queues an immediate full restart on a chip that is still at critical temperature (if_iwlng.c:2664-2672). This is a merged duplicate of two reviewer items.

**Tasks**

- if_iwlng.c CT_KILL_NOTIFICATION case (2664-2672): instead of setting HW_ERR and running sc_restart_task, set a new IWL_FLAG_CTKILL, enqueue a new sc_ctkill_task, and arm callout sc_ctkill_ch (callout_init_mtx with sc_mtx) for ctkill_duration (default 5 s, sysctl dev.iwlng.N.ctkill_backoff).
- New if_iwlng.c iwl_ctkill_task: ieee80211_suspend_all(ic), ieee80211_notify_radio(ic, 0), iwl_stop(sc). The callout handler enqueues an exit task that clears the flag, then calls ieee80211_notify_radio(ic, 1) and ieee80211_resume_all(ic). Reuse the pattern of iwl_rftoggle_task (1118-1147). Model on Linux mvm/tt.c iwl_mvm_enter_ctkill (16-39) and check_exit_ctkill (277-322; with TT in firmware it exits after the duration).
- iwl_parent / iwl_init: refuse to start (ENXIO) while IWL_FLAG_CTKILL is set. Drain the callout and tasks in iwl_detach_local (745).
- if_iwlngvar.h: new flag, callout and tasks. Document in iwlng.4.

**Acceptance**

- Build clean; WITNESS code review: callout uses sc_mtx, tasks take IEEE80211 locks only via suspend/resume_all without sc_mtx held
- Hardware later: firmware temperature-test mode or a heat gun; the radio stays off for the back-off and comes back once

### M06: rfkill and resume recovery

**Effort:** S · **Depends on:** none

If the interface is brought up while the kill switch is on, it stays dead after release (iwl_parent 1081-1113 plus iwl_rftoggle_task 1118-1147). The RF_KILL interrupt is not re-armed after S3 (iwl_resume 832-843).

**Tasks**

- if_iwlng.c iwl_parent: when start is refused because of rfkill, record sc->sc_rfkill_pending_start = 1.
- if_iwlng.c iwl_rftoggle_task: on release, if sc_rfkill_pending_start is set, call ieee80211_start_all(ic) instead of only ieee80211_resume_all. Follow OpenBSD iwm_init_task re-init on toggle (if_iwm.c 9501-9593).
- if_iwlng.c iwl_resume: when no VAP is running, call iwl_start_hw/iwl_enable_rfkill_int (iwlng_pcie.c:696-702) and iwl_check_rfkill to resync IWL_FLAG_RFKILL. Treat a 0xffffffff CSR read as device gone (DEVELOPMENT.md §4). Model on Linux pcie/drv.c _iwl_pci_resume (1221-1310) and FreeBSD iwm_resume (dev/iwm/if_iwm.c 7057-7107).
- if_iwlng.c iwl_rx_pkt: handle IWL_CARD_STATE_NOTIFICATION (if_iwlngreg.h:892) by enqueueing sc_rftoggle_task.

**Acceptance**

- Build clean
- Code review: iwl_resume never touches registers before pci_write_config(0x41) and the NIC is awake; tasks are serialised on sc_tq
- Hardware later: kill switch on, ifconfig up, switch off, and the link comes up; suspend/resume with the interface down, then toggle the switch, and the state is reported

### M07: Scan: honour IEEE80211_SCAN_ACTIVE (wildcard probes) and bound off-channel time while associated

**Effort:** S · **Depends on:** none

Every broadcast scan is passive with 110 ms dwell (iwlng_mvm.c:1709-1712), so hidden SSIDs are never found. A user scan while associated leaves the BSS channel for seconds (max_out_time=0, iwlng_mvm.c:1653-1654/1668-1669). bgscan (M34) needs both fixes.

**Tasks**

- iwlng_mvm.c iwl_umac_scan (1610-1740): pass ss (or the flags) in. Set IWL_UMAC_SCAN_GEN_FLAGS_PASSIVE only when ss_nssid == 0 and (ss_flags & IEEE80211_SCAN_ACTIVE) == 0. For active broadcast, send the wildcard SSID (zero-length SSID in the probe template built by iwl_fill_probe_req 1493) and use a non-zero ssid bitmap in iwl_umac_scan_fill_channels (1459). Keep IEEE80211_CHAN_PASSIVE channels passive per channel. Follow Linux mvm/scan.c iwl_mvm_scan_umac_flags (PASSIVE only when n_ssids == 0) and iwl_mvm_build_scan_probe.
- iwlng_mvm.c iwl_umac_scan: when the vap is in RUN (new 'assoc' argument from iwl_scan_start, if_iwlng.c:1754), set max_out_time = 120 and suspend_time = 120 (TU) in the v1/v2/v7+ request variants, as OpenBSD iwm_umac_scan(sc, bgscan) does (if_iwm.c 8033-8047) and Linux scan_timing[] (scan.c 59-79).

**Acceptance**

- Build clean; CTASSERTs unchanged
- Code review: every scan request variant (version from the fw cmd-version table) sets max_out_time/suspend_time when associated
- Hardware later: 'ifconfig wlan0 scan' completes in < 2 s on 2.4+5 GHz and lists a hidden-SSID AP; associated scan does not cause beacon-loss disconnects

### M08: Channel switch and width change while associated (ic_set_channel, ic_update_chw, RUN->CSA)

**Effort:** M · **Depends on:** none

After a CSA the firmware stays on the old channel for non-HT links (iwl_set_channel is a no-op at 1828-1831; iwl_run retunes only HT at 1443-1457). 40-to-20 MHz changes are ignored. VHT (M21) extends this same recompute path, so it comes first.

**Tasks**

- if_iwlng.c: add iwl_update_phy_for_node(sc, in), which recomputes sco from ni->ni_chan and calls iwl_phy_ctxt_update (iwlng_mvm.c:597), then iwl_add_sta_cmd(sc, in, 1) for FAT_EN, then iwl_setrates(sc, in, 0). Port of OpenBSD iwm_phy_ctxt_task (if_iwm.c 3480-3535).
- if_iwlng.c iwl_set_channel: when the vap is in RUN or CSA and sc_flags has IWL_FLAG_STA_ACTIVE, take IWL_LOCK and call iwl_update_phy_for_node. net80211 calls it from ic_chan_task context (ieee80211_proto.c:1853), which may sleep.
- if_iwlng.c: install ic->ic_update_chw = iwl_update_chw (runs from the chw task, ieee80211_proto.c:1858-1866), which calls iwl_update_phy_for_node. Model on FreeBSD rtwn_update_chw (dev/rtwn/if_rtwn.c:294).
- if_iwlng.c iwl_newstate (1558-1644): treat RUN->CSA as a no-op (keep MAC/STA/quota) instead of running iwl_run_stop, and CSA->RUN as 'retune only'. Linux iwl_mvm_pre/post_channel_switch (mac80211.c 5454/1514) does not tear down the MAC.
- Re-validate vap->iv_state after re-taking IEEE80211_LOCK in iwl_newstate (generation check, as OpenBSD iwm_newstate_task 9508 does).

**Acceptance**

- Build clean
- Code review: iwl_set_channel/iwl_update_chw never run host commands with IEEE80211_LOCK held; both check IWL_FLAG_STOPPED/DETACHING
- Hardware later: hostapd AP with 'chan_switch' on legacy, HT20 and HT40; the link survives; an HT40-to-HT20 op-mode change leaves the LQ with no 40 MHz rates

### M09: SSN-based TX reclaim, scheduler byte-count invalidation, per-queue watchdog

**Effort:** M · **Depends on:** M01

iwl_rx_tx_cmd frees only hdr.idx (2236-2252) and returns early on frame_count != 1 (2199-2201). A lost response leaks the mbuf and node reference and stalls the queue. Both later agg milestones are built on this reclaim helper.

**Tasks**

- iwlng_pcie.c: add iwl_txq_advance(sc, ring, idx), which frees every slot from ring->tail up to (excluding) idx. It unmaps, calls ieee80211_tx_complete(ni, m, status), decrements queued, calls iwl_reset_sched and advances ring->tail. Port of OpenBSD iwm_txq_advance (if_iwm.c 5696) and iwm_reset_sched (6574), the latter writing the BC table entry for idx (and its duplicate below IWL_TFD_QUEUE_SIZE_BC_DUP) to 1.
- if_iwlng.c iwl_rx_tx_cmd (2184-2263): validate len >= sizeof(*tx_resp) + frame_count * sizeof(struct iwl_agg_tx_status) + 4. Read ssn = le32toh(*(uint32_t *)(&tx_resp->status + frame_count)) & 0xfff. Do ratectl on hdr.idx, mark that slot's completion status, then call iwl_txq_advance(sc, ring, ssn & (IWL_TX_RING_COUNT-1)). Follow iwm_rx_tx_cmd's non-agg branch (if_iwm.c 5876-5884) and Linux iwl_mvm_rx_tx_cmd_single to iwl_trans_reclaim (mvm/tx.c 1571-1586).
- if_iwlngvar.h: add IWL_AGG_SSN_TO_TXQ_IDX(x) ((x) & (IWL_TX_RING_COUNT - 1)) and make sc_tx_timer an int array [IWL_NTXQ]. iwl_start/iwl_raw_xmit set sc_tx_timer[qid], and iwl_rx_tx_cmd clears sc_tx_timer[qid]. iwl_watchdog (1170-1190) loops over the queues. Follow OpenBSD sc_tx_timer[qid] (if_iwm.c 5862) and iwm_clear_oactive (5889).

**Acceptance**

- Build clean
- Code review: ring->tail is advanced only by iwl_txq_advance; no slot is freed twice (txd->m == NULL guard); index math is modulo IWL_TX_RING_COUNT; ieee80211_tx_complete is called exactly once per mbuf
- Code review: responses with frame_count > 1 on a non-agg queue are rejected the way iwm does (qid < FIRST_AGG && frame_count > 1)
- Hardware later: 24 h iperf with netstat -m and vmstat -z showing no growth in ieee80211_node refs; the watchdog fires when one AC is wedged with a debug knob

### M10: Per-AC TX flow control (remove head-of-line blocking across ACs)

**Effort:** S · **Depends on:** M09

iwl_start stops all ACs when any ring passes HIMARK (if_iwlng.c:2122), and iwl_raw_xmit drops management frames for the same reason (2170-2174).

**Tasks**

- if_iwlngvar.h: replace sc_snd with struct mbufq sc_snd[WME_NUM_AC] (init and drain in iwl_attach and iwl_xmit_queue_drain, 1042).
- if_iwlng.c iwl_transmit (2135): enqueue to sc_snd[M_WME_GETAC(m)]. iwl_start (2115) loops over the ACs from VO down and dequeues only from ACs whose ring bit is clear in qfullmsk.
- if_iwlng.c iwl_raw_xmit: check only (1 << (IWL_DQA_MIN_MGMT_QUEUE + WME_AC_VO)) in qfullmsk. iwl_rx_tx_cmd/iwl_txq_advance call iwl_start when any bit clears, not only when qfullmsk == 0. This follows the Linux per-txq stop/wake model (pcie/tx.c iwl_txq_stop / iwl_wake_queue); OpenBSD has no per-AC split.

**Acceptance**

- Build clean
- Code review: EAPOL (M_EAPOL) and management frames can never be starved by a full BK/BE ring
- Hardware later: saturate BK with iperf -S 0x20 while pinging with VO TOS; ping latency stays bounded

### M11: Put the real TID in TX_CMD and flag BAR frames

**Effort:** S · **Depends on:** none

tid_tspec is IWL_TID_NON_QOS for all data, including QoS data (if_iwlng.c:2020-2021). Firmware per-TID accounting and BA are wrong without it, and it is a prerequisite for TX aggregation.

**Tasks**

- if_iwlng.c iwl_tx: for type DATA with IEEE80211_QOS_HAS_SEQ(wh), set tid = ieee80211_gettid(wh) and tx->tid_tspec = tid. Non-QoS data keeps IWL_TID_NON_QOS, management keeps IWL_MAX_TID_COUNT. Follow Linux mvm/tx.c iwl_mvm_set_tx_cmd (164-195) and OpenBSD iwm_tx (if_iwm.c 6702-6770).
- if_iwlng.c iwl_tx: for a control BAR (IEEE80211_FC0_SUBTYPE_BAR), set IWL_TX_CMD_FLG_BAR (if_iwlngreg.h:2470) and tid_tspec from the BAR control field (Linux iwl_mvm_set_tx_cmd BAR branch). Also clear IWL_TX_CMD_FLG_SEQ_CTL for control frames.
- if_iwlng.c iwl_tx: stash tid in struct iwl_tx_data (if_iwlngvar.h) for later agg status accounting.

**Acceptance**

- Build clean
- Code review: ieee80211_gettid is called only when the frame has a QoS control field
- Hardware later: a sniffer shows correct QoS TID; no firmware assert on QoS/non-QoS mixes

### M12: Typed txrate API, TX-status rate feedback from initial_rate, fixed MCS

**Effort:** M · **Depends on:** M09

ieee80211_node_get_txrate_dot11rate prints a warning and returns 12 for VHT rates (net80211 ieee80211_node.c:3194-3207, verified), which blocks VHT. Ratectl currently drops every completion after a rate change (if_iwlng.c:2219-2220) and ignores tx_resp->initial_rate. A fixed MCS is ignored (1898-1900).

**Tasks**

- if_iwlngvar.h: replace in_lq_rate (uint8_t, :298) and iwl_tx_data.txrate with struct ieee80211_node_txrate. Add an iwl_txrate_eq() helper.
- if_iwlng.c iwl_tx (1898-1907) and iwlng_mvm.c iwl_set_rate_table/iwl_setrates (1804-1908): use ieee80211_node_get_txrate(ni, &txr) and switch on txr.type. Pattern: FreeBSD iwx iwx_rs_update_node_txrate (dev/iwx/if_iwx.c 7423-7480).
- if_iwlng.c iwl_rx_tx_cmd: decode le32toh(tx_resp->initial_rate) (if_iwlngreg.h:2702) to a dot11rate/MCS. Always call ieee80211_ratectl_tx_complete with IEEE80211_RATECTL_STATUS_FINAL_RATE when the frame used the LQ. Count LQ/ratectl mismatches and resend the LQ after more than 15, as OpenBSD iwm_ht_single_rate_control does with lq_rate_mismatch (if_iwm.c 5507-5550). Move the async iwl_setrates out of the interrupt path into a new sc_setrates_task on sc_tq.
- if_iwlng.c iwl_tx and iwlng_mvm.c iwl_setrates: when tp->ucastrate has IEEE80211_RATE_MCS, build a single-entry LQ with that MCS and skip ratectl. Follow OpenBSD iwm_media_change / sc_fixed_ridx (if_iwm.c 9478-9505).

**Acceptance**

- Build clean; grep finds no remaining call to ieee80211_node_get_txrate_dot11rate in sys/dev/iwlng
- Code review: no host command is issued from iwl_intr context except through sc_tq
- Hardware later: AMRR converges to the same or higher MCS as before in a fixed setup; 'ifconfig wlan0 ucastrate mcs7' pins MCS7 in radiotap TX

### M13: LQ retry table robustness (BSS min basic rate, width/SGI fallback, RTS for wide rates)

**Effort:** S · **Depends on:** M12

All 16 HT retries keep 40 MHz and SGI, there is no RTS, and the tail floor can be a rate the AP does not support (iwlng_mvm.c:1816-1871).

**Tasks**

- iwlng_mvm.c iwl_set_rate_table: compute ridx_min from ieee80211_min_basic_rate-equivalent over ni->ni_rates entries with IEEE80211_RATE_BASIC, using the existing iwl_ack_rates helper (638-721). Never emit CCK in the tail when the BSS has no CCK basic rate. Port of OpenBSD iwm_set_rate_table (if_iwm.c 9344-9433, iwm_rval2ridx(ieee80211_min_basic_rate) at 9359).
- iwlng_mvm.c iwl_set_rate_table: set CHAN_WIDTH_40 and SGI only on entries j <= 1. Set IWL_RATE_MCS_RTS_REQUIRED_MSK (if_iwlngreg.h:2371-2372) on 40 MHz entries (iwm 9389-9399).

**Acceptance**

- Build clean
- Code review: a unit-style walk-through (comment table in the commit message) of LQ contents for an 11g-only BSS, an HT20 BSS and an HT40 BSS
- Hardware later: no 1 Mb/s retries toward a 2.4 GHz BSS with 11b disabled (sniffer)

### M14: Aggregation queue rings, agg TX status and BA_NOTIF reclaim (not yet reachable)

**Effort:** M · **Depends on:** M09, M11

This adds the receive side of TX aggregation before any session can start, so it can be reviewed in isolation. IWL_NTXQ has no room for queues 10..17 (if_iwlngvar.h:115 vs if_iwlngreg.h:832-833). BA_NOTIF is dropped at if_iwlng.c:2603.

**Tasks**

- if_iwlngvar.h: IWL_NTXQ = IWL_LAST_AGG_TX_QUEUE + 1. Allocate and free the extra rings in iwl_attach/iwl_detach_local through the existing iwl_alloc_tx_ring. iwl_reset_tx_ring covers them. Check that qfullmsk, qenablemsk and tfd_queue_msk widths (int/uint32_t) still fit.
- if_iwlng.c iwl_rx_tx_cmd: accept qid up to IWL_LAST_AGG_TX_QUEUE. For agg queues, call a new iwl_ampdu_tx_done that walks frame_count iwl_agg_tx_status entries (if_iwlngreg.h ~2651-2720) and reports aggregate stats with ieee80211_ratectl_tx_update (IEEE80211_RATECTL_TX_STATS_* nframes/nsuccess/nretries), then iwl_txq_advance to ssn. Port of OpenBSD iwm_ampdu_tx_done (if_iwm.c 5714) plus Linux iwl_mvm_rx_tx_cmd_agg (mvm/tx.c 1850).
- if_iwlng.c: new iwl_rx_ba_notif handling IWL_BA_NOTIF with struct iwl_ba_notif (if_iwlngreg.h:2740-2754). Validate sta_id == IWL_STATION_ID, tid < IWL_MAX_TID_COUNT and scd_flow == IWL_FIRST_AGG_TX_QUEUE + tid. Reclaim with iwl_txq_advance(IWL_AGG_SSN_TO_TXQ_IDX(le16toh(scd_ssn))) and feed txed/txed_2_done to ratectl. Port of OpenBSD iwm_rx_compressed_ba (if_iwm.c 5949, with the bitmap caveat at 5985-5995) and Linux iwl_mvm_rx_ba_notif's non-new-TX-API branch (mvm/tx.c 2070).
- if_iwlng.c iwl_rx_pkt (2603-2607): keep ignoring IWL_FRAME_RELEASE/IWL_BAR_FRAME_RELEASE, but count them in a dev.iwlng.N.frame_release sysctl so the deferred driver-reorder question can be answered on hardware.
- if_iwlng.c: CTASSERT(sizeof(struct iwl_ba_notif) == 24) and the agg status size, from OpenBSD if_iwmreg.h.

**Acceptance**

- Build clean with new CTASSERTs
- Code review: every index from the firmware (qid, tid, scd_ssn, frame_count) is bounds-checked before use (DEVELOPMENT.md rule 6)
- No behaviour change yet: HTC_AMPDU still not advertised

### M15: Sequence numbers and queue selection for aggregated frames in iwl_tx

**Effort:** S · **Depends on:** M11, M14

Latent defect: M_AMPDU_MPDU frames skip seqno assignment (if_iwlng.c:1911-1912), while net80211 zeroes i_seq for them (ieee80211_output.c:1817-1834). On an agg queue the seqno must equal the ring index, or the SCD desyncs.

**Tasks**

- if_iwlngvar.h iwl_node: add in_agg_qready bitmask (per TID) and in_agg_ssn[tid].
- if_iwlng.c iwl_tx: for M_AMPDU_MPDU with tid's in_agg_qready bit set, use qid = IWL_FIRST_AGG_TX_QUEUE + tid. Take seq = ieee80211_tx_seqno_fetch(ni, tid) without incrementing (ieee80211_node.h:546) and KASSERT/verify (seq & 0xff) == ring->cur; on a mismatch, drop the frame and schedule a session stop. Write seq into the header copy inside the TX command after bus_dmamap_load succeeds, then commit with ieee80211_tx_seqno_fetch_incr(ni, tid). Writing after software CCMP is safe because the CCMP AAD masks the sequence number.
- if_iwlng.c iwl_tx: M_AMPDU_MPDU frames whose agg queue is not ready go to the AC queue and get ieee80211_output_seqno_assign(ni, tid, m) as normal frames. This covers the window between net80211 marking the session RUNNING and the deferred firmware setup.
- Follow OpenBSD iwm_tx (if_iwm.c 6702-6770, ni_qos_txseqs on the agg queue) and Linux iwl_mvm_tx_mpdu (mvm/tx.c 1072).

**Acceptance**

- Build clean
- Code review: the seqno counter is incremented only after the TFD commit point; no path can bump ni_txseqs[tid] for a frame that is not queued
- Code review: SEQ_CTL flag semantics unchanged for non-agg frames

### M16: Firmware TX-aggregation session control (iwl_sta_tx_agg and the TX side of iwl_ba_task)

**Effort:** M · **Depends on:** M15

This is the sleeping firmware part of starting and stopping a TX BA session. net80211 delivers ADDBA responses in the ithread, so the work runs on sc_tq.

**Tasks**

- iwlng_mvm.c: new iwl_sta_tx_agg(sc, in, tid, ssn, start). On start: iwl_enable_txq(sc, IWL_STATION_ID, IWL_FIRST_AGG_TX_QUEUE + tid, iwl_ac_to_tx_fifo[TID_TO_WME_AC(tid)], 1, tid, ssn) (iwlng_pcie.c:1271), then ADD_STA modify with IWL_STA_MODIFY_QUEUES | IWL_STA_MODIFY_TID_DISABLE_TX, clearing the tid bit in in->tid_disable_ampdu and adding the queue to in->tfd_queue_msk. On stop: ADD_STA to set the disable bit again, then iwl_flush_tx_path (iwlng_mvm.c:1159) for that queue. Keep the queue enabled, because the firmware panics if an agg queue is disabled while the session is up (OpenBSD if_iwm.c 3654-3660). Port of OpenBSD iwm_sta_tx_agg (if_iwm.c 3545), including the SCD SSN workaround at 3615-3640 for re-enabling a queue that is already enabled. Linux equivalents: iwl_mvm_sta_tx_agg_start/_oper/_stop (sta.c 3083/3188/3341).
- iwlng_mvm.c iwl_add_sta_cmd (941-1020): take tid_disable_tx and tfd_queue_msk from iwl_node instead of the constant 0xffff set at if_iwlng.c:1272/1343/1395.
- if_iwlng.c iwl_ba_task: add sc_ba_tx_start_tidmask/sc_ba_tx_stop_tidmask. On start success, set in_agg_qready under IWL_LOCK (ssn = ieee80211_tx_seqno_fetch(ni, tid) read under the same lock). On failure, drop the lock and call ieee80211_ampdu_stop(ni, tap, IEEE80211_REASON_UNSPECIFIED) (ieee80211_ht.c:2851), which sends DELBA. Follow OpenBSD iwm_ba_task (if_iwm.c 3668).
- iwlng_mvm.c iwl_setrates (1895-1907): set agg_frame_cnt_limit (0x3f for HT nodes) alongside agg_time_limit, as iwm_setrates does.
- iwl_flush_sta/iwl_run_stop: include agg queues in the flush mask and clear in_agg_qready.

**Acceptance**

- Build clean
- Code review: every path that sets in_agg_qready holds sc_mtx and observes ring->cur == ssn & 0xff; teardown never disables an agg queue in the SCD
- Code review: tid -> FIFO mapping matches iwm (iwm_ac_to_tx_fifo)

### M17: Enable host-driven TX A-MPDU: net80211 ADDBA hooks and the HTC_AMPDU advertisement

**Effort:** M · **Depends on:** M10, M12, M16

This is the main throughput item. net80211 sends ADDBA itself when IEEE80211_HTC_AMPDU is set (ieee80211_output.c:217-235). The iwn/iwm model applies here, not iwx's firmware-negotiated one (if_iwx.c:11044-11070).

**Tasks**

- if_iwlng.c iwl_preinit (726-729): save and override ic_addba_request, ic_addba_response, ic_addba_stop and ic_bar_response. iwl_addba_response chains to the saved default. If status is SUCCESS and IEEE80211_AGGR_RUNNING was set, queue the TX start for tid on sc_tq. It must not sleep: it runs in the RX path (ieee80211_ht.c:2633). Model on FreeBSD iwn_addba_response (dev/iwn/if_iwn.c:7571) and iwn_ampdu_tx_start (7599).
- if_iwlng.c iwl_addba_stop: clear in_agg_qready under IWL_LOCK, queue the TX stop task, and chain to the saved default (iwn_ampdu_tx_stop 7638). iwl_bar_response chains, and on failure calls ieee80211_ampdu_stop.
- if_iwlng.c iwl_setup_ht: add IEEE80211_HTC_AMPDU. Remove the comment at 620-622.
- README.md and share/man/man4/iwlng.4: list TX A-MPDU; add a hw.iwlng.ampdu_tx tunable (default 1) as a kill switch. Bump .Dd.

**Acceptance**

- Build clean; mandoc -Tlint clean
- Code review: no host command in any ic_addba_* hook; IEEE80211_LOCK is not taken with sc_mtx held
- Hardware later: iperf TCP down/up against an HT40 2x2 AP shows ADDBA in a sniffer and aggregated PPDUs; TCP up >= 2x pre-change; 1 h soak without firmware assert; DELBA from the AP tears down cleanly

### M18: Regenerate if_iwlngreg.h with the defines and structs that VHT, HW crypto, statistics and STBC need

**Effort:** S · **Depends on:** none

genreg.py drops IWM_RATE_VHT*, IWM_STA_KEY* and IWM_DTS_* (tools/genreg.py:50-54), and its KEEP_STRUCTS list lacks the add_sta_key and statistics structs (25-40). LQ_SS_PARAMS_* bits exist only in Linux fw/api/rs.h, which is dual GPL/BSD; genreg has no extra-define mechanism. Doing this once avoids regenerating the header in every feature milestone.

**Tasks**

- tools/genreg.py DROP regex: remove RATE_VHT, STA_KEY and DTS_ from the alternation.
- tools/genreg.py KEEP_STRUCTS: add iwm_add_sta_key_common, iwm_add_sta_key_cmd_v1, iwm_add_sta_key_cmd (OpenBSD if_iwmreg.h 6389-6430), iwm_statistics_rx_non_phy (3531), iwm_notif_statistics (3696) and its member structs, and iwm_dts_measurement_notif if present.
- tools/genreg.py: add an EXTRA_DEFINES block appended verbatim with a provenance comment for the Linux BSD-3-Clause-licensed constants LQ_SS_PARAMS_VALID / LQ_SS_STBC_1SS_ALLOWED / LQ_SS_BFER_ALLOWED (Linux fw/api/rs.h 780-814) and IWL_UCODE_TLV_CAPA_TLC_OFFLOAD = 43 (fw/file.h:366). Check the SPDX of each source file first (DEVELOPMENT.md rule 8).
- Regenerate sys/dev/iwlng/if_iwlngreg.h, diff it, and commit the generator and header together (DEVELOPMENT.md rule 3).
- if_iwlng.c: add CTASSERTs for the new structs with sizes from upstream (iwm_add_sta_key_cmd_v1 / v2, iwm_notif_statistics v8).
- iwlng_fw.c capability parsing: log (bootverbose) whether CAPA_TLC_OFFLOAD (43) is set, so the deferred TLC question is answered at attach.

**Acceptance**

- python3 tools/genreg.py reproduces the committed header byte-for-byte
- Build clean with the new CTASSERTs; no existing CTASSERT changes

### M19: RX rate/flag reporting (VHT decode, 40/80 MHz width, SGI, LDPC, STBC), radiotap MCS/VHT fields, per-chain RSSI

**Effort:** S · **Depends on:** M18

iwl_plcp2rate mis-decodes VHT PPDUs (VHT MCS1 reported as 48 Mb/s, if_iwlng.c:2279-2303). Width, STBC and LDPC are never reported (2429-2437). Radiotap puts MCS in the legacy rate field (2452) and takes the channel from ic_curchan (2448).

**Tasks**

- if_iwlng.c iwl_plcp2rate / iwl_rx_mpdu_mq: on IWL_RATE_MCS_VHT_MSK, set IEEE80211_RX_F_VHT, c_vhtnss = ((rnf & IWL_RATE_VHT_MCS_NSS_MSK) >> NSS_POS) + 1 and c_vhtmcs = rnf & IWL_RATE_VHT_MCS_RATE_CODE_MSK. Set c_width from IWL_RATE_MCS_CHAN_WIDTH_MSK (IEEE80211_RX_FW_40MHZ/80MHZ), IEEE80211_RX_F_LDPC from IWL_RATE_MCS_LDPC_MSK and IEEE80211_RX_F_STBC from the STBC bits. Model on OpenBSD iwm_rx_frame's RATE_MCS_VHT_MSK handling (if_iwm.c ~5658/5755/5806) and Linux mvm/rxmq.c iwl_mvm_rx_fill_status.
- if_iwlngvar.h iwl_rx_radiotap_header: add IEEE80211_RADIOTAP_MCS (and VHT) fields with correct alignment. Fill wr_chan_flags from ieee80211_find_channel(ic, rxs.c_freq, ...) rather than ic_curchan. Model on FreeBSD iwn/rtwn radiotap MCS.
- if_iwlng.c: store energy_a/energy_b per node and install ic_node_getmimoinfo (ieee80211_var.h:354) to report per-chain RSSI. Keep SISO TX on antenna B, as iwm_setrates does for BT coex (if_iwm.c 9463-9467).

**Acceptance**

- Build clean; radiotap header has CTASSERT-free but documented alignment and the PRESENT bitmap updated
- Hardware later: 'tcpdump -i wlan0 -y IEEE802_11_RADIO' shows MCS/BW/SGI; ifconfig wlan0 list sta shows sane rates; 'wlandebug' shows no rate 0

### M20: HT LDPC and STBC: advertise RX, use TX LDPC/STBC in the LQ when the peer supports it

**Effort:** S · **Depends on:** M13, M18

The JF RF supports LDPC and STBC (Linux cfg/rf-jf.c:72-77), but ic_htcaps omits them (if_iwlng.c:612-619) and the LQ never sets them.

**Tasks**

- if_iwlng.c iwl_setup_ht: add IEEE80211_HTCAP_LDPC | IEEE80211_HTC_TXLDPC and IEEE80211_HTCAP_RXSTBC_1STREAM. Add IEEE80211_HTCAP_TXSTBC when iwl_mimo_enabled(sc). Follow Linux iwl_init_ht_hw_capab (iwl-nvm-utils.c 69/76).
- iwlng_mvm.c iwl_set_rate_table: OR IWL_RATE_MCS_LDPC_MSK into HT (later VHT) entries only when ni->ni_htcap & IEEE80211_HTCAP_LDPC (or VHT RXLDPC). Follow Linux rs.c 2823-2844 / 834-835.
- iwlng_mvm.c iwl_setrates (1886-1907): when iwl_fw_has_api(sc, IWL_UCODE_TLV_API_LQ_SS_PARAMS) and the peer advertises RX STBC and 2 TX chains are present, write lq->bf_params (Linux ss_params at the same offset: if_iwlngreg.h:2447-2464 vs Linux fw/api/rs.h:842-859) = htole32(LQ_SS_PARAMS_VALID | LQ_SS_STBC_1SS_ALLOWED). Follow Linux rs_set_lq_ss_params (rs.c 3510-3600); do not port its BFER logic.

**Acceptance**

- Build clean
- Code review: LDPC/STBC TX is gated on peer caps and the firmware API bit; RX caps are gated on NVM sku_cap_mimo_disable for TXSTBC
- Hardware later: sniffer shows LDPC-coded frames toward an LDPC AP; no regression toward a non-LDPC AP

### M21: VHT PHY context (80 MHz, ctrl_pos) and VHT ADD_STA (FAT_EN_80MHZ, MIMO from the VHT MCS map, VHT A-MPDU size), not yet reachable

**Effort:** M · **Depends on:** M08, M18

This is the second of three VHT pieces that must all land before VHT is advertised (M23). Today iwl_phy_ctxt_chan only does 20 or 40 MHz (iwlng_mvm.c:522-538).

**Tasks**

- iwlng_mvm.c iwl_phy_ctxt_chan / iwl_phy_ctxt_cmd (522-597; both UHB and non-UHB variants at 563-597): take a vht_chan_width argument. For IEEE80211_IS_CHAN_VHT80(chan), set IWL_PHY_VHT_CHANNEL_MODE80 and ctrl_pos from ni->ni_vht_chan1 - primary (+-2 / +-6 -> BELOW/ABOVE pos). Port of OpenBSD iwm_phy_ctxt_cmd_data (if_iwm.c 6116-6158) and iwm_get_vht_ctrl_pos (6161-6191).
- if_iwlngvar.h struct iwl_phy_ctxt: add vht_chan_width. if_iwlng.c iwl_run (1444-1457) and M08's iwl_update_phy_for_node pass it, using ieee80211_vht_check_tx_vht80 (ieee80211_vht.c:1021).
- iwlng_mvm.c iwl_add_sta_cmd (975-1020): add the VHT branch. MIMO2 when the VHT RX MCS map of the peer (ni_vht_mcsinfo/ni_vht_tx_map) has SS2 != NOT_SUPPORTED; FAT_EN_80MHZ when the channel is VHT80; max agg size from IEEE80211_VHTCAP_MAX_A_MPDU_LENGTH_MASK of ni_vhtcap. Port of the iwm_add_sta_cmd VHT branch (if_iwm.c 7290-7330).

**Acceptance**

- Build clean
- Code review: ctrl_pos derivation table matches iwm_get_vht_ctrl_pos for all 5 GHz VHT80 blocks (36-48, 52-64, 100-112, 116-128, 132-144, 149-161)
- No caps advertised yet, so there is no runtime change

### M22: VHT link-quality table and VHT TX status decode, not yet reachable

**Effort:** M · **Depends on:** M12, M21

Under VHT, net80211 hands out IEEE80211_NODE_TXRATE_VHT rates, which iwl_set_rate_table would turn into a legacy-only LQ (iwlng_mvm.c:1804-1872). A mismatch between the LQ and the PHY context makes the firmware assert.

**Tasks**

- iwlng_mvm.c: new iwl_set_rate_table_vht(sc, in, lq). Entries use IWL_RATE_MCS_VHT_MSK | mcs | ((nss-1) << IWL_RATE_VHT_MCS_NSS_POS), ANT_AB for NSS2, and 80/40 MHz width plus SGI on the first tries with RTS_REQUIRED, stepping down MCS/NSS/width after that. No MCS9 at 20 MHz (validate with ieee80211_vht_node_check_tx_valid_mcs, ieee80211_vht.c:1135). Port of OpenBSD iwm_set_rate_table_vht (if_iwm.c 9259-9341).
- iwlng_mvm.c iwl_setrates: dispatch on txr.type == IEEE80211_NODE_TXRATE_VHT (as iwm_setrates does, if_iwm.c 9436-9475).
- if_iwlng.c iwl_rx_tx_cmd/iwl_ampdu_tx_done: decode VHT initial_rate into a struct ieee80211_node_txrate for ratectl feedback (iwm_vht_single_rate_control, if_iwm.c 5552-5613, decode only).

**Acceptance**

- Build clean
- Code review: LQ width never exceeds the PHY context width (assertion against sc_phyctxt[].vht_chan_width/sco); single_stream_ant_msk stays antenna B

### M23: Advertise 802.11ac: VHT caps, VHT80 channels, VHT IE in probes, SU beamformee

**Effort:** M · **Depends on:** M19, M20, M22

This milestone switches VHT on once the PHY context, ADD_STA, LQ and RX reporting are all in place (M19, M21, M22). DEVELOPMENT.md §6 requires advertising only then.

**Tasks**

- if_iwlng.c iwl_setup_ht (or a new iwl_setup_vht): when sc_nvm.sku_cap_11ac_enable (parsed at iwlng_fw.c:1165), set ic_flags_ext |= IEEE80211_FEXT_VHT. Set ic_vht_cap.vht_cap_info (non-zero, FreeBSD PR 274156) = MAX_MPDU_LENGTH_3895 | SHORT_GI_80 | RXLDPC | TXSTBC (if 2 TX) | RXSTBC_1 | MAX_A_MPDU_LENGTH_EXPONENT 7 | SU_BEAMFORMEE_CAPABLE | 3 << BEAMFORMEE_STS_SHIFT | RX/TX antenna pattern consistency. Set supp_mcs rx/tx maps to MCS0-9 for ic_rxstream/ic_txstream. Follow OpenBSD iwm_attach (if_iwm.c 12010-12015) and iwm_setup_vht_rates (3151-3176), FreeBSD iwx (if_iwx.c 10632-10654) and Linux iwl_init_vht_hw_capab (iwl-nvm-parse.c 454-546). Leave MU beamformee off.
- iwlng_fw.c iwl_getradiocaps (1240-1308): use ieee80211_add_channel_cbw with NET80211_CBW_FLAG_HT40 / VHT80 derived from IWL_NVM_CHANNEL_40MHZ/80MHZ (if_iwlngreg.h:1107-1108), and set IEEE80211_MODE_VHT_5GHZ in the band bitmap. Pattern: FreeBSD iwx_init_channel_map (if_iwx.c 3236-3275).
- iwlng_mvm.c iwl_fill_probe_req (1493-1580): append the VHT cap IE with ieee80211_add_vhtcap (ieee80211_vht.c:750) for 5 GHz, after checking buffer space (iwm if_iwm.c 7700; iwx 6521-6526).
- README.md (remove VHT from non-features), iwlng.4, and the if_iwlng.c:98 comment. Add a hw.iwlng.disable_11ac tunable.

**Acceptance**

- Build clean; mandoc lint clean
- Code review: probe request length stays within the iwl_scan_probe_req buffer; vht_cap_info != 0
- Hardware later: associate to an 80 MHz 2x2 AP; 'ifconfig wlan0' shows VHT80; iperf reaches >= 500 Mb/s TCP down with M17 in place; no LQ/PHY_CONTEXT asserts across 20/40/80 MHz APs

### M24: HW CCMP key install path (ADD_STA_KEY v1/v2), gated off by default

**Effort:** M · **Depends on:** M18

The key plumbing can be reviewed separately. Installing keys without the RX/TX changes would break software decryption, because the firmware would decrypt frames before net80211 sees them. A tunable therefore keeps it off until M26.

**Tasks**

- iwlng_mvm.c: new iwl_add_sta_key(sc, in, k, keyidx, group) and iwl_del_sta_key. Use struct iwl_add_sta_key_cmd (v2) when iwl_fw_has_api(IWL_UCODE_TLV_API_TKIP_MIC_KEYS) (if_iwlngreg.h:333), else _v1. key_flags = CCM | WEP_KEY_MAP | keyid << KEYID_POS, plus STA_KEY_MULTICAST and key_offset 1 for the group key, and transmit_seq_cnt = htole64(k->wk_keytsc). Send synchronously with status and check IWL_ADD_STA_SUCCESS. Port of OpenBSD iwm_set_key / iwm_set_key_v1 / iwm_delete_key (if_iwm.c 9113-9220) and the FreeBSD iwx_key_set layout (dev/iwx/if_iwx.c 11112-11190).
- if_iwlng.c iwl_vap_create (1213-1250): install iv_key_alloc, iv_key_set and iv_key_delete. key_alloc returns 1 for AES_CCM (keyix as iwx_key_alloc does, 11090). key_set takes IWL_LOCK and issues the command only when sc->sc_hwcrypt and IWL_FLAG_STA_ACTIVE are set; it must not be called with a non-sleepable lock held, so verify the net80211 callers (ieee80211_crypto_setkey from the ioctl path) under WITNESS. key_delete defers the firmware removal to sc_tq (iwx_key_delete does nothing; REMOVE_STA on deauth clears keys).
- if_iwlngvar.h: sc_hwcrypt (hw.iwlng.hwcrypt tunable, default 0 in this milestone).

**Acceptance**

- Build clean; CTASSERT for both ADD_STA_KEY layouts (from M18)
- Code review: no ADD_STA_KEY is sent when sc_hwcrypt == 0; key material is never logged except under IWL_DEBUG with an explicit debug bit

### M25: RX hardware-decrypt status handling (DEC_DONE/MIC_OK, net80211 replay check preserved, A-MSDU same-PN rule)

**Effort:** M · **Depends on:** M24

iwl_rx_mpdu_mq ignores DEC_DONE and MIC_OK (2323-2420). net80211 does its replay check after reordering, in ccmp_decap (ieee80211_crypto_ccmp.c:340-349, verified), so the driver must keep the IV and not set IV_STRIP or PN_VALIDATED. The exception is non-first HW-split A-MSDU subframes, which share one PN.

**Tasks**

- if_iwlng.c iwl_rx_mpdu_mq: when sc_hwcrypt and (status & SEC_ENC_MSK) == SEC_CCM_ENC, require DEC_DONE and MIC_OK (if_iwlngreg.h:1643-1654), else drop and count. Set rxs.c_pktflags |= IEEE80211_RX_F_DECRYPTED | IEEE80211_RX_F_MIC_STRIP and leave the IV in place. Drop SEC_UNKNOWN frames inside A-MPDUs. Port of OpenBSD iwm_rx_hwdecrypt (if_iwm.c 4737) and Linux mvm/rxmq.c iwl_mvm_rx_crypto (418-505).
- if_iwlng.c iwl_rx_mpdu_mq: for HW-split A-MSDU subframes after the first (amsdu_info subframe index != 0), track the per-TID PN of the first subframe in iwl_node and set IEEE80211_RX_F_PN_VALIDATED only when the PN is equal to it. This is the SAME_PN rule from OpenBSD iwm_ccmp_decap (if_iwm.c 4684).
- if_iwlng.c header-pad handling (2378-2383): add the IV length only when the firmware decrypted the frame, and cover the TKIP/WEP IV lengths as Linux iwl_mvm_create_skb does (rxmq.c ~92-150).
- Verify against the Linux 9000 path whether the 8-byte MIC is present in mpdu_len. Set MIC_STRIP accordingly and document the source in a comment.
- if_iwlng.c iwl_setup_ht: add IEEE80211_HTC_RX_AMSDU_AMPDU here, together with the same-PN logic (ieee80211_ht.c:717-721).

**Acceptance**

- Build clean
- Code review: with sc_hwcrypt == 0 the RX path is byte-for-byte equivalent to today's; PN_VALIDATED is never set on a first subframe or a non-A-MSDU frame
- Hardware later (after M26): replay test with a frame injector is rejected; A-MSDU traffic from an AP passes with no is_rx_ccmpreplay increments

### M26: TX CCMP offload and enable hardware CCMP

**Effort:** S · **Depends on:** M25

This completes hardware CCMP: software encryption leaves the sc_mtx hot path (if_iwlng.c:1914-1924), a prerequisite for real throughput above 300 Mb/s.

**Tasks**

- if_iwlng.c iwl_tx: when the key from ieee80211_crypto_encap lacks IEEE80211_KEY_SWENCRYPT (ccmp_encap inserts the header and PN only, ieee80211_crypto_ccmp.c:238-290), set tx->sec_ctl = IWL_TX_CMD_SEC_CCM (if_iwlngreg.h:2493) and copy the key into tx->key, or use key-from-table. Add IEEE80211_CCMP_MICLEN to totlen for iwl_update_sched and tx->len. Port of OpenBSD iwm_tx (if_iwm.c 6895-6920) and Linux iwl_mvm_set_tx_cmd_crypto (mvm/tx.c ~466-510).
- if_iwlng.c iwl_preinit: ic_cryptocaps |= IEEE80211_CRYPTO_AES_CCM when sc_hwcrypt. Flip the hw.iwlng.hwcrypt default to 1.
- Management frames and unencrypted EAPOL keep sec_ctl = 0. TKIP/WEP/GCMP stay software (ieee80211_crypto.c:394-398).
- README.md and iwlng.4: hardware CCMP; tunable to disable.

**Acceptance**

- Build clean
- Code review: the scheduler byte count equals the over-the-air MPDU length including MIC; PN order equals TFD order per agg queue (both assigned under sc_mtx in iwl_tx)
- Hardware later: WPA2-CCMP association, 4-way handshake, group rekey (wpa_cli rekey) and PTK rekey with no traffic loss; iperf TCP up/down; CPU usage drops vs software crypto

### M27: RX TCP/UDP checksum offload for hardware-decrypted frames

**Effort:** S · **Depends on:** M26

This is cheap once hardware crypto is in. It must be gated on the firmware capability and on decrypt success.

**Tasks**

- if_iwlng.c iwl_rx_mpdu_mq: when iwl_fw_has_capa(IWL_UCODE_TLV_CAPA_CSUM_SUPPORT, OpenBSD if_iwmreg.h:910) and the frame is open or HW-decrypted, read desc->l3l4_flags (if_iwlngreg.h:1717). Set m->m_pkthdr.csum_flags = CSUM_IP_CHECKED | CSUM_IP_VALID | CSUM_DATA_VALID | CSUM_PSEUDO_HDR and csum_data = 0xffff only for IP_HDR_CSUM_OK and TCP_UDP_CSUM_OK. Follow Linux mvm/rxmq.c iwl_mvm_rx_csum (518-552).
- Enable RX csum in the firmware config if Linux requires it (check the mvm/fw.c capability handling and RX_CSUM config for the 9000 family). Otherwise document that the bits are informational.

**Acceptance**

- Build clean
- Code review: flags are never set for software-decrypted frames or when the capa bit is absent
- Hardware later: netstat -s shows no TCP bad checksums under corrupted-frame injection

### M28: GCMP-128/256 hardware offload

**Effort:** M · **Depends on:** M26

Without offload, GCMP falls back to software crypto. HW-split A-MSDUs cannot be decrypted then, which blocks raising the A-MSDU size later.

**Tasks**

- iwlng_mvm.c iwl_add_sta_key: STA_KEY_FLG_GCMP and STA_KEY_FLG_KEY_32BYTES for GCMP-256. Key layout per Linux sta.c __iwl_mvm_set_sta_key (dual-licensed file; confirm the SPDX first). The defines need the M18 EXTRA_DEFINES block, because OpenBSD iwm has no GCMP.
- if_iwlng.c iwl_tx: sec_ctl = TX_CMD_SEC_GCMP | TX_CMD_SEC_KEY_FROM_TABLE (Linux iwl_mvm_set_tx_cmd_crypto). iwl_rx_mpdu_mq: SEC_GCM_ENC case with the same flags as CCM (gcmp_decap honours them, ieee80211_crypto_gcmp.c:300-360).
- ic_cryptocaps |= IEEE80211_CRYPTO_AES_GCM_128 | AES_GCM_256, only when the firmware accepts the key on both API 34 and 46. Otherwise check the firmware capability and fall back.

**Acceptance**

- Build clean; key struct size CTASSERT unchanged
- Hardware later: GCMP-256 AP (hostapd) association and iperf

### M29: 802.11 station power save in firmware (MAC_PM_POWER_TABLE honouring PMGTON) and device power scheme

**Effort:** M · **Depends on:** M02, M03

This is the main power item. Today only POWER_SAVE_ENA is sent (iwlng_mvm.c:479-505), and C_PMGT was removed in M02. FreeBSD iwm's if_iwm_power.c is the native template.

**Tasks**

- iwlng_mvm.c iwl_power_mac_update_mode: when the vap is associated and vap->iv_flags & IEEE80211_F_PMGTON, set IWL_POWER_FLAGS_POWER_MANAGEMENT_ENA_MSK, skip-DTIM (if DTIM period <= 2), rx/tx_data_timeout = 100 ms/100 ms and LPRX when allowed. Port of FreeBSD dev/iwm/if_iwm_power.c iwm_power_build_cmd (279-325) and iwm_power_config_skip_dtim, cross-checked with Linux mvm/power.c iwl_mvm_power_build_cmd (345-465).
- iwlng_mvm.c: use vap->iv_dtim_period consistently for keep-alive (fix the inconsistency between 490 and 807-828).
- if_iwlng.c iwl_vap_create: override vap->iv_sta_ps with a function that only updates the firmware PM table on sc_tq. Set IEEE80211_FEXT_NO_NULLDATA (ieee80211_output.c:1085; iwx if_iwx.c:10619) so net80211 does not send PM null frames itself.
- iwlng_mvm.c iwl_power_update_device: add hw.iwlng.power_scheme (CAM/balanced/low-power) per FreeBSD iwm_power_scheme (if_iwm_power.c 143, 378-405). Send once per init, not per RUN (if_iwlng.c:964 and 1488).
- if_iwlng.c iwl_preinit: re-add IEEE80211_C_PMGT. Update README and iwlng.4.

**Acceptance**

- Build clean
- Code review: PM is never enabled before the 4-way handshake completes (gate on IEEE80211_S_RUN and the port being authorised) and is disabled during scan
- Hardware later: 'ifconfig wlan0 powersave' cuts idle package power (powertop or ACPI battery rate) by a measurable amount; ping RTT stays < DTIM*BI; no disconnects in 24 h

### M30: Process STATISTICS_NOTIFICATION: real noise floor and beacon average energy

**Effort:** S · **Depends on:** M18

sc_noise is hard-coded to -96 (if_iwlng.c:702), and the notification is dropped (2649). Beacon filtering (M31) needs the statistics-based RSSI.

**Tasks**

- if_iwlng.c iwl_rx_pkt: handle IWL_STATISTICS_NOTIFICATION. Check the payload length against struct iwl_notif_statistics (from M18) and the notification version through the cmd-version table, and ignore it on a mismatch. Set sc_noise = iwl_get_noise(&stats->rx.general) and store beacon_average_energy. Port of OpenBSD iwm_get_noise (if_iwm.c 4666) and dispatch (11173-11178); FreeBSD iwx_get_noise (if_iwx.c 4297).
- Expose dev.iwlng.N.noise as a sysctl.

**Acceptance**

- Build clean; statistics struct CTASSERT against upstream
- Hardware later: ifconfig wlan0 list scan shows plausible noise (-90 to -100 dBm) that varies between environments

### M31: Enable firmware beacon filtering and beacon abort while associated

**Effort:** S · **Depends on:** M29, M30

Every beacon (about 10/s) wakes the host, because the filter is only ever disabled (iwlng_mvm.c:507-515; if_iwlng.c:1004, 1538). This merges two duplicate reviewer items.

**Tasks**

- iwlng_mvm.c: new iwl_enable_beacon_filter(sc, in) using IWL_BF_CMD_CONFIG_DEFAULTS (if_iwlngreg.h:2279) plus bf_enable_beacon_filter = 1 and the CQM params. Add iwl_update_beacon_abort(sc, in, enable). Port of OpenBSD iwm_enable_beacon_filter (if_iwm.c 7188), iwm_beacon_filter_set_cqm_params (7100) and iwm_update_beacon_abort (7107); FreeBSD if_iwm_power.c iwm_enable_beacon_filter (354) and iwm_power_set_ba (409).
- if_iwlng.c iwl_run: enable after association (iwm_run 8979). iwl_run_stop: disable (iwm 9074). Disable during scan.
- if_iwlng.c: while filtering, refresh ni_avgrssi from M30's beacon_average_energy so roaming and bgscan decisions keep working.

**Acceptance**

- Build clean
- Code review: the escape timer is non-zero so net80211 still sees periodic beacons for WME/ERP/CSA
- Hardware later: interrupt rate (vmstat -i) drops when idle; a CSA from the AP is still honoured (with M08)

### M32: Program the real multicast list into MCAST_FILTER_CMD

**Effort:** S · **Depends on:** M29

pass_all = 1 is always sent (iwlng_mvm.c:915-935), and iwl_update_mcast is a no-op (if_iwlng.c:1844-1848), so every multicast frame wakes the host.

**Tasks**

- if_iwlng.c iwl_update_mcast: enqueue a new sc_mcast_task, since the callback may run with locks held.
- iwlng_mvm.c iwl_allow_mcast: gather the addresses with if_foreach_llmaddr over each vap->iv_ifp. Use pass_all when IFF_ALLMULTI/IFF_PROMISC is set or the count exceeds the command limit, and always pass broadcast. Follow Linux mvm/mac80211.c iwl_mvm_prepare_multicast (1972) / iwl_mvm_recalc_multicast (1939); OpenBSD iwm_allow_mcast (if_iwm.c 10345-10368) is pass_all only.

**Acceptance**

- Build clean
- Code review: the command length (count*6 rounded to 4) is bounded
- Hardware later: IPv6 ND, mDNS and joined multicast groups work; unjoined multicast is filtered (tcpdump on the AP side)

### M33: U-APSD client support

**Effort:** M · **Depends on:** M29

This is the next power step after PS, and net80211 already advertises U-APSD through iv_uapsdinfo (ieee80211_output.c:2206).

**Tasks**

- tools/genreg.py: un-drop IWM_UCODE_TLV_FLAGS_UAPSD (genreg.py:52). Regenerate.
- iwlng_mvm.c iwl_power_mac_update_mode: when IEEE80211_FEXT_UAPSD is set and ni has IEEE80211_NODE_UAPSD, fill uapsd_ac_flags, uapsd_max_sp and the uapsd timeouts from vap->iv_uapsdinfo. Follow Linux mvm/power.c iwl_mvm_power_configure_uapsd (122) and iwl_mvm_power_allow_uapsd (251).
- if_iwlng.c iwl_rx_pkt: handle IWL_PSM_UAPSD_AP_MISBEHAVING_NOTIFICATION (if_iwlngreg.h:881) by disabling U-APSD for that BSSID and re-sending the PM table (Linux iwl_mvm_power_uapsd_misbehaving_ap_notif, 548).

**Acceptance**

- Build clean; regenerated header diff reviewed
- Hardware later: VoIP-like traffic with U-APSD shows trigger/delivery in a sniffer; misbehaving AP fallback works

### M34: Background scan and automatic roaming

**Effort:** M · **Depends on:** M07, M30

ic_caps lacks C_BGSCAN (if_iwlng.c:682-689), so net80211's sta_roam_check never runs (ieee80211_scan_sta.c:1435-1440). Bounded off-channel time comes from M07.

**Tasks**

- if_iwlng.c iwl_scan_start (1754-1780): if ic->ic_flags_ext & IEEE80211_FEXT_BGSCAN, issue the scan asynchronously with the associated parameters from M07 and do not suppress traffic. Follow FreeBSD iwx_scan_start's FEXT_BGSCAN branch (if_iwx.c 10872-10886) and iwx_bgscan (7092), and OpenBSD iwm_bgscan / iwm_bgscan_done (if_iwm.c 8552-8642).
- if_iwlng.c iwl_scan_end (1785-1802): do not msleep for 1 s on the net80211 taskqueue during bgscan; send an async abort.
- if_iwlng.c iwl_rx_pkt MISSED_BEACONS (2609-2623): during a bgscan, do not drop beacon-miss reports entirely; count them against a larger threshold.
- if_iwlng.c iwl_preinit: add IEEE80211_C_BGSCAN. RUN->AUTH roam path in iwl_newstate (1569-1590): make sure sc_phyctxt[0] is re-tuned for a band change in iwl_auth (iwl_phy_ctxt_update).
- README.md and iwlng.4: bgscan and roaming.

**Acceptance**

- Build clean
- Code review: no sleeping in ic_scan_end for bgscan; the IWL_FLAG_SCANNING/TE interaction with iwl_protect_session is documented
- Hardware later: 'ifconfig wlan0 bgscan' with two APs on different bands and the same SSID; walking away triggers a roam with < 1 s outage; iperf during bgscan shows only brief dips

### M35: Scan type selection (fragmented/mild under load) and net80211 dwell hints

**Effort:** S · **Depends on:** M34

Dwell times are fixed (iwlng_mvm.c:1368-1371, 1655-1680), and FRAGMENTED is never used. This matters for bgscan under traffic.

**Tasks**

- iwlng_mvm.c iwl_umac_scan: choose a scan type from ic_lastdata / traffic load. Set IWL_UMAC_SCAN_GEN_FLAGS_FRAGMENTED with fragmented dwell 44 and the Linux scan_timing[] values for each type. Honour ss_mindwell/ss_maxdwell as upper bounds. Follow Linux mvm/scan.c _iwl_mvm_get_scan_type (~230-266) and iwl_mvm_scan_umac_dwell (~1100-1140).

**Acceptance**

- Build clean
- Hardware later: bgscan under iperf load shows fragmented scanning (sniffer) and less throughput loss than M34 alone

### M36: Two-level missed-beacon handling and session-protection-expiry reporting

**Effort:** S · **Depends on:** M03

Only consec_missed_beacons_since_last_rx > bmissthreshold is used (if_iwlng.c:2609-2623). A time-event end before association is not reported (2695-2704).

**Tasks**

- if_iwlng.c MISSED_BEACONS case: also use consec_missed_beacons with a hard 'connection lost' threshold (Linux mvm.h 46-47 = 8/19). Above it, enqueue a task that calls ieee80211_new_state(vap, IEEE80211_S_SCAN, 0) directly. Follow Linux iwl_mvm_handle_missed_beacons_notif (mac-ctxt.c ~1575-1640).
- if_iwlng.c TIME_EVENT_NOTIFICATION: if the session-protection TE ends while vap->iv_state < RUN, trigger an auth retry or failure. Follow Linux time-event.c iwl_mvm_te_check_disconnect (185).

**Acceptance**

- Build clean
- Hardware later: power off the AP; disconnect is detected in < 2 s instead of the net80211 inactivity timeout

### M37: LAR/MCC part 1: parse the MCC_UPDATE response and fix channel listing under LAR

**Effort:** M · **Depends on:** none

The MCC response is freed unread (iwlng_mvm.c:316-323). iwl_getradiocaps filters by NVM_CHANNEL_VALID even under LAR (iwlng_fw.c:1240-1309), which Linux deliberately skips (iwl-nvm-parse.c:404-413).

**Tasks**

- iwlng_mvm.c iwl_send_update_mcc_cmd (287-325): parse iwl_mcc_update_resp_v3 (if_iwlngreg.h:3550). Validate n_channels against the packet length, then store the resolved mcc, source and channel flags in sc (sc_lar_chan_flags[]). Follow Linux mvm/nvm.c iwl_mvm_update_mcc (416) and iwl_parse_nvm_mcc_info (iwl-nvm-parse.c 1740). The MCC_RESP drop in genreg.py:54 may need lifting for the flag names; check before regenerating.
- iwlng_fw.c iwl_getradiocaps: when sc_nvm.lar_enabled, do not drop channels for a missing NVM_CHANNEL_VALID (Linux iwl_init_channel_map LAR exception). Apply the stored LAR flags (passive/NO-IR, no-40/80) when available, i.e. after the first up, through ic_getradiocaps.

**Acceptance**

- Build clean
- Code review: all firmware-provided counts bounds-checked
- Hardware later: LAR SKU in two regulatory locations lists the expected channels in 'ifconfig wlan0 list chan'

### M38: LAR/MCC part 2: ic_setregdomain to firmware and the MCC_CHUB_UPDATE notification

**Effort:** S · **Depends on:** M37

'ifconfig country XX' never reaches the firmware, and CHUB updates are only debug-printed (if_iwlng.c:2652-2662). net80211 lets the channel table change only while all VAPs are down (ieee80211_regdomain.c:409-415).

**Tasks**

- if_iwlng.c: install ic_setregdomain. When the VAPs are down, send MCC_UPDATE with the requested alpha2, refresh channels through ic_getradiocaps, and call the saved default.
- if_iwlng.c MCC_CHUB_UPDATE: ignore MCC_SOURCE_WIFI while associated (Linux iwl_mvm_rx_chub_update_mcc, nvm.c 635). Otherwise store the pending MCC and apply it on the next down/up, logging once.

**Acceptance**

- Build clean
- Code review: no channel-table rewrite while any vap is running
- Hardware later: 'ifconfig wlan0 country DE' after down/up changes the firmware-reported MCC

### M39: TX power: user power limit via REDUCE_TX_POWER_CMD and per-channel max power

**Effort:** M · **Depends on:** M18

There is no IEEE80211_C_TXPMGT, so 'ifconfig txpower' gives EOPNOTSUPP, and maxregpower is 0 on every channel (iwlng_fw.c:1283-1284).

**Tasks**

- iwlng_fw.c iwl_getradiocaps: pass maxregpower = 22 dBm (as FreeBSD iwx does, if_iwx.c 3271-3274), or the NVM max if one is parsed.
- iwlng_mvm.c: new iwl_set_tx_power(sc, dbm) sending IWL_REDUCE_TX_POWER_CMD (0x9f, if_iwlngreg.h:890) with set_mode = TX_POWER_MODE_SET_MAC and pwr_restriction = 8*dBm. Choose the struct version from the firmware cmd-version table, and add the v3/v4/v5 structs through the M18 EXTRA_DEFINES/structs path from Linux fw/api/power.h (check its licence). Follow Linux iwl_mvm_set_tx_power (mac80211.c 1440-1490). Only reductions below regulatory are allowed.
- if_iwlng.c: add IEEE80211_C_TXPMGT. Apply ic_txpowlimit in iwl_run (net80211 triggers ERESTART on change).

**Acceptance**

- Build clean; CTASSERTs for each command version
- Hardware later: 'ifconfig wlan0 txpower 5' visibly lowers RSSI at the AP; BAD_COMMAND never appears

### M40: Temperature reporting sysctl (DTS measurement notification)

**Effort:** S · **Depends on:** M05, M18

This gives visibility for CT-kill tuning. TT stays in firmware.

**Tasks**

- if_iwlng.c iwl_rx_pkt: handle DTS_MEASUREMENT_NOTIF_WIDE (PHY_OPS group) using the struct un-dropped in M18 (with length checks). Store sc_temperature and expose dev.iwlng.N.temperature. Follow Linux mvm/tt.c iwl_mvm_temp_notif (108) and iwl_mvm_get_temp (179-275). Keep the empty TEMP_REPORTING_THRESHOLDS table (iwlng_mvm.c:245-267) so TT stays in firmware.

**Acceptance**

- Build clean
- Hardware later: sysctl reports a plausible temperature that rises under load

### M41: BT coexistence part 1: BT_COEX_NW mode and BT profile notification parsing

**Effort:** M · **Depends on:** M18

Wi-Fi priority is forced (iwlng_mvm.c:200-210), so CNVi Bluetooth audio can stutter. This is high risk without BT active on the same machine, so it is split in two.

**Tasks**

- iwlng_mvm.c iwl_send_bt_init_conf: send IWL_BT_COEX_NW with the MPLUT and SYNC2SCO enable flags. Follow Linux mvm/coex.c iwl_mvm_send_bt_init_conf (135-175); check that coex.c and fw/api/coex.h are dual-licensed before porting. Add a hw.iwlng.bt_coex tunable whose 'wifi' value restores today's behaviour.
- if_iwlng.c iwl_rx_pkt: parse BT_PROFILE_NOTIFICATION (0xce) with a version/length check. Store the BT activity grade in sc for part 2 (Linux iwl_mvm_rx_bt_coex_old_notif, 521).

**Acceptance**

- Build clean; CTASSERT for the coex notification layout
- Hardware later: A2DP audio while iperf runs no longer stutters; Wi-Fi throughput regression is documented

### M42: BT coexistence part 2: MIMO and LQ restriction under BT load

**Effort:** S · **Depends on:** M41, M22

Linux drops to SISO on the non-shared antenna when BT load is high.

**Tasks**

- iwlng_mvm.c iwl_set_rate_table / iwl_add_sta_cmd: when the BT grade from M41 is high, disallow MIMO and pin SISO to antenna B. Re-send the LQ from a sc_tq task on BT profile changes. Follow Linux iwl_mvm_bt_coex_is_mimo_allowed (coex.c 613) and iwl_mvm_bt_coex_vif_change (711).

**Acceptance**

- Build clean
- Hardware later: with BT audio active the LQ shows only SISO-B rates; MIMO returns after BT stops

### M43: Monitor mode (listener MAC context, channel tuning)

**Effort:** M · **Depends on:** M08, M19

Only STA VAPs can be created (if_iwlng.c:1223). It depends on the radiotap fixes (M19) and a working ic_set_channel (M08).

**Tasks**

- if_iwlng.c iwl_vap_create: accept IEEE80211_M_MONITOR (one VAP). Add IEEE80211_C_MONITOR.
- iwlng_mvm.c iwl_mac_ctxt_cmd: IWL_FW_MAC_TYPE_LISTENER (if_iwlngreg.h:1849) with filter PROMISC | CONTROL | BEACON | PROBE_REQ | CRC32. Follow Linux mvm/mac-ctxt.c iwl_mvm_mac_ctxt_cmd_listener (734-760) and OpenBSD's monitor handling (if_iwm.c 4891, 7236).
- if_iwlng.c: monitor bring-up adds the PHY context, binding, quota and a monitor station (FreeBSD iwx monitor STA, if_iwx.c 6203-6213). iwl_set_channel retunes the PHY context in monitor mode.

**Acceptance**

- Build clean
- Hardware later: 'ifconfig wlan0 create wlandev iwlng0 wlanmode monitor', then tcpdump on several channels captures beacons and data with correct radiotap

### M44: Keep the last firmware error log (sysctl, devctl)

**Effort:** S · **Depends on:** M03

Post-mortem data for field crashes. Today it is only printed (iwlng_pcie.c:2059-2118).

**Tasks**

- iwlng_pcie.c iwl_nic_error / iwl_nic_umac_error: copy the LMAC/UMAC error tables into a softc buffer. if_iwlng.c: expose dev.iwlng.N.fw_error (string sysctl) and a crash counter, and call devctl_notify("IWLNG", ..., "FW_ERROR"). The Linux equivalent is fw/dbg.c iwl_fw_error_collect; a minimal port is enough.

**Acceptance**

- Build clean
- Hardware later: after a forced assert, sysctl shows the error id and PC

### M45: RX processing budget with taskqueue continuation

**Effort:** M · **Depends on:** M01

iwl_intr drains up to 512 RBs under sc_mtx with no budget (iwlng_pcie.c:2133-2158), which hurts latency for TX completions and commands.

**Tasks**

- iwlng_pcie.c iwl_notif_intr_ml: stop after a budget (e.g. 64 RBs). Update the RFH write pointer, then enqueue a new sc_rx_task (taskqueue_fast or sc_tq) that continues with sc_mtx held and re-enables interrupts when done. Make sure the periodic-RX logic (2264-2290) still re-arms. Model on Linux pcie/rx.c iwl_pcie_rx_handle(budget) (1504-1535).

**Acceptance**

- Build clean
- Code review: no RB can be stranded (the task always re-checks closed_rb_num before re-enabling interrupts)
- Hardware later: ping latency under full-rate UDP RX improves; no RX stalls in a 24 h soak

### M46: Split the TX path off the single driver mutex

**Effort:** M · **Depends on:** M26, M45

After hardware CCMP (M26), the remaining TX work under sc_mtx is small, but ring writes still serialise against RX. This is only worth doing once crypto is off the CPU.

**Tasks**

- if_iwlngvar.h: add a per-ring struct mtx (or one sc_tx_mtx) protecting ring->cur, queued and data[]. Lock order: IEEE80211 com lock, then sc_mtx, then the tx lock. Never call iwl_send_cmd with the tx lock held.
- if_iwlng.c iwl_transmit/iwl_start/iwl_tx and iwl_rx_tx_cmd/iwl_txq_advance: take the tx lock instead of asserting sc_mtx for data rings. The command ring stays under sc_mtx. Document the order in DEVELOPMENT.md §3. The pattern follows FreeBSD iwn/ath per-TXQ locks and the Linux per-txq spinlock (pcie/tx.c).

**Acceptance**

- Build clean; WITNESS review of every new lock acquisition
- Hardware later: WITNESS+INVARIANTS kernel, 24 h bidirectional iperf with no LOR reports

### M47: MSI-X interrupt mode (single vector)

**Effort:** M · **Depends on:** M06

Low value but supported. It removes the ICT indirection.

**Tasks**

- tools/genreg.py: un-drop CSR_MSIX|MSIX (genreg.py:51). Regenerate.
- if_iwlng.c iwl_pci_attach (331-347): try pci_alloc_msix with one vector before MSI. iwlng_pcie.c: new iwl_init_msix_hw / iwl_conf_msix_hw mapping all RX and non-RX causes to vector 0 (IVAR tables), and iwl_intr_msix reading CSR_MSIX_FH/HW_INT_CAUSES. Port of OpenBSD iwm_init_msix_hw (if_iwm.c 1913), iwm_conf_msix_hw and iwm_intr_msix (11546). Re-program the IVARs in iwl_resume.

**Acceptance**

- Build clean; hw.iwlng.msix tunable (default 0 until tested)
- Hardware later: firmware load, alive, rfkill, RX and TX all work in MSI-X mode, including suspend/resume

## Deferred

Not planned, with the reason (mostly missing host-side support in FreeBSD net80211).

- **datapath-rx-frame-release**: net80211 has no API to move a running RX reorder window to a given SSN (ampdu_rx_flush_upto is static, ieee80211_ht.c:940), and a driver-side reorder buffer violates DEVELOPMENT.md §6 ('net80211 does ... RX reordering'). M14 adds a counter so hardware testing can show whether API-46 firmware actually consumes BARs. If it does, the right fix is an exported net80211 flush-to-SSN helper upstreamed to FreeBSD.
- **datapath-rss-multiqueue**: net80211 A-MPDU reorder state is not MP-safe (ampdu_reorder 'XXX locking'), so parallel ieee80211_input from several RX queues can corrupt it. The value is low for a ~1 Gb/s client. It would also need MSI-X (M47) and FRAME_RELEASE handling, which is itself deferred.
- **datapath-tx-csum**: Blocked in net80211: the wlan vap ifnet never advertises IFCAP_TXCSUM, and m_pkthdr.csum_data is reused for frame ageing (M_AGE_SET, ieee80211_freebsd.h:339), so the stack never requests offload.
- **datapath-amsdu-tx**: Hardware/TSO A-MSDU is blocked because net80211 passes no TSO/GSO to drivers. Software A-MSDU needs the IEEE80211_SUPPORT_SUPERG kernel option and the fast-frames staging queue, whose interaction with A-MPDU is little exercised (ieee80211_ht.c:2442), for low value. Revisit after M17 if measurements justify it.
- **net80211-host-amsdu-tx**: Duplicate of datapath-amsdu-tx; same net80211 limitation.
- **datapath-dma-36bit**: DEVELOPMENT.md §4 says to keep the existing BUS_SPACE_MAXADDR_32BIT limits. Whether this CNVi RFH/TFH decodes address bits 32-35 can only be checked on hardware, and a mistake corrupts memory. This needs a maintainer decision to change the rule, plus a hardware test with >4 GB RAM. Linux uses 36-bit (pcie/trans.c:3785-3881).
- **datapath-rx-amsdu-size**: HT 7935 or VHT 11454 with 4K RBs relies on the hardware splitting A-MSDUs, which only works for open or hardware-decrypted frames. Any cipher that net80211 still handles in software for HT/VHT (GCMP before M28, or CCMP-256) would see oversized A-MSDUs dropped (DROP_TOO_LARGE). 8K/12K RBs need multi-page clusters. Revisit after M28, with a tunable and an air test.
- **datapath-rx-zero-copy**: Clusters shared through m_copym are not M_WRITABLE, but the header-pad memmove in iwl_rx_mpdu_mq (if_iwlng.c:2370) and net80211 software decap write in place. The gain is unmeasured. Revisit after M26 removes software CCMP decap, and measure first.
- **phy-rates-ratectl-vht**: net80211 AMRR VHT is a placeholder (ieee80211_amrr.c:345-395). A MiRA-class algorithm inside the driver violates DEVELOPMENT.md §6 ('net80211 does rate control'), OpenBSD's ieee80211_ra*.c is not in the reference tree, and Linux rs.c must not be copied without a licence check. This belongs in a new net80211 ratectl module (ieee80211_ratectl_register) upstreamed outside sys/dev/iwlng. M12 and M14 already provide the final-rate and aggregate statistics such a module needs.
- **phy-rates-tlc-offload**: Not applicable to the 9000 family on API 46: OpenBSD iwm drives the 9560 with LQ_CMD, and Linux gates TLC on capa 43. M18 logs the capa bit at attach; switch only if hardware shows it set.
- **phy-rates-beamformee**: The SU-beamformee bit is included in M23. MU beamformee is deferred because net80211 has no VHT MU group-ID management (no equivalent of Linux iwl_mvm_rx_mu_mimo_grp_notif plumbing).
- **crypto-power-tkip-offload**: net80211 exports no TKIP phase-1/phase-2 key-mixing API (static in ieee80211_crypto_tkip.c), so per-packet P2K would have to be reimplemented in the driver. TKIP is deprecated and not allowed with HT rates, so the value is negligible.
- **crypto-power-mfp-bip**: Blocked: FreeBSD net80211 has no 802.11w support (no BIP/IGTK cipher, no MFP node flag; ieee80211_crypto_ccmp.c:422 'TODO: net80211 currently doesn't support MFP').
- **scan-mgmt-pmf**: Same blocker as crypto-power-mfp-bip: no 802.11w in net80211. WPA3 networks that require PMF stay unusable until net80211 gains it.
- **crypto-power-wowlan-d3**: Blocked: net80211 has no WoWLAN or wake-pattern API, and FreeBSD has no runtime-PM framework for network drivers (D0i3).
- **scan-mgmt-fast-reconfig**: Blocked by design: net80211 has no reconfigure-in-place API (ieee80211_restart_all always goes through suspend/resume of the VAPs). Replaying MAC/STA/keys/BA state behind net80211's back risks desync, and there is no crash-injection facility for testing.
- **phy-rates-txpower**: Only the SAR/geo part (ACPI WRDS/WGDS, PER_CHAIN_LIMIT_OFFSET_CMD) is deferred: there is no ACPI SAR plumbing in net80211 or FreeBSD for this. The user power limit is milestone M39.
- **net80211-host-newstate-blocking**: The synchronous newstate pattern is allowed by net80211 (newstate runs in ic_tq and may sleep) and works today. An async rewrite adds race risk for latency-only gain. M08 adds the state re-validation after relock, and M34 removes the 1 s scan_end sleep for bgscan.

## Existing defects to fix first

- if_iwlng.c:2455 iwl_rx_mpdu_mq: '(void)mbufq_enqueue(ml, m)' leaks the mbuf when the mbufq (bound IWL_RX_MQ_RING_COUNT*8, iwlng_pcie.c:2184) is full. Fixed in M01.
- iwlng_pcie.c:589-596: the TX data DMA tag has maxsize MCLBYTES, so frames with a body over 2048 bytes (MTU up to 2290) fail with EFBIG, which m_collapse cannot fix, and a device_printf fires on every packet (if_iwlng.c:2048-2066). Fixed in M01.
- if_iwlng.c:687: IEEE80211_C_PMGT is advertised but firmware PM is never enabled (iwlng_mvm.c:479-505). 'ifconfig powersave' reinitialises the VAP for nothing. Dropped in M02 and implemented in M29.
- iwlng_pcie.c:2255-2269 + 1726 + 1828: on a firmware assert, sleeping host commands are not woken (msleep on desc, only sc_uc_intr is woken), commands are still sent after HW_ERR, and the EWOULDBLOCK path ignores sc_generation. if_iwlng.c:1149-1167 iwl_restart_task has no rate limit (possible restart loop). iwl_send_cmd has no command-ring-full check although async LQ commands come from the interrupt path (if_iwlng.c:2240). Fixed in M03.
- if_iwlng.c:1661-1691 / 1736-1744: an RX BA session is accepted before the firmware ADD_STA. On failure nothing is rolled back and the peer is never block-acked, and pending sessions are not counted against IWL_MAX_RX_BA_SESSIONS. Fixed in M04 with an async DELBA.
- if_iwlng.c:2664-2672: CT-kill triggers an immediate firmware reload on a chip that is still hot (restart loop). Fixed in M05.
- if_iwlng.c:1081-1147 / 832-843: if the interface is brought up while rfkill is on, it stays dead after release, and the rfkill interrupt is not re-armed after S3. Fixed in M06.
- iwlng_mvm.c:1709-1712 and 1653-1654/1668-1669: broadcast scans are always passive (hidden SSIDs never found, multi-second scans), and an associated scan has unbounded off-channel time. Fixed in M07.
- if_iwlng.c:1828-1831 + 1569-1571 + missing ic_update_chw: after a CSA the firmware stays on the old channel for non-HT links, and width changes are ignored. Fixed in M08.
- if_iwlng.c:2199-2201 and 2236-2252: TX completion frees only hdr.idx, ignores the firmware SSN and discards frame_count != 1, so a lost response leaks mbuf/node refs and eventually stalls the queue. The single sc_tx_timer misses one stuck queue (2130/2208). Fixed in M09.
- if_iwlng.c:2122 / 2170-2174: one full AC ring blocks all ACs and management frames (head-of-line blocking). Fixed in M10.
- if_iwlng.c:2020-2021: tid_tspec = IWL_TID_NON_QOS for QoS data, and BAR frames get no IWL_TX_CMD_FLG_BAR. Fixed in M11.
- if_iwlng.c:1911-1912: latent, but M_AMPDU_MPDU frames would be sent with seq 0 once HTC_AMPDU is enabled (net80211 zeroes i_seq, ieee80211_output.c:1817-1834). Fixed in M15, before M17 enables aggregation.
- if_iwlng.c:2219-2220 and 1898-1900: rate-control feedback is dropped after every rate change, initial_rate is ignored, and a fixed MCS is silently ignored. Fixed in M12.
- iwlng_mvm.c:1816-1871: the LQ floor rate is chosen by band, not by the BSS basic rate (1 Mb/s retries on 11g-only BSSes), and 40 MHz plus SGI stays on all retries with no RTS. Fixed in M13.
- if_iwlng.c:2279-2303 and 2429-2452: VHT PPDUs are reported with a bogus legacy rate, width/STBC/LDPC are never reported, and radiotap puts MCS in the legacy rate field and takes the channel from ic_curchan. Fixed in M19.
- if_iwlng.c:2378-2383: the header-pad IV adjustment does not check DEC_DONE and ignores the TKIP/WEP IV lengths. Harmless now, but must be fixed together with hardware crypto in M25.
- README.md: lists BT coexistence as supported while iwl_send_bt_init_conf forces Wi-Fi priority (iwlng_mvm.c:200-210). Corrected in M02.
