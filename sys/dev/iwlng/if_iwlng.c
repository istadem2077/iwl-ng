/*-
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Copyright (c) 2026, Ismayil Taghi-Zada
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the copyright holder nor the names of its
 *    contributors may be used to endorse or promote products derived from
 *    this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Portions of this file are adapted from OpenBSD's iwm(4) driver
 * (sys/dev/pci/if_iwm.c) and carry the following notices:
 *
 * Copyright (c) 2014, 2016 genua gmbh <info@genua.de>
 *   Author: Stefan Sperling <stsp@openbsd.org>
 * Copyright (c) 2014 Fixup Software Ltd.
 * Copyright (c) 2017 Stefan Sperling <stsp@openbsd.org>
 * Copyright (c) 2007-2010 Damien Bergamini <damien.bergamini@free.fr>
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 *
 * which in turn is based on BSD-licensed source modules of the Linux
 * iwlwifi driver:
 *
 * Copyright(c) 2005 - 2013 Intel Corporation. All rights reserved.
 * Copyright(c) 2013 - 2015 Intel Mobile Communications GmbH
 * Copyright(c) 2016 Intel Deutschland GmbH
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 *  * Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 *  * Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in
 *    the documentation and/or other materials provided with the
 *    distribution.
 *  * Neither the name Intel Corporation nor the names of its
 *    contributors may be used to endorse or promote products derived
 *    from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * iwlng(4) - a native net80211 driver for the Intel Wireless-AC 9560
 * (integrated "CNVi" 9000-series MAC with the Jefferson Peak RF module).
 *
 * The driver talks to Intel's "MVM" firmware (iwlwifi-9000-pu-b0-jf-b0-46)
 * directly; it does not use the LinuxKPI compatibility layer.  The
 * firmware interface follows the publicly documented iwlwifi API as also
 * implemented by OpenBSD's iwm(4).
 *
 * Supported: station mode, 802.11a/b/g/n (HT20/HT40, up to 2 spatial
 * streams), A-MPDU reception, firmware scan offload, software crypto via
 * net80211 (WEP/TKIP/CCMP).
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/endian.h>
#include <sys/firmware.h>
#include <sys/kernel.h>
#include <sys/linker.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/mbuf.h>
#include <sys/module.h>
#include <sys/mutex.h>
#include <sys/proc.h>
#include <sys/rman.h>
#include <sys/socket.h>
#include <sys/sockio.h>
#include <sys/sysctl.h>
#include <sys/taskqueue.h>

#include <machine/bus.h>
#include <machine/resource.h>

#include <dev/pci/pcireg.h>
#include <dev/pci/pcivar.h>

#include <net/bpf.h>
#include <net/if.h>
#include <net/if_var.h>
#include <net/if_arp.h>
#include <net/if_dl.h>
#include <net/if_media.h>
#include <net/if_types.h>
#include <net/ethernet.h>

#include <netinet/in.h>
#include <netinet/if_ether.h>

#include <net80211/ieee80211_var.h>
#include <net80211/ieee80211_ht.h>
#include <net80211/ieee80211_input.h>
#include <net80211/ieee80211_regdomain.h>
#include <net80211/ieee80211_ratectl.h>
#include <net80211/ieee80211_radiotap.h>

#include <dev/iwlng/if_iwlngreg.h>
#include <dev/iwlng/if_iwlngvar.h>

/* RX reorder notifications (multi-queue RX); reordering is done by net80211. */
#define	IWL_BAR_FRAME_RELEASE		0xc2
#define	IWL_FRAME_RELEASE		0xc3

/* Single- and dual-LMAC layouts of the ALIVE notification. */
struct iwl_lmac_alive {
	uint32_t ucode_major;
	uint32_t ucode_minor;
	uint8_t ver_subtype;
	uint8_t ver_type;
	uint8_t mac;
	uint8_t opt;
	uint32_t timestamp;
	uint32_t error_event_table_ptr;
	uint32_t log_event_table_ptr;
	uint32_t cpu_register_ptr;
	uint32_t dbgm_config_ptr;
	uint32_t alive_counter_ptr;
	uint32_t scd_base_ptr;
	uint32_t st_fwrd_addr;
	uint32_t st_fwrd_size;
} __packed;

struct iwl_umac_alive {
	uint32_t umac_major;
	uint32_t umac_minor;
	uint32_t error_info_addr;
	uint32_t dbg_print_buff_addr;
} __packed;

struct iwl_alive_ntf_v3 {
	uint16_t status;
	uint16_t flags;
	struct iwl_lmac_alive lmac_data;
	struct iwl_umac_alive umac_data;
} __packed;

struct iwl_alive_ntf_v4 {
	uint16_t status;
	uint16_t flags;
	struct iwl_lmac_alive lmac_data[2];
	struct iwl_umac_alive umac_data;
} __packed;

/* Firmware ABI sanity checks (sizes from the iwlwifi firmware API). */
CTASSERT(sizeof(struct iwl_tfd) == 128);
CTASSERT(sizeof(struct iwl_tx_cmd) == 56);
CTASSERT(sizeof(struct iwl_rx_mpdu_desc) == 48);
CTASSERT(sizeof(struct iwl_add_sta_cmd) == 48);
CTASSERT(sizeof(struct iwl_alive_ntf_v3) == 68);
CTASSERT(sizeof(struct iwl_alive_ntf_v4) == 116);
/* OpenBSD iwm_agg_tx_status and iwm_ba_notif (Linux iwl_mvm_ba_notif). */
CTASSERT(sizeof(struct iwl_agg_tx_status) == 4);
CTASSERT(sizeof(struct iwl_ba_notif) == 28);
/*
 * Every TX ring has a scheduler byte count table, and 1 << qid must
 * fit in the int queue masks (qfullmsk, qenablemsk).
 */
CTASSERT(IWL_NTXQ <= IWL_MAX_QUEUES);
CTASSERT(IWL_SCAN_REQ_UMAC_SIZE_V8 == 52);

static const struct iwl_dev {
	uint16_t	device;
	uint32_t	xtal_latency;
	uint32_t	extra_phy_config;
	const char	*name;
} iwl_devices[] = {
	{ 0x9df0, 650, 0, "Intel(R) Wireless-AC 9560 160MHz" },
	{ 0xa370, 650, 0, "Intel(R) Wireless-AC 9560 160MHz" },
	{ 0x31dc, 670, IWL_FW_PHY_CFG_SHARED_CLK,
	    "Intel(R) Wireless-AC 9560 160MHz" },
	{ 0x30dc, 650, 0, "Intel(R) Wireless-AC 9560 160MHz" },
	{ 0x271c, 650, 0, "Intel(R) Wireless-AC 9560 160MHz" },
};

static SYSCTL_NODE(_hw, OID_AUTO, iwlng, CTLFLAG_RD | CTLFLAG_MPSAFE, 0,
    "Intel Wireless-AC 9560 driver parameters");
static int iwl_disable_11n = 0;
SYSCTL_INT(_hw_iwlng, OID_AUTO, disable_11n, CTLFLAG_RDTUN,
    &iwl_disable_11n, 0, "disable 802.11n support");
static int iwl_ampdu_tx = 1;
SYSCTL_INT(_hw_iwlng, OID_AUTO, ampdu_tx, CTLFLAG_RDTUN,
    &iwl_ampdu_tx, 0, "enable A-MPDU transmission");

static int	iwl_probe(device_t);
static int	iwl_attach(device_t);
static int	iwl_detach(device_t);
static int	iwl_suspend(device_t);
static int	iwl_resume(device_t);
static void	iwl_preinit(void *);
static int	iwl_detach_local(struct iwl_softc *, int);

static struct ieee80211vap *iwl_vap_create(struct ieee80211com *,
		    const char [IFNAMSIZ], int, enum ieee80211_opmode, int,
		    const uint8_t [IEEE80211_ADDR_LEN],
		    const uint8_t [IEEE80211_ADDR_LEN]);
static void	iwl_vap_delete(struct ieee80211vap *);
static struct ieee80211_node *iwl_node_alloc(struct ieee80211vap *,
		    const uint8_t [IEEE80211_ADDR_LEN]);
static int	iwl_newstate(struct ieee80211vap *, enum ieee80211_state,
		    int);
static void	iwl_parent(struct ieee80211com *);
static int	iwl_transmit(struct ieee80211com *, struct mbuf *);
static int	iwl_raw_xmit(struct ieee80211_node *, struct mbuf *,
		    const struct ieee80211_bpf_params *);
static void	iwl_scan_start(struct ieee80211com *);
static void	iwl_scan_end(struct ieee80211com *);
static void	iwl_set_channel(struct ieee80211com *);
static void	iwl_update_chw(struct ieee80211com *);
static void	iwl_scan_curchan(struct ieee80211_scan_state *, unsigned long);
static void	iwl_scan_mindwell(struct ieee80211_scan_state *);
static void	iwl_update_mcast(struct ieee80211com *);
static int	iwl_ampdu_rx_start(struct ieee80211_node *,
		    struct ieee80211_rx_ampdu *, int, int, int);
static void	iwl_ampdu_rx_stop(struct ieee80211_node *,
		    struct ieee80211_rx_ampdu *);
static int	iwl_addba_request(struct ieee80211_node *,
		    struct ieee80211_tx_ampdu *, int, int, int);
static int	iwl_addba_response(struct ieee80211_node *,
		    struct ieee80211_tx_ampdu *, int, int, int);
static void	iwl_addba_stop(struct ieee80211_node *,
		    struct ieee80211_tx_ampdu *);
static void	iwl_bar_response(struct ieee80211_node *,
		    struct ieee80211_tx_ampdu *, int);

static void	iwl_init(struct iwl_softc *);
static void	iwl_stop(struct iwl_softc *);
static void	iwl_start(struct iwl_softc *);
static void	iwl_watchdog(void *);
static void	iwl_endscan_task(void *, int);
static void	iwl_rftoggle_task(void *, int);
static void	iwl_restart_task(void *, int);
static void	iwl_ctkill_task(void *, int);
static void	iwl_ctkill_timeout(void *);
static void	iwl_ctkill_exit_task(void *, int);
static void	iwl_bmiss_task(void *, int);
static void	iwl_ba_task(void *, int);
static void	iwl_mac_ctxt_task(void *, int);
static void	iwl_setrates_task(void *, int);

/*
 * PCI glue.
 */

static const struct iwl_dev *
iwl_lookup(device_t dev)
{
	int i;

	if (pci_get_vendor(dev) != 0x8086)
		return (NULL);
	for (i = 0; i < nitems(iwl_devices); i++)
		if (pci_get_device(dev) == iwl_devices[i].device)
			return (&iwl_devices[i]);
	return (NULL);
}

static int
iwl_probe(device_t dev)
{
	const struct iwl_dev *d;

	if ((d = iwl_lookup(dev)) == NULL)
		return (ENXIO);
	device_set_desc(dev, d->name);
	/*
	 * Prefer this driver over iwm(4)/iwlwifi(4) when both are loaded,
	 * but leave room for a vendor driver.
	 */
	return (BUS_PROBE_DEFAULT + 1);
}

#define	PCI_CFG_RETRY_TIMEOUT	0x041

static int
iwl_pci_attach(device_t dev)
{
	struct iwl_softc *sc = device_get_softc(dev);
	int count, error, rid;
	uint16_t reg;

	/*
	 * We disable the RETRY_TIMEOUT register (0x41) to keep
	 * PCI Tx retries from interfering with C3 CPU state.
	 */
	pci_write_config(dev, PCI_CFG_RETRY_TIMEOUT, 0x00, 1);

	/* Enable bus-mastering and hardware bug workaround. */
	pci_enable_busmaster(dev);
	reg = pci_read_config(dev, PCIR_STATUS, sizeof(reg));
	/* if !MSI */
	if (reg & PCIM_STATUS_INTxSTATE)
		reg &= ~PCIM_STATUS_INTxSTATE;
	pci_write_config(dev, PCIR_STATUS, reg, sizeof(reg));

	rid = PCIR_BAR(0);
	sc->sc_mem = bus_alloc_resource_any(dev, SYS_RES_MEMORY, &rid,
	    RF_ACTIVE);
	if (sc->sc_mem == NULL) {
		device_printf(sc->sc_dev, "can't map mem space\n");
		return (ENXIO);
	}
	sc->sc_st = rman_get_bustag(sc->sc_mem);
	sc->sc_sh = rman_get_bushandle(sc->sc_mem);

	/* MSI is used; the RX multi-queue hardware is told so later. */
	count = 1;
	rid = 0;
	if (pci_alloc_msi(dev, &count) == 0)
		rid = 1;
	sc->sc_irq = bus_alloc_resource_any(dev, SYS_RES_IRQ, &rid,
	    RF_ACTIVE | (rid != 0 ? 0 : RF_SHAREABLE));
	if (sc->sc_irq == NULL) {
		device_printf(dev, "can't map interrupt\n");
		return (ENXIO);
	}
	error = bus_setup_intr(dev, sc->sc_irq, INTR_TYPE_NET | INTR_MPSAFE,
	    NULL, iwl_intr, sc, &sc->sc_ih);
	if (error != 0) {
		device_printf(dev, "can't establish interrupt\n");
		return (error);
	}

	sc->sc_dmat = bus_get_dma_tag(sc->sc_dev);
	return (0);
}

static void
iwl_pci_detach(device_t dev)
{
	struct iwl_softc *sc = device_get_softc(dev);

	if (sc->sc_irq != NULL) {
		if (sc->sc_ih != NULL)
			bus_teardown_intr(dev, sc->sc_irq, sc->sc_ih);
		sc->sc_ih = NULL;
		bus_release_resource(dev, SYS_RES_IRQ,
		    rman_get_rid(sc->sc_irq), sc->sc_irq);
		pci_release_msi(dev);
		sc->sc_irq = NULL;
	}
	if (sc->sc_mem != NULL) {
		bus_release_resource(dev, SYS_RES_MEMORY,
		    rman_get_rid(sc->sc_mem), sc->sc_mem);
		sc->sc_mem = NULL;
	}
}

static int
iwl_attach(device_t dev)
{
	struct iwl_softc *sc = device_get_softc(dev);
	const struct iwl_dev *d = iwl_lookup(dev);
	int error, txq_i;
	uint32_t hw_step;

	sc->sc_dev = dev;
	sc->sc_devid = pci_get_device(dev);
	sc->sc_name = d->name;
	sc->sc_integrated = 1;
	sc->sc_xtal_latency = d->xtal_latency;
	sc->sc_extra_phy_config = d->extra_phy_config;
	sc->sc_attached = 1;
	sc->sc_sf_state = IWL_SF_UNINIT;
	IWL_LOCK_INIT(sc);
	for (txq_i = 0; txq_i < WME_NUM_AC; txq_i++)
		mbufq_init(&sc->sc_snd[txq_i], ifqmaxlen);
	callout_init_mtx(&sc->sc_watchdog_to, &sc->sc_mtx, 0);
	callout_init_mtx(&sc->sc_ctkill_ch, &sc->sc_mtx, 0);
	sc->sc_ctkill_duration = IWL_CTKILL_DURATION;
	TASK_INIT(&sc->sc_es_task, 0, iwl_endscan_task, sc);
	TASK_INIT(&sc->sc_rftoggle_task, 0, iwl_rftoggle_task, sc);
	TASK_INIT(&sc->sc_restart_task, 0, iwl_restart_task, sc);
	TASK_INIT(&sc->sc_ctkill_task, 0, iwl_ctkill_task, sc);
	TASK_INIT(&sc->sc_ctkill_exit_task, 0, iwl_ctkill_exit_task, sc);
	TASK_INIT(&sc->sc_bmiss_task, 0, iwl_bmiss_task, sc);
	TASK_INIT(&sc->sc_ba_task, 0, iwl_ba_task, sc);
	TASK_INIT(&sc->sc_mac_ctxt_task, 0, iwl_mac_ctxt_task, sc);
	TASK_INIT(&sc->sc_setrates_task, 0, iwl_setrates_task, sc);

	sc->sc_tq = taskqueue_create("iwlng_taskq", M_WAITOK,
	    taskqueue_thread_enqueue, &sc->sc_tq);
	error = taskqueue_start_threads(&sc->sc_tq, 1, PI_NET, "%s taskq",
	    device_get_nameunit(dev));
	if (error != 0) {
		device_printf(dev, "can't start taskq thread, error %d\n",
		    error);
		goto fail;
	}

	SYSCTL_ADD_INT(device_get_sysctl_ctx(dev),
	    SYSCTL_CHILDREN(device_get_sysctl_tree(dev)), OID_AUTO, "debug",
	    CTLFLAG_RW, &sc->sc_debug, 0, "debug message mask");
	SYSCTL_ADD_UINT(device_get_sysctl_ctx(dev),
	    SYSCTL_CHILDREN(device_get_sysctl_tree(dev)), OID_AUTO, "restarts",
	    CTLFLAG_RD, &sc->sc_restarts, 0,
	    "number of restarts after a firmware or hardware error");
	SYSCTL_ADD_UINT(device_get_sysctl_ctx(dev),
	    SYSCTL_CHILDREN(device_get_sysctl_tree(dev)), OID_AUTO,
	    "frame_release", CTLFLAG_RD, &sc->sc_frame_release, 0,
	    "number of ignored RX reorder (frame release) notifications");
	SYSCTL_ADD_UINT(device_get_sysctl_ctx(dev),
	    SYSCTL_CHILDREN(device_get_sysctl_tree(dev)), OID_AUTO,
	    "ctkill_backoff", CTLFLAG_RW, &sc->sc_ctkill_duration, 0,
	    "seconds the radio stays off after a critical temperature event");

	error = iwl_pci_attach(dev);
	if (error != 0)
		goto fail;

	sc->sc_hw_rev = IWL_READ(sc, IWL_CSR_HW_REV);
	sc->sc_hw_id = (sc->sc_devid << 16) + pci_get_subdevice(dev);

	/*
	 * In the 8000 HW family the format of the 4 bytes of CSR_HW_REV have
	 * changed, and now the revision step also includes bit 0-1 (no more
	 * "dash" value). To keep hw_rev backwards compatible - we'll store it
	 * in the old format.
	 */
	sc->sc_hw_rev = (sc->sc_hw_rev & 0xfff0) |
	    (IWL_CSR_HW_REV_STEP(sc->sc_hw_rev << 2) << 2);

	if (iwl_prepare_card_hw(sc) != 0) {
		device_printf(dev, "could not initialize hardware\n");
		goto fail;
	}

	/*
	 * In order to recognize C step the driver should read the
	 * chip version id located at the AUX bus MISC address.
	 */
	IWL_SETBITS(sc, IWL_CSR_GP_CNTRL, IWL_CSR_GP_CNTRL_REG_FLAG_INIT_DONE);
	DELAY(2);
	if (!iwl_poll_bit(sc, IWL_CSR_GP_CNTRL,
	    IWL_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY,
	    IWL_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY, 25000)) {
		device_printf(dev, "failed to wake up the nic\n");
		goto fail;
	}
	if (iwl_nic_lock(sc)) {
		hw_step = iwl_read_prph(sc, IWL_WFPM_CTRL_REG);
		hw_step |= IWL_ENABLE_WFPM;
		iwl_write_prph(sc, IWL_WFPM_CTRL_REG, hw_step);
		hw_step = iwl_read_prph(sc, IWL_AUX_MISC_REG);
		hw_step = (hw_step >> IWL_HW_STEP_LOCATION_BITS) & 0xF;
		if (hw_step == 0x3)
			sc->sc_hw_rev = (sc->sc_hw_rev & 0xFFFFFFF3) |
			    (IWL_SILICON_C_STEP << 2);
		iwl_nic_unlock(sc);
	} else {
		device_printf(dev, "failed to lock the nic\n");
		goto fail;
	}

	/* Firmware transfer buffer (16-byte aligned). */
	error = iwl_dma_contig_alloc(sc->sc_dmat, &sc->fw_dma,
	    IWL_FWDMASEGSZ, 16);
	if (error != 0) {
		device_printf(dev, "could not allocate firmware DMA memory\n");
		goto fail;
	}

	/* "Keep warm" page, used internally by the card. */
	error = iwl_dma_contig_alloc(sc->sc_dmat, &sc->kw_dma, 4096, 4096);
	if (error != 0) {
		device_printf(dev, "could not allocate keep warm page\n");
		goto fail;
	}

	/* Interrupt cause table. */
	error = iwl_dma_contig_alloc(sc->sc_dmat, &sc->ict_dma,
	    IWL_ICT_SIZE, 1 << IWL_ICT_PADDR_SHIFT);
	if (error != 0) {
		device_printf(dev, "could not allocate ICT table\n");
		goto fail;
	}

	/* TX scheduler byte count tables, 1KB aligned. */
	error = iwl_dma_contig_alloc(sc->sc_dmat, &sc->sched_dma,
	    IWL_MAX_QUEUES * sizeof(struct iwl_agn_scd_bc_tbl), 1024);
	if (error != 0) {
		device_printf(dev, "could not allocate TX scheduler rings\n");
		goto fail;
	}

	for (txq_i = 0; txq_i < nitems(sc->txq); txq_i++) {
		error = iwl_alloc_tx_ring(sc, &sc->txq[txq_i], txq_i);
		if (error != 0) {
			device_printf(dev, "could not allocate TX ring %d\n",
			    txq_i);
			goto fail;
		}
	}

	error = iwl_alloc_rx_ring(sc, &sc->rxq);
	if (error != 0) {
		device_printf(dev, "could not allocate RX ring\n");
		goto fail;
	}

	/* Clear pending interrupts. */
	IWL_WRITE(sc, IWL_CSR_INT, 0xffffffff);

	/*
	 * The firmware image (and the root file system it may live on)
	 * is not necessarily available yet; finish attaching once
	 * interrupts are enabled.
	 */
	sc->sc_preinit_hook.ich_func = iwl_preinit;
	sc->sc_preinit_hook.ich_arg = sc;
	if (config_intrhook_establish(&sc->sc_preinit_hook) != 0) {
		device_printf(dev, "config_intrhook_establish failed\n");
		goto fail;
	}

	return (0);

fail:
	iwl_detach_local(sc, 0);
	return (ENXIO);
}

/*
 * Load the INIT firmware and run calibrations (or, with justnvm, only
 * read the NVM).
 */
static int
iwl_run_init_ucode(struct iwl_softc *sc, int justnvm)
{
	const int wait_flags = (IWL_INIT_COMPLETE | IWL_CALIB_COMPLETE);
	int error;

	IWL_LOCK_ASSERT(sc);

	if ((sc->sc_flags & IWL_FLAG_RFKILL) && !justnvm) {
		device_printf(sc->sc_dev,
		    "radio is disabled by hardware switch\n");
		return (EPERM);
	}

	sc->sc_init_complete = 0;
	error = iwl_load_ucode_wait_alive(sc, IWL_UCODE_TYPE_INIT);
	if (error != 0) {
		device_printf(sc->sc_dev, "failed to load init firmware\n");
		return (error);
	}

	if (justnvm) {
		error = iwl_nvm_init(sc);
		if (error != 0) {
			device_printf(sc->sc_dev, "failed to read nvm\n");
			return (error);
		}
		return (0);
	}

	error = iwl_sf_config(sc, IWL_SF_INIT_OFF);
	if (error != 0)
		return (error);

	/* Send TX valid antennas before triggering calibrations */
	error = iwl_send_tx_ant_cfg(sc, iwl_fw_valid_tx_ant(sc));
	if (error != 0)
		return (error);

	/*
	 * Send phy configurations command to init uCode
	 * to start the 16.0 uCode init image internal calibrations.
	 */
	error = iwl_send_phy_cfg_cmd(sc);
	if (error != 0)
		return (error);

	/*
	 * Nothing to do but wait for the init complete and phy DB
	 * notifications from the firmware.
	 */
	while ((sc->sc_init_complete & wait_flags) != wait_flags) {
		error = msleep(&sc->sc_init_complete, &sc->sc_mtx, 0,
		    "iwlinit", 2 * hz);
		if (error != 0) {
			device_printf(sc->sc_dev,
			    "timeout waiting for calibration results "
			    "(0x%x)\n", sc->sc_init_complete);
			break;
		}
		if (sc->sc_flags & IWL_FLAG_HW_ERR) {
			error = EIO;
			break;
		}
	}

	return (error);
}

static void
iwl_setup_ht(struct iwl_softc *sc)
{
	struct ieee80211com *ic = &sc->sc_ic;
	uint8_t rx_ant;

	if (!sc->sc_nvm.sku_cap_11n_enable || iwl_disable_11n)
		return;

	ic->ic_htcaps = IEEE80211_HTC_HT |	/* HT operation */
	    IEEE80211_HTCAP_SMPS_OFF |		/* SM PS mode disabled */
	    IEEE80211_HTCAP_CHWIDTH40 |		/* 40 MHz channel width */
	    IEEE80211_HTCAP_SHORTGI20 |		/* short GI in 20 MHz */
	    IEEE80211_HTCAP_SHORTGI40 |		/* short GI in 40 MHz */
	    IEEE80211_HTCAP_DSSSCCK40 |		/* DSSS/CCK in 40 MHz */
	    IEEE80211_HTCAP_MAXAMSDU_3839 |	/* max A-MSDU length */
	    IEEE80211_HTC_RXUNEQUAL;
	if (iwl_ampdu_tx)
		ic->ic_htcaps |= IEEE80211_HTC_AMPDU;	/* A-MPDU TX */

	rx_ant = iwl_fw_valid_rx_ant(sc);
	ic->ic_txstream = iwl_mimo_enabled(sc) ? 2 : 1;
	ic->ic_rxstream = ((rx_ant & IWL_ANT_AB) == IWL_ANT_AB &&
	    !sc->sc_nvm.sku_cap_mimo_disable) ? 2 : 1;
}

static void
iwl_radiotap_attach(struct iwl_softc *sc)
{
	struct ieee80211com *ic = &sc->sc_ic;

	ieee80211_radiotap_attach(ic,
	    &sc->sc_txtap.wt_ihdr, sizeof(sc->sc_txtap),
	    IWL_TX_RADIOTAP_PRESENT,
	    &sc->sc_rxtap.wr_ihdr, sizeof(sc->sc_rxtap),
	    IWL_RX_RADIOTAP_PRESENT);
}

static void
iwl_preinit(void *arg)
{
	struct iwl_softc *sc = arg;
	device_t dev = sc->sc_dev;
	struct ieee80211com *ic = &sc->sc_ic;
	int error, i;

	/* firmware_get() may sleep; do not hold the driver lock. */
	error = iwl_read_firmware(sc);
	if (error != 0)
		goto fail;

	IWL_LOCK(sc);
	if ((error = iwl_start_hw(sc)) != 0) {
		device_printf(dev, "could not initialize hardware\n");
		IWL_UNLOCK(sc);
		goto fail;
	}

	error = iwl_run_init_ucode(sc, 1);
	iwl_stop_device(sc);
	if (error != 0) {
		IWL_UNLOCK(sc);
		goto fail;
	}
	sc->sc_flags |= IWL_FLAG_STOPPED;
	IWL_UNLOCK(sc);

	device_printf(dev, "hw rev 0x%x, fw %s (%s), address %6D\n",
	    sc->sc_hw_rev & IWL_CSR_HW_REV_TYPE_MSK, sc->sc_fwver,
	    sc->sc_fw.fw_name, sc->sc_nvm.hw_addr, ":");

	ic->ic_softc = sc;
	ic->ic_name = device_get_nameunit(dev);
	ic->ic_phytype = IEEE80211_T_OFDM;	/* not only, but not used */
	ic->ic_opmode = IEEE80211_M_STA;	/* default to BSS mode */
	IEEE80211_ADDR_COPY(ic->ic_macaddr, sc->sc_nvm.hw_addr);

	/*
	 * Set device capabilities.  IEEE80211_C_PMGT is not advertised:
	 * the power table ignores IEEE80211_F_PMGTON, so 802.11 power
	 * save would be accepted by net80211 but never enabled.
	 */
	ic->ic_caps =
	    IEEE80211_C_STA |
	    IEEE80211_C_WPA |		/* WPA/RSN */
	    IEEE80211_C_WME |
	    IEEE80211_C_SHSLOT |	/* short slot time supported */
	    IEEE80211_C_SHPREAMBLE;	/* short preamble supported */
	ic->ic_flags_ext |= IEEE80211_FEXT_SCAN_OFFLOAD;
	ic->ic_flags_ext |= IEEE80211_FEXT_SEQNO_OFFLOAD;

	iwl_setup_ht(sc);

	for (i = 0; i < nitems(sc->sc_phyctxt); i++) {
		sc->sc_phyctxt[i].id = i;
		sc->sc_phyctxt[i].color = 0;
		sc->sc_phyctxt[i].ref = 0;
		sc->sc_phyctxt[i].channel = NULL;
		sc->sc_phyctxt[i].sco = IEEE80211_HTINFO_2NDCHAN_NONE;
	}
	sc->sc_noise = -96;

	iwl_getradiocaps(ic, IEEE80211_CHAN_MAX, &ic->ic_nchans,
	    ic->ic_channels);
	if (ic->ic_nchans == 0) {
		device_printf(dev, "no usable channels in NVM\n");
		goto fail;
	}

	ieee80211_ifattach(ic);
	ic->ic_vap_create = iwl_vap_create;
	ic->ic_vap_delete = iwl_vap_delete;
	ic->ic_raw_xmit = iwl_raw_xmit;
	ic->ic_node_alloc = iwl_node_alloc;
	ic->ic_scan_start = iwl_scan_start;
	ic->ic_scan_end = iwl_scan_end;
	ic->ic_update_mcast = iwl_update_mcast;
	ic->ic_getradiocaps = iwl_getradiocaps;
	ic->ic_set_channel = iwl_set_channel;
	ic->ic_update_chw = iwl_update_chw;
	ic->ic_scan_curchan = iwl_scan_curchan;
	ic->ic_scan_mindwell = iwl_scan_mindwell;
	ic->ic_parent = iwl_parent;
	ic->ic_transmit = iwl_transmit;

	sc->sc_ampdu_rx_start = ic->ic_ampdu_rx_start;
	ic->ic_ampdu_rx_start = iwl_ampdu_rx_start;
	sc->sc_ampdu_rx_stop = ic->ic_ampdu_rx_stop;
	ic->ic_ampdu_rx_stop = iwl_ampdu_rx_stop;
	sc->sc_addba_request = ic->ic_addba_request;
	ic->ic_addba_request = iwl_addba_request;
	sc->sc_addba_response = ic->ic_addba_response;
	ic->ic_addba_response = iwl_addba_response;
	sc->sc_addba_stop = ic->ic_addba_stop;
	ic->ic_addba_stop = iwl_addba_stop;
	sc->sc_bar_response = ic->ic_bar_response;
	ic->ic_bar_response = iwl_bar_response;

	iwl_radiotap_attach(sc);
	if (bootverbose)
		ieee80211_announce(ic);

	sc->sc_attached = 2;	/* net80211 attached */
	config_intrhook_disestablish(&sc->sc_preinit_hook);
	return;

fail:
	config_intrhook_disestablish(&sc->sc_preinit_hook);
	iwl_detach_local(sc, 0);
}

static int
iwl_detach_local(struct iwl_softc *sc, int do_net80211)
{
	device_t dev = sc->sc_dev;
	int i;

	if (!sc->sc_attached)
		return (0);

	IWL_LOCK(sc);
	sc->sc_flags |= IWL_FLAG_DETACHING;
	IWL_UNLOCK(sc);

	/* The CT-kill callout enqueues a task; stop it before the drain. */
	callout_drain(&sc->sc_ctkill_ch);

	/* Our tasks become no-ops once DETACHING is set. */
	if (sc->sc_tq != NULL)
		taskqueue_drain_all(sc->sc_tq);

	if (do_net80211) {
		ieee80211_draintask(&sc->sc_ic, &sc->sc_es_task);
		IWL_LOCK(sc);
		iwl_stop(sc);
		IWL_UNLOCK(sc);
		ieee80211_ifdetach(&sc->sc_ic);
	}

	if (sc->sc_tq != NULL) {
		taskqueue_drain_all(sc->sc_tq);
		taskqueue_free(sc->sc_tq);
		sc->sc_tq = NULL;
	}

	callout_drain(&sc->sc_watchdog_to);

	if (sc->sc_mem != NULL) {
		IWL_LOCK(sc);
		iwl_stop_device(sc);
		IWL_UNLOCK(sc);
	}

	/* Free descriptor rings */
	iwl_free_rx_ring(sc, &sc->rxq);
	for (i = 0; i < nitems(sc->txq); i++)
		iwl_free_tx_ring(sc, &sc->txq[i]);

	iwl_free_fw_paging(sc);
	iwl_fw_info_free(&sc->sc_fw);
	iwl_phy_db_free(sc);

	iwl_dma_contig_free(&sc->sched_dma);
	iwl_dma_contig_free(&sc->ict_dma);
	iwl_dma_contig_free(&sc->kw_dma);
	iwl_dma_contig_free(&sc->fw_dma);

	for (i = 0; i < IWL_TX_RING_COUNT; i++) {
		free(sc->sc_cmd_resp_pkt[i], M_DEVBUF);
		sc->sc_cmd_resp_pkt[i] = NULL;
	}

	/* Finished with the hardware - detach things */
	iwl_pci_detach(dev);

	for (i = 0; i < WME_NUM_AC; i++)
		mbufq_drain(&sc->sc_snd[i]);
	IWL_LOCK_DESTROY(sc);
	sc->sc_attached = 0;

	return (0);
}

static int
iwl_detach(device_t dev)
{
	struct iwl_softc *sc = device_get_softc(dev);

	return (iwl_detach_local(sc, sc->sc_attached == 2));
}

static int
iwl_suspend(device_t dev)
{
	struct iwl_softc *sc = device_get_softc(dev);

	if (sc->sc_attached != 2)
		return (0);

	/*
	 * Keep the CT-kill back-off from ending, and so restarting the
	 * vaps, while the system suspends; iwl_resume() restarts it.
	 */
	IWL_LOCK(sc);
	sc->sc_flags |= IWL_FLAG_SUSPENDED;
	callout_stop(&sc->sc_ctkill_ch);
	IWL_UNLOCK(sc);
	taskqueue_drain(sc->sc_tq, &sc->sc_ctkill_exit_task);

	ieee80211_suspend_all(&sc->sc_ic);
	return (0);
}

static int
iwl_resume(device_t dev)
{
	struct iwl_softc *sc = device_get_softc(dev);

	/* Clear device-specific "PCI retry timeout" register (41h). */
	pci_write_config(dev, PCI_CFG_RETRY_TIMEOUT, 0x00, 1);

	if (sc->sc_attached != 2)
		return (0);

	/*
	 * The device may have lost power in suspend, and with it the
	 * RF_KILL interrupt mask.  If it is down (no vap running, nothing
	 * being brought up), wake it, re-arm that interrupt and resync
	 * IWL_FLAG_RFKILL, as Linux _iwl_pci_resume() does.  Otherwise
	 * iwl_init() or iwl_stop() does this through iwl_start_hw() or
	 * iwl_stop_device().
	 */
	IWL_LOCK(sc);
	if ((sc->sc_flags & (IWL_FLAG_DETACHING | IWL_FLAG_BUSY |
	    IWL_FLAG_HW_INITED)) == 0) {
		if (IWL_READ(sc, IWL_CSR_GP_CNTRL) == 0xffffffff)
			device_printf(dev, "device not responding after "
			    "resume\n");
		else if (iwl_prepare_card_hw(sc) != 0)
			device_printf(dev, "device not ready after resume\n");
		else {
			iwl_enable_rfkill_int(sc);
			iwl_check_rfkill(sc);
		}
	}
	sc->sc_flags &= ~IWL_FLAG_SUSPENDED;
	if (sc->sc_flags & IWL_FLAG_CTKILL)
		callout_reset(&sc->sc_ctkill_ch,
		    MAX(1, MIN(sc->sc_ctkill_duration,
		    IWL_CTKILL_DURATION_MAX)) * hz, iwl_ctkill_timeout, sc);
	IWL_UNLOCK(sc);

	ieee80211_resume_all(&sc->sc_ic);
	return (0);
}

/*
 * Device bring-up and shutdown.
 */

static int
iwl_init_hw(struct iwl_softc *sc)
{
	struct ieee80211com *ic = &sc->sc_ic;
	int error, i, ac, qid;

	IWL_LOCK_ASSERT(sc);

	if ((error = iwl_start_hw(sc)) != 0) {
		device_printf(sc->sc_dev, "could not initialize hardware\n");
		return (error);
	}

	error = iwl_run_init_ucode(sc, 0);
	if (error != 0)
		return (error);

	/*
	 * Should stop and start HW since that INIT
	 * image just loaded
	 */
	iwl_stop_device(sc);
	error = iwl_start_hw(sc);
	if (error != 0) {
		device_printf(sc->sc_dev, "could not initialize hardware\n");
		return (error);
	}

	/* Restart, this time with the regular firmware */
	error = iwl_load_ucode_wait_alive(sc, IWL_UCODE_TYPE_REGULAR);
	if (error != 0) {
		device_printf(sc->sc_dev, "could not load firmware\n");
		return (error);
	}

	/* Keep the device awake while it is being configured. */
	if (!iwl_nic_lock(sc))
		return (EBUSY);

	error = iwl_send_tx_ant_cfg(sc, iwl_fw_valid_tx_ant(sc));
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not init tx ant config (error %d)\n", error);
		goto err;
	}

	error = iwl_send_phy_db_data(sc);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not init phy db (error %d)\n", error);
		goto err;
	}

	error = iwl_send_phy_cfg_cmd(sc);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not send phy config (error %d)\n", error);
		goto err;
	}

	error = iwl_send_bt_init_conf(sc);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not init bt coex (error %d)\n", error);
		goto err;
	}

	if (iwl_fw_has_capa(sc, IWL_UCODE_TLV_CAPA_SOC_LATENCY_SUPPORT)) {
		error = iwl_send_soc_conf(sc);
		if (error != 0)
			goto err;
	}

	error = iwl_send_dqa_cmd(sc);
	if (error != 0)
		goto err;

	/* Add auxiliary station for scanning */
	error = iwl_add_aux_sta(sc);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not add aux station (error %d)\n", error);
		goto err;
	}

	for (i = 0; i < IWL_NUM_PHY_CTX; i++) {
		/*
		 * The channel used here isn't relevant as it's
		 * going to be overwritten in the other flows.
		 * For now use the first channel we have.
		 */
		sc->sc_phyctxt[i].id = i;
		sc->sc_phyctxt[i].channel = &ic->ic_channels[0];
		sc->sc_phyctxt[i].sco = IEEE80211_HTINFO_2NDCHAN_NONE;
		error = iwl_phy_ctxt_cmd(sc, &sc->sc_phyctxt[i], 1, 1,
		    IWL_FW_CTXT_ACTION_ADD, 0);
		if (error != 0) {
			device_printf(sc->sc_dev,
			    "could not add phy context %d (error %d)\n",
			    i, error);
			goto err;
		}
	}

	error = iwl_config_ltr(sc);
	if (error != 0)
		device_printf(sc->sc_dev,
		    "PCIe LTR configuration failed (error %d)\n", error);

	if (iwl_fw_has_capa(sc, IWL_UCODE_TLV_CAPA_CT_KILL_BY_FW)) {
		error = iwl_send_temp_report_ths_cmd(sc);
		if (error != 0)
			goto err;
	}

	error = iwl_power_update_device(sc);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not send power command (error %d)\n", error);
		goto err;
	}

	if (iwl_fw_has_capa(sc, IWL_UCODE_TLV_CAPA_LAR_SUPPORT)) {
		error = iwl_send_update_mcc_cmd(sc, "ZZ");
		if (error != 0) {
			device_printf(sc->sc_dev,
			    "could not init LAR (error %d)\n", error);
			goto err;
		}
	}

	error = iwl_config_umac_scan(sc);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not configure scan (error %d)\n", error);
		goto err;
	}

	for (ac = 0; ac < WME_NUM_AC; ac++) {
		static const uint8_t ac2fifo[] = {
			IWL_TX_FIFO_BE, IWL_TX_FIFO_BK,
			IWL_TX_FIFO_VI, IWL_TX_FIFO_VO,
		};

		qid = ac + IWL_DQA_MIN_MGMT_QUEUE;
		error = iwl_enable_txq(sc, IWL_STATION_ID, qid, ac2fifo[ac],
		    0, IWL_TID_NON_QOS, 0);
		if (error != 0) {
			device_printf(sc->sc_dev,
			    "could not enable Tx queue %d (error %d)\n",
			    ac, error);
			goto err;
		}
	}

	error = iwl_disable_beacon_filter(sc);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not disable beacon filter (error %d)\n", error);
		goto err;
	}

err:
	iwl_nic_unlock(sc);
	return (error);
}

static void
iwl_init(struct iwl_softc *sc)
{
	int error;

	IWL_LOCK_ASSERT(sc);

	if (sc->sc_flags & IWL_FLAG_HW_INITED)
		return;

	/* iwl_ctkill_exit_task() brings the radio back after the back-off. */
	if (sc->sc_flags & IWL_FLAG_CTKILL) {
		device_printf(sc->sc_dev, "could not start device (error %d): "
		    "critical temperature back-off\n", ENXIO);
		return;
	}

	sc->sc_generation++;
	sc->sc_flags &= ~(IWL_FLAG_STOPPED | IWL_FLAG_HW_ERR);

	/*
	 * A firmware crash during bring-up fails this function and leaves
	 * the device stopped; iwl_restart_task() does not restart it.
	 */
	sc->sc_flags |= IWL_FLAG_INIT_IN_PROGRESS;
	error = iwl_init_hw(sc);
	sc->sc_flags &= ~IWL_FLAG_INIT_IN_PROGRESS;
	if (error == 0 && (sc->sc_flags & IWL_FLAG_HW_ERR))
		error = EIO;
	if (error != 0) {
		device_printf(sc->sc_dev, "could not start device (error %d)\n",
		    error);
		iwl_stop(sc);
		return;
	}

	sc->sc_flags |= IWL_FLAG_HW_INITED;
	callout_reset(&sc->sc_watchdog_to, hz, iwl_watchdog, sc);
}

static void
iwl_xmit_queue_drain(struct iwl_softc *sc)
{
	struct ieee80211_node *ni;
	struct mbuf *m;
	int ac;

	for (ac = 0; ac < WME_NUM_AC; ac++) {
		while ((m = mbufq_dequeue(&sc->sc_snd[ac])) != NULL) {
			ni = (struct ieee80211_node *)m->m_pkthdr.rcvif;
			ieee80211_free_node(ni);
			m_freem(m);
		}
	}
}

static void
iwl_stop(struct iwl_softc *sc)
{
	struct ieee80211com *ic = &sc->sc_ic;
	struct ieee80211vap *vap = TAILQ_FIRST(&ic->ic_vaps);

	IWL_LOCK_ASSERT(sc);

	sc->sc_flags &= ~IWL_FLAG_HW_INITED;
	sc->sc_flags |= IWL_FLAG_STOPPED;
	sc->sc_generation++;
	memset(sc->sc_tx_timer, 0, sizeof(sc->sc_tx_timer));

	iwl_xmit_queue_drain(sc);
	iwl_stop_device(sc);

	/* Firmware state is gone; forget about it. */
	sc->sc_flags &= ~(IWL_FLAG_SCANNING | IWL_FLAG_MAC_ACTIVE |
	    IWL_FLAG_BINDING_ACTIVE | IWL_FLAG_STA_ACTIVE |
	    IWL_FLAG_TE_ACTIVE);
	sc->sc_rx_ba_sessions = 0;
	sc->sc_ba_start_tidmask = sc->sc_ba_stop_tidmask = 0;
	sc->sc_ba_tx_abort_tidmask = sc->sc_ba_tx_bar_tidmask = 0;
	sc->sc_ba_tx_start_tidmask = sc->sc_ba_tx_stop_tidmask = 0;
	if (vap != NULL && vap->iv_bss != NULL) {
		IWL_NODE(vap->iv_bss)->in_phyctxt = NULL;
		IWL_NODE(vap->iv_bss)->in_agg_qready = 0;
		memset(IWL_NODE(vap->iv_bss)->in_rx_baid,
		    IWL_RX_REORDER_DATA_INVALID_BAID,
		    sizeof(IWL_NODE(vap->iv_bss)->in_rx_baid));
	}
}

static void
iwl_parent(struct ieee80211com *ic)
{
	struct iwl_softc *sc = ic->ic_softc;
	int startall = 0;
	int rfkill = 0;

	IWL_LOCK(sc);
	if (sc->sc_flags & IWL_FLAG_DETACHING) {
		IWL_UNLOCK(sc);
		return;
	}
	while (sc->sc_flags & IWL_FLAG_BUSY)
		msleep(&sc->sc_flags, &sc->sc_mtx, 0, "iwlpar", 0);
	sc->sc_flags |= IWL_FLAG_BUSY;
	if (ic->ic_nrunning > 0) {
		if (!(sc->sc_flags & IWL_FLAG_HW_INITED)) {
			rfkill = iwl_check_rfkill(sc);
			if (!rfkill) {
				iwl_init(sc);
				if (sc->sc_flags & IWL_FLAG_HW_INITED)
					startall = 1;
			}
			/*
			 * The vap stays marked running, so neither
			 * ieee80211_resume_all() nor ieee80211_start_all()
			 * would bring the device up once the switch is
			 * released; iwl_rftoggle_task() has to.
			 */
			sc->sc_rfkill_pending_start = !startall &&
			    (sc->sc_flags & IWL_FLAG_RFKILL) != 0;
		}
	} else {
		sc->sc_rfkill_pending_start = 0;
		if (sc->sc_flags & IWL_FLAG_HW_INITED)
			iwl_stop(sc);
	}
	sc->sc_flags &= ~IWL_FLAG_BUSY;
	wakeup(&sc->sc_flags);
	IWL_UNLOCK(sc);

	if (startall)
		ieee80211_start_all(ic);
	else if (rfkill)
		device_printf(sc->sc_dev,
		    "radio is disabled by hardware switch\n");
}

static void
iwl_rftoggle_task(void *arg, int npending __unused)
{
	struct iwl_softc *sc = arg;
	struct ieee80211com *ic = &sc->sc_ic;
	int pending, rfkill, was_killed;

	if (sc->sc_attached != 2 || (sc->sc_flags & IWL_FLAG_DETACHING))
		return;

	IWL_LOCK(sc);
	was_killed = (sc->sc_flags & IWL_FLAG_RFKILL) != 0;
	rfkill = iwl_check_rfkill(sc);
	pending = 0;
	if (!rfkill) {
		pending = sc->sc_rfkill_pending_start;
		sc->sc_rfkill_pending_start = 0;
	}
	IWL_UNLOCK(sc);

	if (rfkill == was_killed && !rfkill && !pending)
		return;
	if (rfkill) {
		device_printf(sc->sc_dev,
		    "rfkill switch on, disabling radio\n");
		ieee80211_suspend_all(ic);
		ieee80211_notify_radio(ic, 0);
	} else {
		device_printf(sc->sc_dev,
		    "rfkill switch off, enabling radio\n");
		ieee80211_resume_all(ic);
		ieee80211_notify_radio(ic, 1);
		/*
		 * A vap brought up under rfkill is still marked running,
		 * so ieee80211_resume_all() skips it.  Re-initialise the
		 * device, as OpenBSD iwm_init_task() does on a toggle:
		 * iwl_parent() brings it up and calls
		 * ieee80211_start_all().
		 */
		if (pending)
			ieee80211_runtask(ic, &ic->ic_parent_task);
	}
}

/*
 * Firmware crashed or hardware error: restart everything, at most
 * IWL_RESTART_MAX times in a row (see if_iwlngvar.h).
 */
static void
iwl_restart_task(void *arg, int npending __unused)
{
	struct iwl_softc *sc = arg;
	struct ieee80211com *ic = &sc->sc_ic;
	struct ieee80211vap *vap;
	int restart;

	if (sc->sc_attached != 2)
		return;

	IWL_LOCK(sc);
	if (sc->sc_flags & IWL_FLAG_DETACHING) {
		IWL_UNLOCK(sc);
		return;
	}

	/*
	 * A crash while the device is being brought up or down is handled
	 * by that path: iwl_init() fails and leaves the device stopped.
	 * HW_INITED is only set once iwl_init_hw() has succeeded, so this
	 * also catches a crash during a bring-up that has already failed.
	 * Restarting here would let a firmware that crashes during
	 * bring-up restart forever.
	 */
	if ((sc->sc_flags & (IWL_FLAG_BUSY | IWL_FLAG_INIT_IN_PROGRESS)) ||
	    (sc->sc_flags & IWL_FLAG_HW_INITED) == 0) {
		IWL_DPRINTF(sc, IWL_DEBUG_RESET,
		    "%s: device not up, not restarting\n", __func__);
		IWL_UNLOCK(sc);
		return;
	}
	iwl_stop(sc);

	if (sc->sc_restart_count > 0 &&
	    ticks - sc->sc_restart_last >= IWL_RESTART_WINDOW * hz)
		sc->sc_restart_count = 0;
	if (sc->sc_restart_count >= IWL_RESTART_MAX) {
		/* Start afresh once the user brings the interface up. */
		sc->sc_restart_count = 0;
		restart = 0;
	} else {
		sc->sc_restart_count++;
		sc->sc_restart_last = ticks;
		sc->sc_restarts++;
		restart = 1;
	}
	IWL_UNLOCK(sc);

	/* The scan died with the firmware; let net80211 finish it. */
	vap = TAILQ_FIRST(&ic->ic_vaps);
	if (vap != NULL && (ic->ic_flags & IEEE80211_F_SCAN))
		ieee80211_cancel_scan(vap);

	if (!restart) {
		device_printf(sc->sc_dev, "too many firmware restarts, "
		    "leaving device stopped until the interface is brought "
		    "down and up\n");
		/* Take the vaps to INIT so the link goes down too. */
		ieee80211_stop_all(ic);
		return;
	}
	device_printf(sc->sc_dev, "restarting\n");
	ieee80211_restart_all(ic);
}

/*
 * Critical temperature (CT-kill): turn the radio off and keep the device
 * stopped until iwl_ctkill_timeout() ends the back-off.  Restarting at
 * once would only bring up a chip that is still too hot.  The firmware
 * does the thermal management (CT_KILL_BY_FW), so, as Linux iwlwifi does
 * in that case, the back-off is a fixed time and the temperature is not
 * read again before the radio comes back.
 */
static void
iwl_ctkill_task(void *arg, int npending __unused)
{
	struct iwl_softc *sc = arg;
	struct ieee80211com *ic = &sc->sc_ic;

	if (sc->sc_attached != 2 || (sc->sc_flags & IWL_FLAG_DETACHING))
		return;

	/* Takes the net80211 com lock; sc_mtx must not be held. */
	ieee80211_suspend_all(ic);
	ieee80211_notify_radio(ic, 0);

	IWL_LOCK(sc);
	/* Let a running iwl_parent() finish first; it cannot start again. */
	while (sc->sc_flags & IWL_FLAG_BUSY)
		msleep(&sc->sc_flags, &sc->sc_mtx, 0, "iwlctk", 0);
	if ((sc->sc_flags & IWL_FLAG_DETACHING) == 0)
		iwl_stop(sc);
	IWL_UNLOCK(sc);
}

static void
iwl_ctkill_timeout(void *arg)
{
	struct iwl_softc *sc = arg;

	IWL_LOCK_ASSERT(sc);

	if ((sc->sc_flags & IWL_FLAG_DETACHING) == 0)
		taskqueue_enqueue(sc->sc_tq, &sc->sc_ctkill_exit_task);
}

static void
iwl_ctkill_exit_task(void *arg, int npending __unused)
{
	struct iwl_softc *sc = arg;
	struct ieee80211com *ic = &sc->sc_ic;

	IWL_LOCK(sc);
	/* While suspended, iwl_resume() restarts the back-off. */
	if ((sc->sc_flags & (IWL_FLAG_DETACHING | IWL_FLAG_SUSPENDED)) ||
	    (sc->sc_flags & IWL_FLAG_CTKILL) == 0) {
		IWL_UNLOCK(sc);
		return;
	}
	sc->sc_flags &= ~IWL_FLAG_CTKILL;
	IWL_UNLOCK(sc);

	/* Not attached to net80211 yet: clearing the flag is enough. */
	if (sc->sc_attached != 2)
		return;

	device_printf(sc->sc_dev,
	    "critical temperature back-off over, enabling radio\n");
	ieee80211_notify_radio(ic, 1);
	ieee80211_resume_all(ic);
	/*
	 * A vap brought up during the back-off (ifconfig up, rfkill release,
	 * resume, restart) is already running, so ieee80211_resume_all()
	 * skips it and iwl_init() refused to start the device then.  Run
	 * iwl_parent() again; it does nothing if the device is up or no vap
	 * is running.
	 */
	ieee80211_runtask(ic, &ic->ic_parent_task);
}

static void
iwl_watchdog(void *arg)
{
	struct iwl_softc *sc = arg;
	int qid;

	IWL_LOCK_ASSERT(sc);

	if ((sc->sc_flags & IWL_FLAG_HW_INITED) == 0)
		return;

	/*
	 * Each TX queue has its own timer, so a wedged queue is noticed
	 * while the other queues keep completing frames.
	 */
	for (qid = 0; qid < nitems(sc->sc_tx_timer); qid++) {
		if (sc->sc_tx_timer[qid] > 0 && --sc->sc_tx_timer[qid] == 0) {
			device_printf(sc->sc_dev, "device timeout\n");
			iwl_nic_error(sc);
			counter_u64_add(sc->sc_ic.ic_oerrors, 1);
			sc->sc_flags |= IWL_FLAG_HW_ERR;
			taskqueue_enqueue(sc->sc_tq, &sc->sc_restart_task);
			return;
		}
	}
	callout_reset(&sc->sc_watchdog_to, hz, iwl_watchdog, sc);
}

/*
 * net80211 VAP and node management.
 */

static void
iwl_vap_update_mac(struct ieee80211vap *vap)
{
	struct iwl_softc *sc = vap->iv_ic->ic_softc;

	taskqueue_enqueue(sc->sc_tq, &sc->sc_mac_ctxt_task);
}

static int
iwl_vap_update_wme(struct ieee80211vap *vap,
    const struct wmeParams *wme_params)
{
	iwl_vap_update_mac(vap);
	return (0);
}

static struct ieee80211vap *
iwl_vap_create(struct ieee80211com *ic, const char name[IFNAMSIZ], int unit,
    enum ieee80211_opmode opmode, int flags,
    const uint8_t bssid[IEEE80211_ADDR_LEN],
    const uint8_t mac[IEEE80211_ADDR_LEN])
{
	struct iwl_vap *ivp;
	struct ieee80211vap *vap;

	if (!TAILQ_EMPTY(&ic->ic_vaps))		/* only one at a time */
		return (NULL);
	if (opmode != IEEE80211_M_STA)
		return (NULL);

	ivp = malloc(sizeof(struct iwl_vap), M_80211_VAP, M_WAITOK | M_ZERO);
	vap = &ivp->iv_vap;
	ieee80211_vap_setup(ic, vap, name, unit, opmode, flags, bssid);
	vap->iv_bmissthreshold = 10;		/* override default */
	/* Override with driver methods. */
	ivp->iv_newstate = vap->iv_newstate;
	vap->iv_newstate = iwl_newstate;
	vap->iv_updateslot = iwl_vap_update_mac;
	vap->iv_erp_protmode_update = iwl_vap_update_mac;
	vap->iv_preamble_update = iwl_vap_update_mac;
	vap->iv_ht_protmode_update = iwl_vap_update_mac;
	vap->iv_wme_update = iwl_vap_update_wme;

	/* A-MPDU RX parameters. */
	vap->iv_ampdu_rxmax = IEEE80211_HTCAP_MAXRXAMPDU_64K;
	vap->iv_ampdu_density = IEEE80211_HTCAP_MPDUDENSITY_NA;

	ieee80211_ratectl_init(vap);
	/* Complete setup. */
	ieee80211_vap_attach(vap, ieee80211_media_change,
	    ieee80211_media_status, mac);
	ic->ic_opmode = opmode;

	return (vap);
}

static void
iwl_vap_delete(struct ieee80211vap *vap)
{
	struct iwl_vap *ivp = IWL_VAP(vap);

	ieee80211_ratectl_deinit(vap);
	ieee80211_vap_detach(vap);
	free(ivp, M_80211_VAP);
}

static struct ieee80211_node *
iwl_node_alloc(struct ieee80211vap *vap, const uint8_t mac[IEEE80211_ADDR_LEN])
{
	struct iwl_node *in;

	in = malloc(sizeof(struct iwl_node), M_80211_NODE, M_NOWAIT | M_ZERO);
	if (in == NULL)
		return (NULL);
	in->in_id = IWL_DEFAULT_MACID;
	in->in_color = IWL_DEFAULT_COLOR;
	in->tid_disable_ampdu = 0xffff;
	memset(in->in_rx_baid, IWL_RX_REORDER_DATA_INVALID_BAID,
	    sizeof(in->in_rx_baid));
	return (&in->in_ni);
}

/* Re-send the MAC context after slot time/preamble/protection/WME change. */
static void
iwl_mac_ctxt_task(void *arg, int npending __unused)
{
	struct iwl_softc *sc = arg;
	struct ieee80211com *ic = &sc->sc_ic;
	struct ieee80211vap *vap;
	struct iwl_node *in;
	int error;

	IWL_LOCK(sc);
	vap = TAILQ_FIRST(&ic->ic_vaps);
	if (vap == NULL || vap->iv_bss == NULL ||
	    (sc->sc_flags & IWL_FLAG_DETACHING) ||
	    (sc->sc_flags & IWL_FLAG_MAC_ACTIVE) == 0 ||
	    (sc->sc_flags & IWL_FLAG_HW_INITED) == 0) {
		IWL_UNLOCK(sc);
		return;
	}
	in = IWL_NODE(vap->iv_bss);
	/* RUN->CSA keeps the firmware MAC associated (see iwl_newstate). */
	error = iwl_mac_ctxt_cmd(sc, in, IWL_FW_CTXT_ACTION_MODIFY,
	    vap->iv_state == IEEE80211_S_RUN ||
	    vap->iv_state == IEEE80211_S_CSA);
	if (error != 0)
		device_printf(sc->sc_dev, "failed to update MAC context "
		    "(error %d)\n", error);
	IWL_UNLOCK(sc);
}

/*
 * Re-send the link quality table after rate control picked a new rate
 * or the firmware disagreed with it.  iwl_rx_tx_cmd() runs in interrupt
 * context and cannot wait for the command.
 */
static void
iwl_setrates_task(void *arg, int npending __unused)
{
	struct iwl_softc *sc = arg;
	struct ieee80211com *ic = &sc->sc_ic;
	struct ieee80211vap *vap;
	struct ieee80211_node *ni;

	IWL_LOCK(sc);
	vap = TAILQ_FIRST(&ic->ic_vaps);
	if (vap == NULL || vap->iv_bss == NULL ||
	    vap->iv_state != IEEE80211_S_RUN ||
	    (sc->sc_flags & IWL_FLAG_DETACHING) ||
	    (sc->sc_flags & IWL_FLAG_STA_ACTIVE) == 0) {
		IWL_UNLOCK(sc);
		return;
	}
	/* iwl_setrates() sleeps; keep the node alive meanwhile. */
	ni = ieee80211_ref_node(vap->iv_bss);
	iwl_setrates(sc, IWL_NODE(ni));
	IWL_UNLOCK(sc);
	ieee80211_free_node(ni);
}

/*
 * Station state machine.
 */

static int
iwl_auth(struct ieee80211vap *vap, struct iwl_softc *sc)
{
	struct ieee80211_node *ni = vap->iv_bss;
	struct iwl_node *in = IWL_NODE(ni);
	uint32_t duration;
	int generation = sc->sc_generation, error;

	IWL_LOCK_ASSERT(sc);

	if (ni->ni_chan == IEEE80211_CHAN_ANYC)
		return (EINVAL);

	error = iwl_phy_ctxt_update(sc, &sc->sc_phyctxt[0], ni->ni_chan,
	    1, 1, IEEE80211_HTINFO_2NDCHAN_NONE);
	if (error != 0)
		return (error);
	in->in_phyctxt = &sc->sc_phyctxt[0];

	error = iwl_mac_ctxt_cmd(sc, in, IWL_FW_CTXT_ACTION_ADD, 0);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not add MAC context (error %d)\n", error);
		return (error);
	}
	sc->sc_flags |= IWL_FLAG_MAC_ACTIVE;

	error = iwl_binding_cmd(sc, in, IWL_FW_CTXT_ACTION_ADD);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not add binding (error %d)\n", error);
		goto rm_mac_ctxt;
	}
	sc->sc_flags |= IWL_FLAG_BINDING_ACTIVE;

	in->tid_disable_ampdu = 0xffff;
	error = iwl_add_sta_cmd(sc, in, 0);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not add sta (error %d)\n", error);
		goto rm_binding;
	}
	sc->sc_flags |= IWL_FLAG_STA_ACTIVE;

	/*
	 * Prevent the FW from wandering off channel during association
	 * by "protecting" the session with a time event.
	 */
	if (ni->ni_intval)
		duration = ni->ni_intval * 2;
	else
		duration = IEEE80211_DUR_TU;
	iwl_protect_session(sc, in, duration, ni->ni_intval / 2);

	return (0);

rm_binding:
	if (generation == sc->sc_generation) {
		iwl_binding_cmd(sc, in, IWL_FW_CTXT_ACTION_REMOVE);
		sc->sc_flags &= ~IWL_FLAG_BINDING_ACTIVE;
	}
rm_mac_ctxt:
	if (generation == sc->sc_generation) {
		iwl_mac_ctxt_cmd(sc, in, IWL_FW_CTXT_ACTION_REMOVE, 0);
		sc->sc_flags &= ~IWL_FLAG_MAC_ACTIVE;
	}
	return (error);
}

static int
iwl_deauth(struct ieee80211vap *vap, struct iwl_softc *sc)
{
	struct iwl_node *in = IWL_NODE(vap->iv_bss);
	int error;

	IWL_LOCK_ASSERT(sc);

	iwl_unprotect_session(sc, in);

	if (sc->sc_flags & IWL_FLAG_STA_ACTIVE) {
		(void)iwl_flush_sta(sc, in);
		error = iwl_rm_sta_cmd(sc, in);
		if (error != 0) {
			device_printf(sc->sc_dev,
			    "could not remove STA (error %d)\n", error);
			return (error);
		}
		in->tid_disable_ampdu = 0xffff;
		sc->sc_flags &= ~IWL_FLAG_STA_ACTIVE;
		sc->sc_rx_ba_sessions = 0;
		sc->sc_ba_start_tidmask = sc->sc_ba_stop_tidmask = 0;
		sc->sc_ba_tx_abort_tidmask = sc->sc_ba_tx_bar_tidmask = 0;
		sc->sc_ba_tx_start_tidmask = sc->sc_ba_tx_stop_tidmask = 0;
		memset(in->in_rx_baid, IWL_RX_REORDER_DATA_INVALID_BAID,
		    sizeof(in->in_rx_baid));
	}

	if (sc->sc_flags & IWL_FLAG_BINDING_ACTIVE) {
		error = iwl_binding_cmd(sc, in, IWL_FW_CTXT_ACTION_REMOVE);
		if (error != 0) {
			device_printf(sc->sc_dev,
			    "could not remove binding (error %d)\n", error);
			return (error);
		}
		sc->sc_flags &= ~IWL_FLAG_BINDING_ACTIVE;
	}

	if (sc->sc_flags & IWL_FLAG_MAC_ACTIVE) {
		error = iwl_mac_ctxt_cmd(sc, in, IWL_FW_CTXT_ACTION_REMOVE, 0);
		if (error != 0) {
			device_printf(sc->sc_dev,
			    "could not remove MAC context (error %d)\n", error);
			return (error);
		}
		sc->sc_flags &= ~IWL_FLAG_MAC_ACTIVE;
	}

	/* Move the PHY context back to a 20 MHz default. */
	if (in->in_phyctxt != NULL) {
		(void)iwl_phy_ctxt_update(sc, in->in_phyctxt,
		    in->in_phyctxt->channel, 1, 1,
		    IEEE80211_HTINFO_2NDCHAN_NONE);
		in->in_phyctxt = NULL;
	}

	return (0);
}

/* Secondary channel offset of the node's (possibly HT40) channel. */
static uint8_t
iwl_node_sco(struct ieee80211_node *ni)
{

	if ((ni->ni_flags & IEEE80211_NODE_HT) == 0)
		return (IEEE80211_HTINFO_2NDCHAN_NONE);
	if (IEEE80211_IS_CHAN_HT40U(ni->ni_chan))
		return (IEEE80211_HTINFO_2NDCHAN_ABOVE);
	if (IEEE80211_IS_CHAN_HT40D(ni->ni_chan))
		return (IEEE80211_HTINFO_2NDCHAN_BELOW);
	return (IEEE80211_HTINFO_2NDCHAN_NONE);
}

/*
 * Retune the PHY context to the node's current channel and width after a
 * channel switch or an HT40/HT20 change while associated, then refresh the
 * station's 40 MHz flag and the LQ table so neither keeps rates the new
 * width does not allow.  The MAC, binding and station stay in place.
 * Port of OpenBSD iwm_phy_ctxt_task().
 */
static int
iwl_update_phy_for_node(struct iwl_softc *sc, struct iwl_node *in)
{
	struct ieee80211_node *ni = &in->in_ni;
	uint8_t chains, sco;
	int error;

	IWL_LOCK_ASSERT(sc);

	if (in->in_phyctxt == NULL || ni->ni_chan == IEEE80211_CHAN_ANYC)
		return (EINVAL);

	sco = iwl_node_sco(ni);
	if (in->in_phyctxt->channel == ni->ni_chan &&
	    in->in_phyctxt->sco == sco)
		return (0);

	/* Same RX chains as iwl_auth() and iwl_run() chose. */
	chains = 1;
	if ((ni->ni_flags & IEEE80211_NODE_HT) && iwl_mimo_enabled(sc))
		chains = 2;
	error = iwl_phy_ctxt_update(sc, in->in_phyctxt, ni->ni_chan,
	    chains, chains, sco);
	if (error != 0)
		return (error);

	IWL_DPRINTF(sc, IWL_DEBUG_STATE, "PHY context now on channel %d, "
	    "sco %d\n", ieee80211_chan2ieee(&sc->sc_ic, ni->ni_chan), sco);

	/* Update STA_FLG_FAT_EN_40MHZ. */
	error = iwl_add_sta_cmd(sc, in, 1);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not update STA (error %d)\n", error);
		return (error);
	}

	iwl_setrates(sc, in);
	return (0);
}

static int
iwl_run(struct ieee80211vap *vap, struct iwl_softc *sc)
{
	struct ieee80211_node *ni = vap->iv_bss;
	struct iwl_node *in = IWL_NODE(ni);
	int error;

	IWL_LOCK_ASSERT(sc);

	if (in->in_phyctxt == NULL)
		return (EINVAL);

	/* Switch to the negotiated channel width and RX chains. */
	if (ni->ni_flags & IEEE80211_NODE_HT) {
		uint8_t chains = iwl_mimo_enabled(sc) ? 2 : 1;

		error = iwl_phy_ctxt_update(sc, in->in_phyctxt, ni->ni_chan,
		    chains, chains, iwl_node_sco(ni));
		if (error != 0)
			return (error);
	}

	/* Update STA again to apply HT and VHT settings. */
	error = iwl_add_sta_cmd(sc, in, 1);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not update STA (error %d)\n", error);
		return (error);
	}

	/* We have now been assigned an associd by the AP. */
	error = iwl_mac_ctxt_cmd(sc, in, IWL_FW_CTXT_ACTION_MODIFY, 1);
	if (error != 0) {
		device_printf(sc->sc_dev, "failed to update MAC\n");
		return (error);
	}

	error = iwl_sf_config(sc, IWL_SF_FULL_ON);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not set sf full on (error %d)\n", error);
		return (error);
	}

	error = iwl_allow_mcast(sc, in);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not allow mcast (error %d)\n", error);
		return (error);
	}

	error = iwl_power_update_device(sc);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not send power command (error %d)\n", error);
		return (error);
	}

	error = iwl_power_mac_update_mode(sc, in);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not update MAC power (error %d)\n", error);
		return (error);
	}

	error = iwl_update_quotas(sc, in, 1);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not update quotas (error %d)\n", error);
		return (error);
	}

	/* Pick an initial rate and program the link quality table. */
	ieee80211_ratectl_node_init(ni);
	ieee80211_ratectl_rate(ni, NULL, 0);
	iwl_setrates(sc, in);

	return (0);
}

static int
iwl_run_stop(struct ieee80211vap *vap, struct iwl_softc *sc)
{
	struct ieee80211_node *ni = vap->iv_bss;
	struct iwl_node *in = IWL_NODE(ni);
	int error, tid;

	IWL_LOCK_ASSERT(sc);

	/* Tear down RX block ack sessions. */
	for (tid = 0; tid < IWL_MAX_TID_COUNT; tid++) {
		if (ni->ni_rx_ampdu[tid].rxa_flags & IEEE80211_AGGR_RUNNING)
			(void)iwl_sta_rx_agg(sc, in, tid, 0, 0, 0, NULL);
	}
	memset(in->in_rx_baid, IWL_RX_REORDER_DATA_INVALID_BAID,
	    sizeof(in->in_rx_baid));
	sc->sc_rx_ba_sessions = 0;
	sc->sc_ba_start_tidmask = sc->sc_ba_stop_tidmask = 0;
	sc->sc_ba_tx_abort_tidmask = sc->sc_ba_tx_bar_tidmask = 0;
	sc->sc_ba_tx_start_tidmask = sc->sc_ba_tx_stop_tidmask = 0;

	/*
	 * Stop putting frames on the aggregation queues.  The queues stay
	 * enabled and in tfd_queue_msk, so iwl_flush_sta() flushes them;
	 * the next ADD_STA update disables aggregation for every TID.
	 */
	in->in_agg_qready = 0;
	in->tid_disable_ampdu = 0xffff;

	error = iwl_sf_config(sc, IWL_SF_INIT_OFF);
	if (error != 0)
		return (error);

	(void)iwl_disable_beacon_filter(sc);

	error = iwl_update_quotas(sc, in, 0);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not update quotas (error %d)\n", error);
		return (error);
	}

	/* Mark station as disassociated. */
	error = iwl_mac_ctxt_cmd(sc, in, IWL_FW_CTXT_ACTION_MODIFY, 0);
	if (error != 0) {
		device_printf(sc->sc_dev, "failed to update MAC\n");
		return (error);
	}

	return (0);
}

static int
iwl_newstate(struct ieee80211vap *vap, enum ieee80211_state nstate, int arg)
{
	struct iwl_vap *ivp = IWL_VAP(vap);
	struct ieee80211com *ic = vap->iv_ic;
	struct iwl_softc *sc = ic->ic_softc;
	enum ieee80211_state ostate = vap->iv_state;
	int error = 0, generation, stale;

	IWL_DPRINTF(sc, IWL_DEBUG_STATE, "%s -> %s\n",
	    ieee80211_state_name[ostate], ieee80211_state_name[nstate]);

	IEEE80211_UNLOCK(ic);
	IWL_LOCK(sc);
	generation = sc->sc_generation;

	if ((sc->sc_flags & IWL_FLAG_HW_INITED) == 0 &&
	    nstate > IEEE80211_S_SCAN) {
		/* Firmware is not running (rfkill, error, ...). */
		IWL_UNLOCK(sc);
		IEEE80211_LOCK(ic);
		return (ENXIO);
	}

	/*
	 * RUN -> CSA only blocks transmission in net80211.  As in Linux
	 * iwlwifi, the MAC, station and quota stay in the firmware across a
	 * channel switch; iwl_set_channel() retunes the PHY context and
	 * CSA -> RUN below only makes sure it did.
	 */
	if ((ostate == IEEE80211_S_RUN || ostate == IEEE80211_S_CSA) &&
	    nstate != IEEE80211_S_RUN && nstate != IEEE80211_S_CSA &&
	    (sc->sc_flags & IWL_FLAG_HW_INITED))
		(void)iwl_run_stop(vap, sc);

	if (ostate >= IEEE80211_S_AUTH && nstate <= IEEE80211_S_INIT) {
		/*
		 * Let net80211 send the disassoc/deauth frame first, the
		 * station must still exist in firmware for that.
		 */
		IWL_UNLOCK(sc);
		IEEE80211_LOCK(ic);
		error = ivp->iv_newstate(vap, nstate, arg);
		IEEE80211_UNLOCK(ic);
		IWL_LOCK(sc);
		if (sc->sc_flags & IWL_FLAG_HW_INITED)
			(void)iwl_deauth(vap, sc);
		IWL_UNLOCK(sc);
		IEEE80211_LOCK(ic);
		return (error);
	}

	if (ostate >= IEEE80211_S_AUTH &&
	    (nstate == IEEE80211_S_SCAN || nstate == IEEE80211_S_AUTH) &&
	    (sc->sc_flags & IWL_FLAG_HW_INITED))
		(void)iwl_deauth(vap, sc);

	switch (nstate) {
	case IEEE80211_S_INIT:
	case IEEE80211_S_SCAN:
		break;

	case IEEE80211_S_AUTH:
		error = iwl_auth(vap, sc);
		if (error != 0) {
			device_printf(sc->sc_dev,
			    "could not move to auth state: %d\n", error);
			(void)iwl_deauth(vap, sc);
			IWL_UNLOCK(sc);
			IEEE80211_LOCK(ic);
			return (error);
		}
		break;

	case IEEE80211_S_ASSOC:
		break;

	case IEEE80211_S_RUN:
		if (ostate == IEEE80211_S_CSA)
			error = (sc->sc_flags & IWL_FLAG_STA_ACTIVE) ?
			    iwl_update_phy_for_node(sc,
			    IWL_NODE(vap->iv_bss)) : ENXIO;
		else
			error = iwl_run(vap, sc);
		if (error != 0) {
			device_printf(sc->sc_dev,
			    "could not move to run state: %d\n", error);
			stale = (generation != sc->sc_generation);
			IWL_UNLOCK(sc);
			IEEE80211_LOCK(ic);
			/*
			 * net80211 already completed the switch, so nothing
			 * moves the vap out of CSA, not even a beacon miss
			 * (iwl_bmiss_task()).  Rejoin, unless a stop or
			 * restart is already taking the vap down.
			 */
			if (ostate == IEEE80211_S_CSA && !stale)
				ieee80211_restart_all(ic);
			return (error);
		}
		break;

	default:
		break;
	}

	/*
	 * Host commands sleep with sc_mtx dropped.  If the device was
	 * stopped or restarted meanwhile, the firmware state built above
	 * is gone, and the vap may have moved while the com lock was
	 * dropped.  Do not complete the transition then, as OpenBSD
	 * iwm_newstate_task() gives up after iwm_stop() ran.
	 */
	stale = (generation != sc->sc_generation);
	IWL_UNLOCK(sc);
	IEEE80211_LOCK(ic);
	if (nstate > IEEE80211_S_SCAN && (stale || vap->iv_state != ostate)) {
		IWL_DPRINTF(sc, IWL_DEBUG_STATE, "%s -> %s aborted\n",
		    ieee80211_state_name[ostate],
		    ieee80211_state_name[nstate]);
		return (ENXIO);
	}
	return (ivp->iv_newstate(vap, nstate, arg));
}

static void
iwl_bmiss_task(void *arg, int npending __unused)
{
	struct iwl_softc *sc = arg;
	struct ieee80211com *ic = &sc->sc_ic;
	struct ieee80211vap *vap;

	if (sc->sc_flags & IWL_FLAG_DETACHING)
		return;
	/*
	 * ieee80211_beacon_miss() without its task, so the state is checked
	 * under the com lock as the handler runs.  In CSA, sta_beacon_miss()
	 * completes the switch, which must still be pending: once an earlier
	 * bmiss completed it, or CSA -> RUN failed, ic_csa_newchan is NULL
	 * and ieee80211_csa_completeswitch() would assert or crash.
	 */
	IEEE80211_LOCK(ic);
	vap = TAILQ_FIRST(&ic->ic_vaps);
	if (vap != NULL && vap->iv_bmiss != NULL &&
	    (ic->ic_flags & IEEE80211_F_SCAN) == 0 &&
	    (vap->iv_state == IEEE80211_S_RUN ||
	    (vap->iv_state == IEEE80211_S_CSA &&
	    (ic->ic_flags & IEEE80211_F_CSAPENDING))))
		vap->iv_bmiss(vap);
	IEEE80211_UNLOCK(ic);
}

/*
 * A-MPDU RX: net80211 does the reordering, the firmware only needs to
 * know about the session so that it sends block acks.
 */
static int
iwl_ampdu_rx_start(struct ieee80211_node *ni, struct ieee80211_rx_ampdu *rap,
    int baparamset, int batimeout, int baseqctl)
{
	struct iwl_softc *sc = ni->ni_ic->ic_softc;
	int tid, error;

	tid = _IEEE80211_MASKSHIFT(baparamset, IEEE80211_BAPS_TID);
	if (tid >= IWL_MAX_TID_COUNT)
		return (EINVAL);

	IWL_LOCK(sc);
	/*
	 * Starts still queued for iwl_ba_task have not reached
	 * sc_rx_ba_sessions yet; count them too.
	 */
	if (sc->sc_rx_ba_sessions + bitcount16(sc->sc_ba_start_tidmask) >=
	    IWL_MAX_RX_BA_SESSIONS ||
	    (sc->sc_flags & IWL_FLAG_STA_ACTIVE) == 0) {
		IWL_UNLOCK(sc);
		return (ENOSPC);
	}
	IWL_UNLOCK(sc);

	error = sc->sc_ampdu_rx_start(ni, rap, baparamset, batimeout,
	    baseqctl);
	if (error != 0)
		return (error);

	/*
	 * Hand the start to iwl_ba_task only now that net80211 has set the
	 * session up, so that the task's rollback on a firmware refusal
	 * cannot be overwritten by net80211 marking it running afterwards.
	 */
	IWL_LOCK(sc);
	if (sc->sc_flags & IWL_FLAG_STA_ACTIVE) {
		sc->sc_ba_ssn[tid] = _IEEE80211_MASKSHIFT(baseqctl,
		    IEEE80211_BASEQ_START);
		sc->sc_ba_winsize[tid] = _IEEE80211_MASKSHIFT(baparamset,
		    IEEE80211_BAPS_BUFSIZ);
		if (sc->sc_ba_winsize[tid] == 0 ||
		    sc->sc_ba_winsize[tid] > IEEE80211_AGGR_BAWMAX)
			sc->sc_ba_winsize[tid] = IEEE80211_AGGR_BAWMAX;
		sc->sc_ba_start_tidmask |= (1 << tid);
		sc->sc_ba_stop_tidmask &= ~(1 << tid);
		taskqueue_enqueue(sc->sc_tq, &sc->sc_ba_task);
	}
	IWL_UNLOCK(sc);

	return (0);
}

/*
 * net80211 also calls the BA stop hooks when it frees an HT node, with
 * the node table lock held or, from iwl_txq_advance(), with sc_mtx held.
 * Only the BSS node has firmware BA state; a freed node is never it, so
 * leave sc_mtx alone for any other node.
 */
static void
iwl_ampdu_rx_stop(struct ieee80211_node *ni, struct ieee80211_rx_ampdu *rap)
{
	struct iwl_softc *sc = ni->ni_ic->ic_softc;
	int tid = rap - &ni->ni_rx_ampdu[0];
	int locked;

	if (tid >= 0 && tid < IWL_MAX_TID_COUNT &&
	    ni == ni->ni_vap->iv_bss) {
		locked = mtx_owned(&sc->sc_mtx);
		if (!locked)
			IWL_LOCK(sc);
		if (sc->sc_flags & IWL_FLAG_STA_ACTIVE) {
			sc->sc_ba_stop_tidmask |= (1 << tid);
			sc->sc_ba_start_tidmask &= ~(1 << tid);
			taskqueue_enqueue(sc->sc_tq, &sc->sc_ba_task);
		}
		if (!locked)
			IWL_UNLOCK(sc);
	}
	sc->sc_ampdu_rx_stop(ni, rap);
}

/*
 * A-MPDU TX: net80211 negotiates the session with ADDBA itself; the
 * firmware part is done by iwl_ba_task.  These hooks run in the TX and
 * RX paths and must not sleep, so they only queue the work.  Port of
 * FreeBSD iwn_addba_request(), iwn_addba_response(), iwn_ampdu_tx_start()
 * and iwn_ampdu_tx_stop().
 */
static int
iwl_addba_request(struct ieee80211_node *ni, struct ieee80211_tx_ampdu *tap,
    int dialogtoken, int baparamset, int batimeout)
{
	struct iwl_softc *sc = ni->ni_ic->ic_softc;
	int active;

	/* Only TIDs 0-7 have an aggregation queue. */
	if (tap->txa_tid >= IWL_MAX_TID_COUNT)
		return (0);
	IWL_LOCK(sc);
	active = (sc->sc_flags & IWL_FLAG_STA_ACTIVE) != 0;
	IWL_UNLOCK(sc);
	if (!active)
		return (0);

	return (sc->sc_addba_request(ni, tap, dialogtoken, baparamset,
	    batimeout));
}

static int
iwl_addba_response(struct ieee80211_node *ni, struct ieee80211_tx_ampdu *tap,
    int code, int baparamset, int batimeout)
{
	struct iwl_softc *sc = ni->ni_ic->ic_softc;
	int tid = tap->txa_tid;
	int ret;

	ret = sc->sc_addba_response(ni, tap, code, baparamset, batimeout);

	/*
	 * Queue the firmware setup only once net80211 has marked the
	 * session running, as iwl_ampdu_rx_start() does.  Until the task
	 * is done, iwl_tx() sends the TID's frames on the AC queue.
	 */
	if (code != IEEE80211_STATUS_SUCCESS ||
	    (tap->txa_flags & IEEE80211_AGGR_RUNNING) == 0 ||
	    tid >= IWL_MAX_TID_COUNT)
		return (ret);
	/*
	 * The aggregation queue and the LQ table use a fixed 64-frame
	 * window, so a smaller peer window would be overrun.  net80211
	 * and the peer already run the session, so stop it with a DELBA
	 * (iwl_ba_task, since that enters the TX path) rather than leave
	 * the peer reordering frames that never get a BAR.  The task also
	 * marks the TID NAK'd, or the next QoS frame would send a new
	 * ADDBA and loop.  OpenBSD iwm_ampdu_tx_start() refuses such a
	 * window.
	 */
	IWL_LOCK(sc);
	if (sc->sc_flags & IWL_FLAG_STA_ACTIVE) {
		if (tap->txa_wnd < IWL_FRAME_LIMIT)
			sc->sc_ba_tx_abort_tidmask |= (1 << tid);
		else
			sc->sc_ba_tx_start_tidmask |= (1 << tid);
		taskqueue_enqueue(sc->sc_tq, &sc->sc_ba_task);
	}
	IWL_UNLOCK(sc);

	return (ret);
}

static void
iwl_addba_stop(struct ieee80211_node *ni, struct ieee80211_tx_ampdu *tap)
{
	struct iwl_softc *sc = ni->ni_ic->ic_softc;
	int tid = tap->txa_tid;
	int locked;

	/* See iwl_ampdu_rx_stop() for the node and lock checks. */
	if (tid < IWL_MAX_TID_COUNT && ni == ni->ni_vap->iv_bss) {
		locked = mtx_owned(&sc->sc_mtx);
		if (!locked)
			IWL_LOCK(sc);
		IWL_NODE(ni)->in_agg_qready &= ~(1 << tid);
		sc->sc_ba_tx_bar_tidmask &= ~(1 << tid);
		if (sc->sc_flags & IWL_FLAG_STA_ACTIVE) {
			sc->sc_ba_tx_stop_tidmask |= (1 << tid);
			sc->sc_ba_tx_start_tidmask &= ~(1 << tid);
			taskqueue_enqueue(sc->sc_tq, &sc->sc_ba_task);
		}
		if (!locked)
			IWL_UNLOCK(sc);
	}
	sc->sc_addba_stop(ni, tap);
}

static void
iwl_bar_response(struct ieee80211_node *ni, struct ieee80211_tx_ampdu *tap,
    int status)
{
	struct iwl_softc *sc = ni->ni_ic->ic_softc;
	int locked;

	sc->sc_bar_response(ni, tap, status);
	if (status == 0 || tap->txa_tid >= IWL_MAX_TID_COUNT)
		return;

	/*
	 * The BAR was not acked, so the peer's window may be out of step
	 * with the firmware's: stop the session.  ieee80211_ampdu_stop()
	 * re-enters the driver, and bar_tx_complete() calls us from
	 * iwl_txq_advance() with sc_mtx held, so iwl_ba_task does it.
	 */
	locked = mtx_owned(&sc->sc_mtx);
	if (!locked)
		IWL_LOCK(sc);
	sc->sc_ba_tx_abort_tidmask |= (1 << tap->txa_tid);
	taskqueue_enqueue(sc->sc_tq, &sc->sc_ba_task);
	if (!locked)
		IWL_UNLOCK(sc);
}

static void
iwl_ba_task(void *arg, int npending __unused)
{
	struct iwl_softc *sc = arg;
	struct ieee80211com *ic = &sc->sc_ic;
	struct ieee80211vap *vap;
	struct ieee80211_node *ni;
	struct iwl_node *in;
	struct ieee80211_tx_ampdu *tap;
	uint16_t args[3], failmask, abortmask, barmask, ssn;
	uint16_t barssn[IWL_MAX_TID_COUNT];
	uint8_t baid;
	int tid, qid, error, generation;

	IWL_LOCK(sc);
	vap = TAILQ_FIRST(&ic->ic_vaps);
	if (vap == NULL || vap->iv_bss == NULL ||
	    (sc->sc_flags & IWL_FLAG_DETACHING) ||
	    (sc->sc_flags & IWL_FLAG_STA_ACTIVE) == 0) {
		sc->sc_ba_start_tidmask = sc->sc_ba_stop_tidmask = 0;
		sc->sc_ba_tx_abort_tidmask = sc->sc_ba_tx_bar_tidmask = 0;
		sc->sc_ba_tx_start_tidmask = sc->sc_ba_tx_stop_tidmask = 0;
		IWL_UNLOCK(sc);
		return;
	}
	/*
	 * The firmware commands below drop sc_mtx, and a roam can replace
	 * and free the BSS node meanwhile: hold a reference, and give up
	 * once the node is no longer the BSS node.
	 */
	ni = ieee80211_ref_node(vap->iv_bss);
	in = IWL_NODE(ni);
	failmask = 0;
	for (tid = 0; tid < IWL_MAX_TID_COUNT; tid++) {
		if (ni != vap->iv_bss)
			goto gone;
		if (sc->sc_ba_stop_tidmask & (1 << tid)) {
			sc->sc_ba_stop_tidmask &= ~(1 << tid);
			(void)iwl_sta_rx_agg(sc, in, tid, 0, 0, 0, NULL);
			in->in_rx_baid[tid] = IWL_RX_REORDER_DATA_INVALID_BAID;
		}
		if (sc->sc_ba_start_tidmask & (1 << tid)) {
			sc->sc_ba_start_tidmask &= ~(1 << tid);
			error = iwl_sta_rx_agg(sc, in, tid, sc->sc_ba_ssn[tid],
			    sc->sc_ba_winsize[tid], 1, &baid);
			if (error == 0) {
				in->in_rx_baid[tid] = baid;
			} else {
				device_printf(sc->sc_dev, "could not start "
				    "RX BA session for TID %d (error %d)\n",
				    tid, error);
				failmask |= (1 << tid);
			}
		}
	}

	/*
	 * TX BA sessions.  sc_mtx is dropped while the firmware sets up
	 * the aggregation queue.  Marking that queue full meanwhile keeps
	 * iwl_start() from sending, and so from numbering, frames of the
	 * TID's AC, so the SSN read here stays the TID's next sequence
	 * number.  Port of the TX half of OpenBSD iwm_ba_task().
	 */
	abortmask = 0;
	for (tid = 0; tid < IWL_MAX_TID_COUNT; tid++) {
		if (ni != vap->iv_bss)
			goto gone;
		if (sc->sc_ba_tx_stop_tidmask & (1 << tid)) {
			sc->sc_ba_tx_stop_tidmask &= ~(1 << tid);
			in->in_agg_qready &= ~(1 << tid);
			(void)iwl_sta_tx_agg(sc, in, tid, 0, 0);
		}
		if ((sc->sc_ba_tx_start_tidmask & (1 << tid)) == 0)
			continue;
		sc->sc_ba_tx_start_tidmask &= ~(1 << tid);
		qid = IWL_FIRST_AGG_TX_QUEUE + tid;
		generation = sc->sc_generation;
		sc->qfullmsk |= (1 << qid);
		ssn = ieee80211_tx_seqno_fetch(&in->in_ni, tid);
		error = iwl_sta_tx_agg(sc, in, tid, ssn, 1);
		sc->qfullmsk &= ~(1 << qid);
		if (ni != vap->iv_bss)
			goto gone;
		if (generation != sc->sc_generation ||
		    (sc->sc_flags & IWL_FLAG_STA_ACTIVE) == 0)
			break;	/* The firmware state is gone. */
		if (error == 0 &&
		    (ieee80211_tx_seqno_fetch(&in->in_ni, tid) != ssn ||
		    sc->txq[qid].cur != IWL_AGG_SSN_TO_TXQ_IDX(ssn)))
			error = EAGAIN;
		if (error == 0) {
			in->in_agg_ssn[tid] = ssn;
			in->in_agg_qready |= (1 << tid);
		} else {
			device_printf(sc->sc_dev, "could not start TX BA "
			    "session for TID %d (error %d)\n", tid, error);
			abortmask |= (1 << tid);
		}
		iwl_start(sc);
	}

	if (ni != vap->iv_bss)
		goto gone;
	abortmask |= sc->sc_ba_tx_abort_tidmask;
	sc->sc_ba_tx_abort_tidmask = 0;
	barmask = sc->sc_ba_tx_bar_tidmask & ~abortmask;
	sc->sc_ba_tx_bar_tidmask = 0;
	memcpy(barssn, sc->sc_ba_tx_bar_ssn, sizeof(barssn));
	if (failmask == 0 && abortmask == 0 && barmask == 0) {
		IWL_UNLOCK(sc);
		ieee80211_free_node(ni);
		return;
	}

	/*
	 * net80211 has already accepted the ADDBA, so the peer would send
	 * A-MPDUs that the firmware never block-acks.  Tear the session
	 * down in net80211 and tell the peer with a DELBA.  ic_send_action
	 * enters the TX path, so neither sc_mtx nor the com lock may be
	 * held; the node reference keeps the BSS node alive meanwhile.
	 * TX sessions that the firmware could not start or that iwl_tx()
	 * gave up on are stopped the same way;
	 * ieee80211_ampdu_stop() sends the DELBA itself.  BARs that
	 * iwl_rx_tx_cmd() asked for go out here too, as ieee80211_send_bar()
	 * enters the TX path; it does nothing once the session has stopped.
	 */
	IWL_UNLOCK(sc);
	for (tid = 0; tid < IWL_MAX_TID_COUNT; tid++) {
		if (abortmask & (1 << tid)) {
			tap = &ni->ni_tx_ampdu[tid];
			ieee80211_ampdu_stop(ni, tap,
			    IEEE80211_REASON_UNSPECIFIED);
			/*
			 * The stop clears RUNNING and txa_attempts but not
			 * NAK, so net80211 would send a new ADDBA and the
			 * peer answer with the same window.  Refuse that
			 * window for good, as for a failed ADDBA;
			 * ampdu_tx_stop() clears NAK on node cleanup.
			 */
			if (tap->txa_wnd < IWL_FRAME_LIMIT)
				tap->txa_flags |= IEEE80211_AGGR_NAK;
		}
		if (barmask & (1 << tid))
			(void)ieee80211_send_bar(ni, &ni->ni_tx_ampdu[tid],
			    barssn[tid]);
		if ((failmask & (1 << tid)) == 0)
			continue;
		ieee80211_ampdu_rx_stop_ext(ni, tid);
		args[0] = tid;
		args[1] = 0;	/* recipient */
		args[2] = IEEE80211_REASON_UNSPECIFIED;
		(void)ic->ic_send_action(ni, IEEE80211_ACTION_CAT_BA,
		    IEEE80211_ACTION_BA_DELBA, args);
	}
	ieee80211_free_node(ni);
	return;

gone:
	/* The work was for the old node; newstate resets the firmware. */
	sc->sc_ba_start_tidmask = sc->sc_ba_stop_tidmask = 0;
	sc->sc_ba_tx_abort_tidmask = sc->sc_ba_tx_bar_tidmask = 0;
	sc->sc_ba_tx_start_tidmask = sc->sc_ba_tx_stop_tidmask = 0;
	IWL_UNLOCK(sc);
	ieee80211_free_node(ni);
}

/*
 * Scanning: the firmware scans on its own and reports results as
 * received beacons and probe responses.
 */

static void
iwl_scan_start(struct ieee80211com *ic)
{
	struct ieee80211vap *vap = TAILQ_FIRST(&ic->ic_vaps);
	struct iwl_softc *sc = ic->ic_softc;
	int error;

	IWL_LOCK(sc);
	if ((sc->sc_flags & IWL_FLAG_HW_INITED) == 0) {
		IWL_UNLOCK(sc);
		ieee80211_cancel_scan(vap);
		return;
	}
	if (sc->sc_flags & IWL_FLAG_SCANNING) {
		/* This should not be possible */
		device_printf(sc->sc_dev, "previous scan not completed\n");
		IWL_UNLOCK(sc);
		return;
	}
	/* While associated, the scan must keep coming back to the BSS. */
	error = iwl_umac_scan(sc,
	    vap != NULL && vap->iv_state == IEEE80211_S_RUN);
	if (error != 0) {
		device_printf(sc->sc_dev, "could not initiate scan "
		    "(error %d)\n", error);
		IWL_UNLOCK(sc);
		ieee80211_cancel_scan(vap);
		return;
	}
	sc->sc_flags |= IWL_FLAG_SCANNING;
	IWL_UNLOCK(sc);
}

static void
iwl_scan_end(struct ieee80211com *ic)
{
	struct iwl_softc *sc = ic->ic_softc;
	int ntries;

	IWL_LOCK(sc);
	if ((sc->sc_flags & IWL_FLAG_SCANNING) &&
	    (sc->sc_flags & IWL_FLAG_HW_INITED)) {
		/*
		 * net80211 decided to end the scan early (e.g. the
		 * user aborted it); stop the firmware scan too.
		 */
		if (iwl_umac_scan_abort(sc) == 0) {
			for (ntries = 0; ntries < 10 &&
			    (sc->sc_flags & IWL_FLAG_SCANNING); ntries++)
				msleep(&sc->sc_flags, &sc->sc_mtx, 0,
				    "iwlscan", hz / 10);
		}
		sc->sc_flags &= ~IWL_FLAG_SCANNING;
	}
	IWL_UNLOCK(sc);

	/*
	 * Make sure we don't race, if sc_es_task is still enqueued here.
	 * This is to make sure that if we get SCAN_COMPLETE_UMAC
	 * notification after we cancelled the scan, we don't call
	 * ieee80211_scan_done() twice.
	 */
	taskqueue_cancel(ic->ic_tq, &sc->sc_es_task, NULL);
}

static void
iwl_endscan_task(void *arg, int pending __unused)
{
	struct iwl_softc *sc = arg;
	struct ieee80211com *ic = &sc->sc_ic;
	struct ieee80211vap *vap = TAILQ_FIRST(&ic->ic_vaps);

	if (vap != NULL)
		ieee80211_scan_done(vap);
}

/*
 * Follow a change of the BSS channel or of its width while associated.
 * net80211 calls this from ic_chan_task, ic_chw_task or
 * ieee80211_sync_curchan(), always without the com lock held, so host
 * commands may sleep here.  Scans are offloaded to the firmware, so
 * there is nothing to do in the other states.
 */
static void
iwl_bss_chan_update(struct ieee80211com *ic)
{
	struct iwl_softc *sc = ic->ic_softc;
	struct ieee80211vap *vap;
	struct iwl_node *in;
	int error;

	IWL_LOCK(sc);
	vap = TAILQ_FIRST(&ic->ic_vaps);
	if (vap == NULL || vap->iv_bss == NULL ||
	    (vap->iv_state != IEEE80211_S_RUN &&
	    vap->iv_state != IEEE80211_S_CSA) ||
	    (sc->sc_flags & (IWL_FLAG_STOPPED | IWL_FLAG_DETACHING)) ||
	    (sc->sc_flags & IWL_FLAG_STA_ACTIVE) == 0) {
		IWL_UNLOCK(sc);
		return;
	}
	in = IWL_NODE(vap->iv_bss);
	/* A new BSS node (roaming) has no PHY context until AUTH. */
	if (in->in_phyctxt != NULL) {
		error = iwl_update_phy_for_node(sc, in);
		if (error != 0)
			device_printf(sc->sc_dev,
			    "could not retune to new channel (error %d)\n",
			    error);
	}
	IWL_UNLOCK(sc);
}

static void
iwl_set_channel(struct ieee80211com *ic)
{

	iwl_bss_chan_update(ic);
}

/*
 * Modelled on FreeBSD rtwn_update_chw() (dev/rtwn/if_rtwn.c); the OpenBSD
 * equivalent is the ic_updatechan hook iwm_updatechan() (if_iwm.c r1.419).
 */
static void
iwl_update_chw(struct ieee80211com *ic)
{

	iwl_bss_chan_update(ic);
}

static void
iwl_scan_curchan(struct ieee80211_scan_state *ss, unsigned long maxdwell)
{
}

static void
iwl_scan_mindwell(struct ieee80211_scan_state *ss)
{
}

static void
iwl_update_mcast(struct ieee80211com *ic)
{
	/* All multicast frames are passed up (see iwl_allow_mcast()). */
}

/*
 * Transmit path.
 */

#define	TB0_SIZE	16

/* Pick a TX queue: data by WME access category, others on VO. */
static int
iwl_tx_ac(struct mbuf *m)
{
	const struct ieee80211_frame *wh;

	wh = mtod(m, const struct ieee80211_frame *);
	if ((wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK) == IEEE80211_FC0_TYPE_DATA)
		return (M_WME_GETAC(m));
	return (WME_AC_VO);
}

/*
 * The TX ring iwl_tx() puts a frame on.  Once the firmware has a TID's
 * aggregation queue, every frame that takes its sequence number from
 * that TID's counter (unicast QoS data that is not QoS Null, SNS2 in
 * ieee80211_output_seqno_assign()) goes there, whether net80211 marked
 * it M_AMPDU_MPDU or not.  A frame encapsulated before the session ran
 * carries no mark; on the AC queue it would use up the number the
 * aggregation ring expects next.  OpenBSD iwm_tx(), Linux
 * iwl_mvm_tx_mpdu().
 */
static int
iwl_tx_qid(struct iwl_node *in, struct mbuf *m)
{
	const struct ieee80211_frame *wh;
	int tid;

	wh = mtod(m, const struct ieee80211_frame *);
	if (IEEE80211_QOS_HAS_SEQ(wh) && !IEEE80211_IS_QOS_NULL(wh) &&
	    !IEEE80211_IS_MULTICAST(wh->i_addr1)) {
		tid = ieee80211_gettid(wh);
		if (tid < IWL_MAX_TID_COUNT &&
		    (in->in_agg_qready & (1 << tid)) != 0)
			return (IWL_FIRST_AGG_TX_QUEUE + tid);
	}
	return (IWL_DQA_MIN_MGMT_QUEUE + iwl_tx_ac(m));
}

static int
iwl_tx(struct iwl_softc *sc, struct mbuf *m, struct ieee80211_node *ni)
{
	struct ieee80211com *ic = &sc->sc_ic;
	struct ieee80211vap *vap = ni->ni_vap;
	const struct ieee80211_txparam *tp = ni->ni_txparms;
	struct iwl_node *in = IWL_NODE(ni);
	struct iwl_tx_ring *ring;
	struct iwl_tx_data *data;
	struct iwl_tfd *desc;
	struct iwl_device_cmd *cmd;
	struct iwl_tx_cmd *tx;
	struct ieee80211_frame *wh;
	struct ieee80211_key *k = NULL;
	struct ieee80211_node_txrate txr;
	struct mbuf *m1;
	bus_dma_segment_t *seg, segs[IWL_MAX_SCATTER];
	ieee80211_seq seq;
	uint32_t flags, rate_flags;
	u_int hdrlen;
	uint8_t type, subtype, rate, tid;
	int i, totlen, error, pad, nsegs, qid, use_lq, agg;

	IWL_LOCK_ASSERT(sc);

	wh = mtod(m, struct ieee80211_frame *);
	hdrlen = ieee80211_anyhdrsize(wh);
	type = wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK;
	subtype = wh->i_fc[0] & IEEE80211_FC0_SUBTYPE_MASK;

	/*
	 * The firmware keeps per-TID state, so QoS data carries its real
	 * TID.  Only QoS data has a QoS control field to read it from.
	 * Linux iwl_mvm_set_tx_cmd, OpenBSD iwm_tx.
	 */
	if (type == IEEE80211_FC0_TYPE_DATA) {
		if (IEEE80211_QOS_HAS_SEQ(wh))
			tid = ieee80211_gettid(wh);
		else
			tid = IWL_TID_NON_QOS;
	} else
		tid = IWL_MAX_TID_COUNT;

	/*
	 * Until the firmware has set up a TID's aggregation queue
	 * (net80211 marks the session running before that), the TID's
	 * frames go to the AC queue as normal frames.
	 */
	qid = iwl_tx_qid(in, m);
	agg = qid >= IWL_FIRST_AGG_TX_QUEUE;
	ring = &sc->txq[qid];
	desc = &ring->desc[ring->cur];
	data = &ring->data[ring->cur];

	/*
	 * Choose a TX rate.  txr stays UNDEFINED unless rate control
	 * picked the rate and gets the TX status back.
	 */
	memset(&txr, 0, sizeof(txr));
	use_lq = 0;
	if (type != IEEE80211_FC0_TYPE_DATA || (m->m_flags & M_EAPOL) != 0)
		rate = tp->mgmtrate;
	else if (IEEE80211_IS_MULTICAST(wh->i_addr1))
		rate = tp->mcastrate;
	else if (tp->ucastrate != IEEE80211_FIXED_RATE_NONE &&
	    (tp->ucastrate & IEEE80211_RATE_MCS) == 0)
		rate = tp->ucastrate;
	else {
		/*
		 * Use the firmware's link quality table.  iwl_setrates()
		 * built it from the fixed MCS or from rate control.
		 */
		use_lq = (sc->sc_flags & IWL_FLAG_STA_ACTIVE) &&
		    vap->iv_state == IEEE80211_S_RUN;
		if (!use_lq)
			rate = tp->mgmtrate;
		else if (iwl_fixed_mcs(ni) >= 0)
			rate = tp->ucastrate;
		else {
			ieee80211_node_get_txrate(ni, &txr);
			switch (txr.type) {
			case IEEE80211_NODE_TXRATE_LEGACY:
			case IEEE80211_NODE_TXRATE_HT:
				rate = txr.dot11rate;
				break;
			default:
				/* No dot11 rate to show in radiotap. */
				rate = 0;
				break;
			}
		}
	}

	/*
	 * net80211 leaves sequence numbering to us (SEQNO_OFFLOAD).  On an
	 * aggregation queue the scheduler expects the low bits of the
	 * sequence number to be the ring index.  The number is only read
	 * here; it is written into the TX command and consumed once the
	 * frame is on the ring, so a dropped frame leaves no hole.
	 */
	seq = 0;
	if (agg) {
		seq = ieee80211_tx_seqno_fetch(ni, tid);
		if (IWL_AGG_SSN_TO_TXQ_IDX(seq) != ring->cur) {
			/*
			 * The ring and net80211 disagree, so the firmware's
			 * BA window would be wrong.  Send this TID's frames
			 * on the AC queue again and stop the session.
			 */
			device_printf(sc->sc_dev, "TID %d: seqno %d does not "
			    "match index %d of TX queue %d; stopping TX BA "
			    "session\n", tid, seq, ring->cur, qid);
			in->in_agg_qready &= ~(1 << tid);
			sc->sc_ba_tx_abort_tidmask |= 1 << tid;
			taskqueue_enqueue(sc->sc_tq, &sc->sc_ba_task);
			m_freem(m);
			return (EIO);
		}
	} else
		ieee80211_output_seqno_assign(ni, -1, m);

	/* Encrypt the frame if need be. */
	if (wh->i_fc[1] & IEEE80211_FC1_PROTECTED) {
		/* Retrieve key for TX && do software encryption. */
		k = ieee80211_crypto_encap(ni, m);
		if (k == NULL) {
			m_freem(m);
			return (ENOBUFS);
		}
		/* 802.11 header may have moved. */
		wh = mtod(m, struct ieee80211_frame *);
	}

	if (ieee80211_radiotap_active_vap(vap)) {
		struct iwl_tx_radiotap_header *tap = &sc->sc_txtap;

		tap->wt_flags = 0;
		tap->wt_chan_freq = htole16(ni->ni_chan->ic_freq);
		tap->wt_chan_flags = htole16(ni->ni_chan->ic_flags);
		tap->wt_rate = rate;
		if (k != NULL)
			tap->wt_flags |= IEEE80211_RADIOTAP_F_WEP;
		ieee80211_radiotap_tx(vap, m);
	}

	totlen = m->m_pkthdr.len;

	cmd = &ring->cmd[ring->cur];
	memset(cmd, 0, sizeof(cmd->hdr) + sizeof(*tx));
	cmd->hdr.code = IWL_TX_CMD;
	cmd->hdr.flags = 0;
	cmd->hdr.qid = ring->qid;
	cmd->hdr.idx = ring->cur;

	tx = (void *)cmd->data;

	tx->rts_retry_limit = IWL_RTS_DFAULT_RETRY_LIMIT;
	if (type == IEEE80211_FC0_TYPE_MGT)
		tx->data_retry_limit = IWL_MGMT_DFAULT_RETRY_LIMIT;
	else
		tx->data_retry_limit = IWL_DEFAULT_TX_RETRY;

	flags = 0;
	if (!IEEE80211_IS_MULTICAST(wh->i_addr1))
		flags |= IWL_TX_CMD_FLG_ACK;

	if (type == IEEE80211_FC0_TYPE_DATA &&
	    !IEEE80211_IS_MULTICAST(wh->i_addr1) &&
	    (totlen + IEEE80211_CRC_LEN > vap->iv_rtsthreshold ||
	    (ic->ic_flags & IEEE80211_F_USEPROT)))
		flags |= IWL_TX_CMD_FLG_PROT_REQUIRE;

	tx->sta_id = IWL_STATION_ID;

	if (type == IEEE80211_FC0_TYPE_MGT) {
		if (subtype == IEEE80211_FC0_SUBTYPE_ASSOC_REQ ||
		    subtype == IEEE80211_FC0_SUBTYPE_REASSOC_REQ)
			tx->pm_frame_timeout = htole16(IWL_PM_FRAME_ASSOC);
		else if (subtype == IEEE80211_FC0_SUBTYPE_ACTION)
			tx->pm_frame_timeout = htole16(IWL_PM_FRAME_NONE);
		else
			tx->pm_frame_timeout = htole16(IWL_PM_FRAME_MGMT);
	} else
		tx->pm_frame_timeout = htole16(IWL_PM_FRAME_NONE);

	if (type == IEEE80211_FC0_TYPE_CTL &&
	    subtype == IEEE80211_FC0_SUBTYPE_BAR) {
		const struct ieee80211_frame_bar *bar = (const void *)wh;

		/* A BAR is sent for the TID named in its control field. */
		tid = (le16toh(bar->i_ctl) & IEEE80211_BAR_TID) >>
		    IEEE80211_BAR_TID_S;
		flags |= IWL_TX_CMD_FLG_ACK | IWL_TX_CMD_FLG_BAR;
		tx->data_retry_limit = IWL_BAR_DFAULT_RETRY_LIMIT;
	}

	if (hdrlen & 3) {
		/* First segment length must be a multiple of 4. */
		flags |= IWL_TX_CMD_FLG_MH_PAD;
		tx->offload_assist |= htole16(IWL_TX_CMD_OFFLD_PAD);
		pad = 4 - (hdrlen & 3);
	} else
		pad = 0;

	if (use_lq) {
		/* Start at the first entry of the LQ table. */
		tx->initial_rate_index = 0;
		flags |= IWL_TX_CMD_FLG_STA_RATE;
		tx->rate_n_flags = 0;
	} else {
		int ridx;

		/* Fixed legacy rate. */
		for (ridx = 0; ridx < 12; ridx++) {
			static const uint8_t r[] = { 2, 4, 11, 22, 12, 18, 24,
			    36, 48, 72, 96, 108 };
			if ((rate & IEEE80211_RATE_MCS) == 0 &&
			    r[ridx] == (rate & IEEE80211_RATE_VAL))
				break;
		}
		/* An MCS mgmtrate has no match here; never CCK on 5 GHz. */
		if (ridx == 12 ||
		    (ridx < 4 && IEEE80211_IS_CHAN_5GHZ(ni->ni_chan)))
			ridx = IEEE80211_IS_CHAN_5GHZ(ni->ni_chan) ? 4 : 0;
		{
			static const uint8_t plcp[] = {
				IWL_RATE_1M_PLCP, IWL_RATE_2M_PLCP,
				IWL_RATE_5M_PLCP, IWL_RATE_11M_PLCP,
				IWL_RATE_6M_PLCP, IWL_RATE_9M_PLCP,
				IWL_RATE_12M_PLCP, IWL_RATE_18M_PLCP,
				IWL_RATE_24M_PLCP, IWL_RATE_36M_PLCP,
				IWL_RATE_48M_PLCP, IWL_RATE_54M_PLCP,
			};
			rate_flags = iwl_valid_siso_ant_rate_mask(sc);
			if (ridx < 4)
				rate_flags |= IWL_RATE_MCS_CCK_MSK;
			tx->rate_n_flags = htole32(rate_flags | plcp[ridx]);
		}
	}

	tx->len = htole16(totlen);
	tx->tid_tspec = tid;
	tx->life_time = htole32(IWL_TX_CMD_LIFE_TIME_INFINITE);

	/* Set physical address of "scratch area". */
	tx->dram_lsb_ptr = htole32(data->cmd_paddr +
	    sizeof(struct iwl_cmd_header) +
	    offsetof(struct iwl_tx_cmd, scratch));
	tx->dram_msb_ptr = iwl_get_dma_hi_addr(data->cmd_paddr);

	/* Copy 802.11 header in TX command. */
	memcpy((uint8_t *)tx + sizeof(*tx), wh, hdrlen);

	/*
	 * Control frames have no sequence control field, so SEQ_CTL stays
	 * clear for them.  QoS data, on any queue, carries net80211's
	 * per-TID sequence number, which a TX BA session's window is based
	 * on, so the firmware must not override it (OpenBSD iwm_tx() sets
	 * SEQ_CTL only for non-QoS frames, Linux iwl_mvm_set_tx_cmd()
	 * clears it for QoS data).
	 */
	flags |= IWL_TX_CMD_FLG_BT_DIS;
	if (type != IEEE80211_FC0_TYPE_CTL && !IEEE80211_QOS_HAS_SEQ(wh))
		flags |= IWL_TX_CMD_FLG_SEQ_CTL;

	tx->sec_ctl = 0;
	tx->tx_flags |= htole32(flags);

	/* Trim 802.11 header. */
	m_adj(m, hdrlen);
	error = bus_dmamap_load_mbuf_sg(ring->data_dmat, data->map, m,
	    segs, &nsegs, BUS_DMA_NOWAIT);
	if (error != 0) {
		if (error != EFBIG) {
			if (ppsratecheck(&sc->sc_txmap_lasterr,
			    &sc->sc_txmap_errpps, 1))
				device_printf(sc->sc_dev,
				    "can't map mbuf (error %d)\n", error);
			m_freem(m);
			return (error);
		}
		/* Too many DMA segments, linearize mbuf. */
		m1 = m_collapse(m, M_NOWAIT, IWL_MAX_SCATTER - 2);
		if (m1 == NULL) {
			if (ppsratecheck(&sc->sc_txmap_lasterr,
			    &sc->sc_txmap_errpps, 1))
				device_printf(sc->sc_dev,
				    "%s: could not defrag mbuf\n", __func__);
			m_freem(m);
			return (ENOBUFS);
		}
		m = m1;

		error = bus_dmamap_load_mbuf_sg(ring->data_dmat, data->map, m,
		    segs, &nsegs, BUS_DMA_NOWAIT);
		if (error != 0) {
			if (ppsratecheck(&sc->sc_txmap_lasterr,
			    &sc->sc_txmap_errpps, 1))
				device_printf(sc->sc_dev,
				    "can't map mbuf (error %d)\n", error);
			m_freem(m);
			return (error);
		}
	}

	/*
	 * Nothing below can fail.  Put the sequence number into the
	 * header copy in the TX command; the mbuf no longer holds the
	 * header.  Doing this after software CCMP is fine because its AAD
	 * masks the sequence number.
	 */
	if (agg)
		le16enc(((struct ieee80211_frame *)((uint8_t *)tx +
		    sizeof(*tx)))->i_seq, seq << IEEE80211_SEQ_SEQ_SHIFT);

	data->m = m;
	data->ni = ni;
	data->totlen = totlen;
	/* Counted as failed unless its TX response says otherwise. */
	data->status = 1;
	data->txrate = txr;
	data->tid = tid;

	/* Fill TX descriptor. */
	memset(desc, 0, sizeof(*desc));
	desc->num_tbs = 2 + nsegs;

	desc->tbs[0].lo = htole32(data->cmd_paddr);
	desc->tbs[0].hi_n_len = htole16(iwl_get_dma_hi_addr(data->cmd_paddr) |
	    (TB0_SIZE << 4));
	desc->tbs[1].lo = htole32(data->cmd_paddr + TB0_SIZE);
	desc->tbs[1].hi_n_len = htole16(iwl_get_dma_hi_addr(data->cmd_paddr) |
	    ((sizeof(struct iwl_cmd_header) + sizeof(*tx) +
	    hdrlen + pad - TB0_SIZE) << 4));

	/* Other DMA segments are for data payload. */
	for (i = 0; i < nsegs; i++) {
		seg = &segs[i];
		desc->tbs[i + 2].lo = htole32(seg->ds_addr);
		desc->tbs[i + 2].hi_n_len =
		    htole16(iwl_get_dma_hi_addr(seg->ds_addr) |
		    (seg->ds_len << 4));
	}

	bus_dmamap_sync(ring->data_dmat, data->map, BUS_DMASYNC_PREWRITE);
	bus_dmamap_sync(ring->cmd_dma.tag, ring->cmd_dma.map,
	    BUS_DMASYNC_PREWRITE);
	bus_dmamap_sync(ring->desc_dma.tag, ring->desc_dma.map,
	    BUS_DMASYNC_PREWRITE);

	iwl_update_sched(sc, ring->qid, ring->cur, tx->sta_id, totlen);

	/* Kick TX ring. */
	ring->cur = (ring->cur + 1) % IWL_TX_RING_COUNT;
	IWL_WRITE(sc, IWL_HBUS_TARG_WRPTR, ring->qid << 8 | ring->cur);

	/* The frame is queued; only now consume its sequence number. */
	if (agg)
		(void)ieee80211_tx_seqno_fetch_incr(ni, tid);

	/* Mark TX ring as full if we reach a certain threshold. */
	if (++ring->queued > IWL_TX_RING_HIMARK)
		sc->qfullmsk |= 1 << ring->qid;

	sc->sc_tx_timer[ring->qid] = 15;

	return (0);
}

/*
 * Each access category has its own software queue and TX ring.  A full
 * ring stops only its own AC, so a busy BK or BE ring cannot hold back
 * VO frames (which include EAPOL).  This follows the per-queue stop and
 * wake model of Linux iwlwifi.
 */
static void
iwl_start(struct iwl_softc *sc)
{
	static const int acs[WME_NUM_AC] = {
		WME_AC_VO, WME_AC_VI, WME_AC_BE, WME_AC_BK
	};
	struct ieee80211_node *ni;
	struct mbuf *m;
	int i, qmsk, tid;

	IWL_LOCK_ASSERT(sc);

	for (i = 0; i < WME_NUM_AC; i++) {
		/*
		 * Frames of an AC may also go to the aggregation queue of
		 * one of its TIDs (iwl_tx()), so a full one stops the AC.
		 */
		qmsk = 1 << (IWL_DQA_MIN_MGMT_QUEUE + acs[i]);
		for (tid = 0; tid < IWL_MAX_TID_COUNT; tid++)
			if (TID_TO_WME_AC(tid) == acs[i])
				qmsk |= 1 << (IWL_FIRST_AGG_TX_QUEUE + tid);
		while ((sc->qfullmsk & qmsk) == 0 &&
		    (m = mbufq_dequeue(&sc->sc_snd[acs[i]])) != NULL) {
			ni = (struct ieee80211_node *)m->m_pkthdr.rcvif;
			if (iwl_tx(sc, m, ni) != 0) {
				if_inc_counter(ni->ni_vap->iv_ifp,
				    IFCOUNTER_OERRORS, 1);
				ieee80211_free_node(ni);
			}
		}
	}
}

static int
iwl_transmit(struct ieee80211com *ic, struct mbuf *m)
{
	struct iwl_softc *sc = ic->ic_softc;
	int error;

	IWL_LOCK(sc);
	if ((sc->sc_flags & IWL_FLAG_HW_INITED) == 0) {
		IWL_UNLOCK(sc);
		return (ENXIO);
	}
	/* Queue the frame for the TX ring that iwl_tx() will use. */
	error = mbufq_enqueue(&sc->sc_snd[iwl_tx_ac(m)], m);
	if (error != 0) {
		IWL_UNLOCK(sc);
		return (error);
	}
	iwl_start(sc);
	IWL_UNLOCK(sc);
	return (0);
}

static int
iwl_raw_xmit(struct ieee80211_node *ni, struct mbuf *m,
    const struct ieee80211_bpf_params *params)
{
	struct ieee80211com *ic = ni->ni_ic;
	struct iwl_softc *sc = ic->ic_softc;
	int error;

	IWL_LOCK(sc);
	/* prevent management frames from being sent if we're not ready */
	if ((sc->sc_flags & IWL_FLAG_HW_INITED) == 0) {
		IWL_UNLOCK(sc);
		m_freem(m);
		return (ENETDOWN);
	}
	/*
	 * Check only the ring this frame goes to.  Management frames use
	 * the VO ring, so a full BK or BE ring does not drop them.
	 */
	if ((sc->qfullmsk & (1 << iwl_tx_qid(IWL_NODE(ni), m))) != 0) {
		IWL_UNLOCK(sc);
		m_freem(m);
		return (ENOBUFS);
	}
	error = iwl_tx(sc, m, ni);
	IWL_UNLOCK(sc);
	return (error);
}

/*
 * Let rate control pick a rate from the statistics it was just given,
 * and rebuild the firmware's LQ table if that rate is not the one the
 * table was built for, or if resend is set.
 */
static void
iwl_ratectl_choose(struct iwl_softc *sc, struct ieee80211_node *ni,
    int resend)
{
	struct ieee80211_node_txrate cur;

	IWL_LOCK_ASSERT(sc);

	ieee80211_ratectl_rate(ni, NULL, 0);
	ieee80211_node_get_txrate(ni, &cur);
	if (!iwl_txrate_eq(&cur, &IWL_NODE(ni)->in_lq_rate))
		resend = 1;
	if (resend && (sc->sc_flags & IWL_FLAG_STA_ACTIVE))
		taskqueue_enqueue(sc->sc_tq, &sc->sc_setrates_task);
}

/* Restart output as soon as this ring has room, whatever the others. */
static void
iwl_txq_wake(struct iwl_softc *sc, struct iwl_tx_ring *ring)
{
	int qmsk;

	IWL_LOCK_ASSERT(sc);

	qmsk = 1 << ring->qid;
	if (ring->queued < IWL_TX_RING_LOMARK && (sc->qfullmsk & qmsk) != 0) {
		sc->qfullmsk &= ~qmsk;
		iwl_start(sc);
	}
}

/*
 * TX response for an A-MPDU on an aggregation queue, with one status
 * per subframe.  Whether the subframes were acked comes later in
 * IWL_BA_NOTIF, which also feeds rate control and reclaims them
 * (iwl_rx_ba_notif()), so this only checks and logs the statuses.  The
 * firmware retries a subframe that was not acked as a single frame;
 * that response has frame_count 1 and iwl_rx_tx_cmd() handles it like
 * one from a non-aggregation queue.  Port of OpenBSD
 * iwm_ampdu_tx_done() and Linux iwl_mvm_rx_tx_cmd_agg().
 */
static void
iwl_ampdu_tx_done(struct iwl_softc *sc, struct iwl_tx_ring *ring,
    const struct iwl_tx_resp *tx_resp)
{
	const struct iwl_agg_tx_status *agg_status;
	uint16_t fstatus;
	int i, idx, nsent;

	/* iwl_rx_tx_cmd() checked that frame_count statuses are present. */
	agg_status = &tx_resp->status;
	nsent = 0;
	for (i = 0; i < tx_resp->frame_count; i++) {
		fstatus = le16toh(agg_status[i].status);
		idx = IWL_AGG_SSN_TO_TXQ_IDX(agg_status[i].idx);
		/* Protect against a firmware bug where the queue is off. */
		if (agg_status[i].qid != ring->qid ||
		    ring->data[idx].m == NULL)
			continue;
		if ((fstatus & IWL_AGG_TX_STATE_STATUS_MSK) ==
		    IWL_AGG_TX_STATE_TRANSMITTED)
			nsent++;
		IWL_DPRINTF(sc, IWL_DEBUG_XMIT,
		    "qid %d idx %d: agg status 0x%03x try %d\n", ring->qid,
		    idx, fstatus & IWL_AGG_TX_STATE_STATUS_MSK,
		    (fstatus & IWL_AGG_TX_STATE_TRY_CNT_MSK) >>
		    IWL_AGG_TX_STATE_TRY_CNT_POS);
	}
	IWL_DPRINTF(sc, IWL_DEBUG_XMIT, "qid %d: A-MPDU of %d, %d sent\n",
	    ring->qid, tx_resp->frame_count, nsent);
}

/*
 * Free every TX slot from ring->tail up to, but not including, idx and
 * hand its frame back to net80211.  idx comes from the scheduler SSN in
 * a TX response: every frame before it is done, even one whose own
 * response was lost.  This is the only place that advances ring->tail.
 */
static void
iwl_txq_advance(struct iwl_softc *sc, struct iwl_tx_ring *ring, int idx)
{
	struct iwl_tx_data *txd;

	IWL_LOCK_ASSERT(sc);

	/* The device must not reclaim past the last slot we queued. */
	if (((idx - ring->tail) & (IWL_TX_RING_COUNT - 1)) >
	    ((ring->cur - ring->tail) & (IWL_TX_RING_COUNT - 1))) {
		IWL_DPRINTF(sc, IWL_DEBUG_XMIT,
		    "qid %d: SSN index %d outside [%d, %d]\n",
		    ring->qid, idx, ring->tail, ring->cur);
		return;
	}

	while (ring->tail != idx) {
		txd = &ring->data[ring->tail];
		if (txd->m != NULL) {
			iwl_reset_sched(sc, ring->qid, ring->tail,
			    IWL_STATION_ID);
			bus_dmamap_sync(ring->data_dmat, txd->map,
			    BUS_DMASYNC_POSTWRITE);
			bus_dmamap_unload(ring->data_dmat, txd->map);
			ieee80211_tx_complete(txd->ni, txd->m, txd->status);
			txd->m = NULL;
			txd->ni = NULL;
			if (ring->queued > 0)
				ring->queued--;
		}
		ring->tail = (ring->tail + 1) % IWL_TX_RING_COUNT;
	}

	if (ring->queued == 0)
		wakeup(ring);
}

/* TX status notification. */
static void
iwl_rx_tx_cmd(struct iwl_softc *sc, struct iwl_rx_packet *pkt)
{
	struct iwl_tx_resp *tx_resp = (void *)pkt->data;
	struct ieee80211_ratectl_tx_status txs;
	struct ieee80211_node_txrate txr, head;
	struct iwl_tx_ring *ring;
	struct iwl_tx_data *txd;
	struct ieee80211_node *ni;
	struct iwl_node *in;
	uint32_t ssn;
	int i, idx, sidx, qid, status, ok, decoded, resend;

	qid = pkt->hdr.qid & ~0x80;
	idx = pkt->hdr.idx;
	/* The last TX ring is IWL_LAST_AGG_TX_QUEUE. */
	if (qid < IWL_DQA_MIN_MGMT_QUEUE || qid >= nitems(sc->txq))
		return;
	/*
	 * A non-aggregation queue reports exactly one frame.  The response
	 * ends with one status per frame and the scheduler SSN.  As in
	 * iwm(4), the length includes the 4-byte command header, which
	 * covers the status already counted in sizeof(*tx_resp).
	 */
	if (iwl_rx_packet_payload_len(pkt) < sizeof(*tx_resp) ||
	    tx_resp->frame_count == 0 ||
	    (qid < IWL_FIRST_AGG_TX_QUEUE && tx_resp->frame_count > 1))
		return;
	if (iwl_rx_packet_len(pkt) < sizeof(*tx_resp) +
	    tx_resp->frame_count * sizeof(struct iwl_agg_tx_status) +
	    sizeof(ssn))
		return;

	sc->sc_tx_timer[qid] = 0;

	ring = &sc->txq[qid];
	txd = &ring->data[idx];
	if (txd->m == NULL)
		return;

	/* Only an aggregation queue can get here with several frames. */
	if (tx_resp->frame_count > 1) {
		iwl_ampdu_tx_done(sc, ring, tx_resp);
		return;
	}

	memcpy(&ssn, &tx_resp->status + tx_resp->frame_count, sizeof(ssn));
	ssn = le32toh(ssn) & 0xfff;

	status = le16toh(tx_resp->status.status) & IWL_TX_STATUS_MSK;
	ok = (status == IWL_TX_STATUS_SUCCESS ||
	    status == IWL_TX_STATUS_DIRECT_DONE);

	ni = txd->ni;
	in = IWL_NODE(ni);

	/*
	 * Feed rate control with every frame it picked the rate for.
	 * For a single frame, initial_rate is the rate it went out at.
	 */
	if (txd->txrate.type != IEEE80211_NODE_TXRATE_UNDEFINED &&
	    ni != NULL) {
		decoded = iwl_rate_n_flags_to_txrate(
		    le32toh(tx_resp->initial_rate), &txr) == 0;
		memset(&txs, 0, sizeof(txs));
		txs.flags = IEEE80211_RATECTL_STATUS_LONG_RETRY |
		    IEEE80211_RATECTL_STATUS_SHORT_RETRY;
		txs.long_retries = tx_resp->failure_frame;
		txs.short_retries = tx_resp->failure_rts;
		if (decoded && txr.type != IEEE80211_NODE_TXRATE_VHT) {
			txs.flags |= IEEE80211_RATECTL_STATUS_FINAL_RATE;
			txs.final_rate = txr.dot11rate;
		}
		if (ok)
			txs.status = IEEE80211_RATECTL_TX_SUCCESS;
		else if (status == IWL_TX_STATUS_FAIL_SHORT_LIMIT)
			txs.status = IEEE80211_RATECTL_TX_FAIL_SHORT;
		else if (status == IWL_TX_STATUS_FAIL_LONG_LIMIT)
			txs.status = IEEE80211_RATECTL_TX_FAIL_LONG;
		else if (status == IWL_TX_STATUS_FAIL_LIFE_EXPIRE)
			txs.status = IEEE80211_RATECTL_TX_FAIL_EXPIRED;
		else
			txs.status = IEEE80211_RATECTL_TX_FAIL_UNSPECIFIED;
		ieee80211_ratectl_tx_complete(ni, &txs);

		/*
		 * A frame acked on its first attempt went out at the head
		 * of the LQ table.  If that is not the head of the table
		 * we last sent, the firmware's table is stale; re-send it
		 * after more than 15 such reports.  Compare with the head,
		 * not rate control's rate: the head differs from it when
		 * that rate is below the minimum basic rate or is an
		 * unsupported MCS.  OpenBSD iwm_ht_single_rate_control(),
		 * lq_rate_mismatch.
		 */
		resend = 0;
		if (ok && tx_resp->failure_frame == 0 && decoded &&
		    iwl_rate_n_flags_to_txrate(le32toh(in->in_lq.rs_table[0]),
		    &head) == 0) {
			if (!iwl_txrate_eq(&txr, &head)) {
				if (++in->in_lq_rate_mismatch > 15) {
					in->in_lq_rate_mismatch = 0;
					resend = 1;
				}
			} else
				in->in_lq_rate_mismatch = 0;
		}

		iwl_ratectl_choose(sc, ni, resend);
	}

	/*
	 * On an aggregation queue the frames after this one up to ssn were
	 * block-acked before; the firmware held them back behind this
	 * retry.  Linux iwl_mvm_rx_tx_cmd_single().
	 */
	sidx = IWL_AGG_SSN_TO_TXQ_IDX(ssn);
	if (qid >= IWL_FIRST_AGG_TX_QUEUE &&
	    ((sidx - ring->tail) & (IWL_TX_RING_COUNT - 1)) <=
	    ((ring->cur - ring->tail) & (IWL_TX_RING_COUNT - 1)))
		for (i = ring->tail; i != sidx;
		    i = (i + 1) % IWL_TX_RING_COUNT)
			ring->data[i].status = 0;
	txd->status = !ok;

	/*
	 * On an aggregation queue a single frame is the firmware's last
	 * try at a subframe.  If it failed, the firmware's window moves
	 * past it to ssn; send a BAR so that the peer's reorder buffer
	 * stops waiting for it.  Not for frames the firmware flushed or
	 * filtered.  iwl_ba_task sends it, since ieee80211_send_bar()
	 * enters the TX path.  OpenBSD iwm_ampdu_tx_done(), Linux
	 * iwl_mvm_rx_tx_cmd_single().
	 */
	if (!ok && qid >= IWL_FIRST_AGG_TX_QUEUE && ni != NULL &&
	    status != IWL_TX_STATUS_FAIL_FIFO_FLUSHED &&
	    status != IWL_TX_STATUS_FAIL_DRAIN_FLOW &&
	    status != IWL_TX_STATUS_FAIL_DEST_PS &&
	    (in->in_agg_qready & (1 << txd->tid)) != 0) {
		sc->sc_ba_tx_bar_ssn[txd->tid] = ssn;
		sc->sc_ba_tx_bar_tidmask |= 1 << txd->tid;
		taskqueue_enqueue(sc->sc_tq, &sc->sc_ba_task);
	}

	/*
	 * Even on a non-aggregation queue, free only the frames before
	 * the firmware's scheduler SSN.  This also reclaims frames whose
	 * own response was lost.
	 */
	iwl_txq_advance(sc, ring, sidx);
	iwl_txq_wake(sc, ring);
}

/*
 * Block ack for an aggregation queue.  The firmware's window now
 * starts at scd_ssn and it will not send any frame before it again.
 * Those frames were acked: the firmware retries a subframe that was not
 * acked as a single frame, and that frame's own TX response reclaims
 * it with its status.  Port of OpenBSD iwm_rx_compressed_ba() and of
 * the non-new-TX-API branch of Linux iwl_mvm_rx_ba_notif().
 */
static void
iwl_rx_ba_notif(struct iwl_softc *sc, struct iwl_rx_packet *pkt)
{
	struct iwl_ba_notif *ban = (void *)pkt->data;
	struct ieee80211_ratectl_tx_stats txs;
	struct iwl_tx_ring *ring;
	struct iwl_tx_data *txd;
	struct ieee80211_node *ni;
	int i, idx, qid;

	IWL_LOCK_ASSERT(sc);

	if (iwl_rx_packet_payload_len(pkt) < sizeof(*ban))
		return;
	if (ban->sta_id != IWL_STATION_ID || ban->tid >= IWL_MAX_TID_COUNT)
		return;
	/* Protect against a firmware bug where the queue and TID are off. */
	qid = le16toh(ban->scd_flow);
	if (qid != IWL_FIRST_AGG_TX_QUEUE + ban->tid)
		return;

	sc->sc_tx_timer[qid] = 0;
	ring = &sc->txq[qid];

	/*
	 * Use scd_ssn, not the bitmap.  The first bit of the bitmap is
	 * seq_ctl, and it is unclear how the firmware moves that window
	 * between notifications (OpenBSD if_iwm.c).
	 */
	idx = IWL_AGG_SSN_TO_TXQ_IDX(le16toh(ban->scd_ssn));
	/* As in iwl_txq_advance(), never go past the last queued frame. */
	if (((idx - ring->tail) & (IWL_TX_RING_COUNT - 1)) >
	    ((ring->cur - ring->tail) & (IWL_TX_RING_COUNT - 1))) {
		IWL_DPRINTF(sc, IWL_DEBUG_XMIT,
		    "qid %d: BA SSN index %d outside [%d, %d]\n",
		    qid, idx, ring->tail, ring->cur);
		return;
	}

	/*
	 * Feed rate control with the A-MPDU, if it picked the rate.  The
	 * oldest frame on the ring holds a node reference until it is
	 * reclaimed below.  AMRR only weighs retries against frames sent,
	 * so report the subframes that were not acked as retries.
	 */
	txd = &ring->data[ring->tail];
	ni = txd->ni;
	if (txd->m != NULL && ni != NULL &&
	    txd->txrate.type != IEEE80211_NODE_TXRATE_UNDEFINED &&
	    IEEE80211_ADDR_EQ(ni->ni_macaddr, ban->sta_addr)) {
		memset(&txs, 0, sizeof(txs));
		txs.flags = IEEE80211_RATECTL_TX_STATS_NODE |
		    IEEE80211_RATECTL_TX_STATS_RETRIES;
		txs.ni = ni;
		txs.nframes = ban->txed;
		txs.nsuccess = MIN(ban->txed_2_done, ban->txed);
		txs.nretries = ban->txed - txs.nsuccess;
		ieee80211_ratectl_tx_update(ni->ni_vap, &txs);
		iwl_ratectl_choose(sc, ni, 0);
	}

	/* Frames before the SSN were acked. */
	for (i = ring->tail; i != idx; i = (i + 1) % IWL_TX_RING_COUNT)
		ring->data[i].status = 0;
	iwl_txq_advance(sc, ring, idx);
	iwl_txq_wake(sc, ring);
}

/*
 * Receive path.
 */

static int
iwl_rxmq_get_signal_strength(const struct iwl_rx_mpdu_desc *desc)
{
	int energy_a, energy_b;

	energy_a = desc->v1.energy_a;
	energy_b = desc->v1.energy_b;
	energy_a = energy_a ? -energy_a : -256;
	energy_b = energy_b ? -energy_b : -256;
	return (MAX(energy_a, energy_b));
}

static uint8_t
iwl_plcp2rate(uint32_t rate_n_flags)
{
	if (rate_n_flags & IWL_RATE_MCS_HT_MSK)
		return (IEEE80211_RATE_MCS |
		    (rate_n_flags & IWL_RATE_HT_MCS_INDEX_MSK));
	if (rate_n_flags & IWL_RATE_MCS_CCK_MSK) {
		switch (rate_n_flags & 0xff) {
		case IWL_RATE_1M_PLCP:	return (2);
		case IWL_RATE_2M_PLCP:	return (4);
		case IWL_RATE_5M_PLCP:	return (11);
		case IWL_RATE_11M_PLCP:	return (22);
		}
		return (0);
	}
	switch (rate_n_flags & 0xff) {
	case IWL_RATE_6M_PLCP:	return (12);
	case IWL_RATE_9M_PLCP:	return (18);
	case IWL_RATE_12M_PLCP:	return (24);
	case IWL_RATE_18M_PLCP:	return (36);
	case IWL_RATE_24M_PLCP:	return (48);
	case IWL_RATE_36M_PLCP:	return (72);
	case IWL_RATE_48M_PLCP:	return (96);
	case IWL_RATE_54M_PLCP:	return (108);
	}
	return (0);
}

/* Undo the address swap the hardware applies to deaggregated A-MSDUs. */
static void
iwl_flip_address(uint8_t *addr)
{
	int i;
	uint8_t mac_addr[IEEE80211_ADDR_LEN];

	for (i = 0; i < IEEE80211_ADDR_LEN; i++)
		mac_addr[i] = addr[IEEE80211_ADDR_LEN - i - 1];
	IEEE80211_ADDR_COPY(addr, mac_addr);
}

/*
 * Turn an RX_MPDU packet into an 802.11 frame for net80211.  'm' holds
 * the frame starting at the descriptor; it is consumed.
 */
static void
iwl_rx_mpdu_mq(struct iwl_softc *sc, struct mbuf *m, size_t maxlen,
    struct mbufq *ml)
{
	struct ieee80211com *ic = &sc->sc_ic;
	struct ieee80211vap *vap = TAILQ_FIRST(&ic->ic_vaps);
	struct ieee80211_rx_stats rxs;
	struct iwl_rx_mpdu_desc *desc;
	struct ieee80211_frame *wh;
	uint32_t len, hdrlen, rate_n_flags;
	uint16_t phy_info, status;
	uint8_t chan;
	int rssi;

	desc = mtod(m, struct iwl_rx_mpdu_desc *);
	status = le16toh(desc->status);

	if (!(status & IWL_RX_MPDU_RES_STATUS_CRC_OK) ||
	    !(status & IWL_RX_MPDU_RES_STATUS_OVERRUN_OK)) {
		IWL_DPRINTF(sc, IWL_DEBUG_RECV, "bad CRC or FIFO: 0x%04x\n",
		    status);
		goto drop;
	}

	len = le16toh(desc->mpdu_len);
	if (len < sizeof(struct ieee80211_frame_ack) ||
	    len > maxlen - sizeof(*desc)) {
		IWL_DPRINTF(sc, IWL_DEBUG_RECV, "bad frame length %u\n", len);
		goto drop;
	}

	phy_info = le16toh(desc->phy_info);
	rate_n_flags = le32toh(desc->v1.rate_n_flags);
	chan = desc->v1.channel;

	m_adj(m, sizeof(*desc));
	m->m_pkthdr.len = m->m_len = len;
	wh = mtod(m, struct ieee80211_frame *);

	/* Account for padding following the frame header. */
	if (desc->mac_flags2 & IWL_RX_MPDU_MFLG2_PAD) {
		int type = wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK;

		if (type == IEEE80211_FC0_TYPE_CTL) {
			switch (wh->i_fc[0] & IEEE80211_FC0_SUBTYPE_MASK) {
			case IEEE80211_FC0_SUBTYPE_CTS:
			case IEEE80211_FC0_SUBTYPE_ACK:
				hdrlen = sizeof(struct ieee80211_frame_ack);
				break;
			default:
				hdrlen = sizeof(struct ieee80211_frame_min);
				break;
			}
		} else
			hdrlen = ieee80211_hdrsize(wh);

		if ((status & IWL_RX_MPDU_RES_STATUS_SEC_ENC_MSK) ==
		    IWL_RX_MPDU_RES_STATUS_SEC_CCM_ENC) {
			/* Padding is inserted after the IV. */
			hdrlen += IEEE80211_WEP_IVLEN + IEEE80211_WEP_KIDLEN +
			    IEEE80211_WEP_CRCLEN;
		}
		if (hdrlen + 2 > len)
			goto drop;
		memmove(mtodo(m, 2), mtod(m, void *), hdrlen);
		m_adj(m, 2);
		wh = mtod(m, struct ieee80211_frame *);
		len -= 2;
	}

	memset(&rxs, 0, sizeof(rxs));

	/*
	 * Hardware de-aggregates A-MSDUs and copies the same MAC header
	 * in place for each subframe.  But it leaves the 'A-MSDU present'
	 * bit set in the frame header.  We need to clear this bit ourselves
	 * and tell net80211 about the batch.
	 */
	if (desc->mac_flags2 & IWL_RX_MPDU_MFLG2_AMSDU) {
		if (IEEE80211_QOS_HAS_SEQ(wh)) {
			uint8_t *qos = ieee80211_getqos(wh);

			qos[0] &= ~IEEE80211_QOS_AMSDU;
			/* HW reverses addr3 (and addr4). */
			iwl_flip_address(wh->i_addr3);
			if (IEEE80211_IS_DSTODS(wh))
				iwl_flip_address(
				    ((struct ieee80211_frame_addr4 *)wh)->i_addr4);
		}
		rxs.c_pktflags |= IEEE80211_RX_F_AMSDU;
		if ((desc->amsdu_info & IWL_RX_MPDU_AMSDU_LAST_SUBFRAME) == 0)
			rxs.c_pktflags |= IEEE80211_RX_F_AMSDU_MORE;
	}

	rssi = iwl_rxmq_get_signal_strength(desc);
	rssi = MAX(rssi, IWL_MIN_DBM);

	rxs.r_flags |= IEEE80211_R_IEEE | IEEE80211_R_FREQ | IEEE80211_R_BAND;
	rxs.r_flags |= IEEE80211_R_NF | IEEE80211_R_RSSI;
	rxs.r_flags |= IEEE80211_R_TSF64 | IEEE80211_R_TSF_START;
	rxs.c_ieee = chan;
	rxs.c_band = (chan <= 14) ? IEEE80211_CHAN_2GHZ : IEEE80211_CHAN_5GHZ;
	rxs.c_freq = ieee80211_ieee2mhz(chan, rxs.c_band);
	rxs.c_rx_tsf = le64toh(desc->v1.tsf_on_air_rise);
	/* net80211 wants RSSI in 0.5 dB units relative to the noise floor. */
	rxs.c_rssi = (rssi - sc->sc_noise) * 2;
	rxs.c_nf = sc->sc_noise;
	rxs.c_rate = iwl_plcp2rate(rate_n_flags);
	if (rate_n_flags & IWL_RATE_MCS_HT_MSK) {
		rxs.c_pktflags |= IEEE80211_RX_F_HT;
		if (rate_n_flags & IWL_RATE_MCS_SGI_MSK)
			rxs.c_pktflags |= IEEE80211_RX_F_SHORTGI;
	} else if (rate_n_flags & IWL_RATE_MCS_CCK_MSK)
		rxs.c_pktflags |= IEEE80211_RX_F_CCK;
	else
		rxs.c_pktflags |= IEEE80211_RX_F_OFDM;
	if (ieee80211_add_rx_params(m, &rxs) == 0)
		goto drop;

	if (vap != NULL && ieee80211_radiotap_active_vap(vap)) {
		struct iwl_rx_radiotap_header *tap = &sc->sc_rxtap;

		tap->wr_flags = 0;
		if (phy_info & IWL_RX_MPDU_PHY_SHORT_PREAMBLE)
			tap->wr_flags |= IEEE80211_RADIOTAP_F_SHORTPRE;
		tap->wr_chan_freq = htole16(rxs.c_freq);
		tap->wr_chan_flags = htole16(ic->ic_curchan->ic_flags);
		tap->wr_dbm_antsignal = (int8_t)rssi;
		tap->wr_dbm_antnoise = (int8_t)sc->sc_noise;
		tap->wr_tsft = htole64(rxs.c_rx_tsf);
		tap->wr_rate = rxs.c_rate;
	}

	if (mbufq_enqueue(ml, m) != 0)
		goto drop;
	return;

drop:
	counter_u64_add(ic->ic_ierrors, 1);
	m_freem(m);
}

static int
iwl_rx_pkt_valid(const struct iwl_rx_packet *pkt)
{
	int qid, idx, code;

	qid = pkt->hdr.qid & ~0x80;
	idx = pkt->hdr.idx;
	code = IWL_WIDE_ID(pkt->hdr.flags, pkt->hdr.code);

	return (!(qid == 0 && idx == 0 && code == 0) &&
	    pkt->len_n_flags != htole32(IWL_FH_RSCSR_FRAME_INVALID));
}

static void
iwl_rx_alive(struct iwl_softc *sc, struct iwl_rx_packet *pkt)
{
	const struct iwl_lmac_alive *lmac;
	const struct iwl_umac_alive *umac;
	uint32_t len = iwl_rx_packet_payload_len(pkt);
	uint16_t status;

	if (len == sizeof(struct iwl_alive_ntf_v3)) {
		struct iwl_alive_ntf_v3 *a = (void *)pkt->data;
		status = le16toh(a->status);
		lmac = &a->lmac_data;
		umac = &a->umac_data;
	} else if (len == sizeof(struct iwl_alive_ntf_v4)) {
		struct iwl_alive_ntf_v4 *a = (void *)pkt->data;
		status = le16toh(a->status);
		lmac = &a->lmac_data[0];
		umac = &a->umac_data;
	} else {
		device_printf(sc->sc_dev, "unexpected ALIVE size %u\n", len);
		sc->sc_uc_ok = 0;
		sc->sc_uc_intr = 1;
		wakeup(&sc->sc_uc_intr);
		return;
	}

	sc->sc_uc_error_event_table = le32toh(lmac->error_event_table_ptr);
	sc->sc_uc_log_event_table = le32toh(lmac->log_event_table_ptr);
	sc->sched_base = le32toh(lmac->scd_base_ptr);
	sc->sc_uc_umac_error_event_table = le32toh(umac->error_info_addr);
	sc->sc_uc_ok = (status == IWL_ALIVE_STATUS_OK);
	IWL_DPRINTF(sc, IWL_DEBUG_FW, "alive: status 0x%x, lmac %u.%u, "
	    "umac %u.%u\n", status, le32toh(lmac->ucode_major),
	    le32toh(lmac->ucode_minor), le32toh(umac->umac_major),
	    le32toh(umac->umac_minor));

	sc->sc_uc_intr = 1;
	wakeup(&sc->sc_uc_intr);
}

/*
 * Process one receive buffer.  It holds one or more packets: command
 * responses, notifications and received frames.
 */
void
iwl_rx_pkt(struct iwl_softc *sc, struct iwl_rx_data *data, struct mbufq *ml)
{
	struct ieee80211com *ic = &sc->sc_ic;
	struct iwl_rx_ring *ring = &sc->rxq;
	struct iwl_rx_packet *pkt, *nextpkt;
	uint32_t offset = 0, nextoff = 0, len;
	struct mbuf *m0, *m;
	const size_t minsz = sizeof(pkt->len_n_flags) + sizeof(pkt->hdr);
	int qid, idx, code;

	bus_dmamap_sync(ring->data_dmat, data->map, BUS_DMASYNC_POSTREAD);

	m0 = data->m;
	while (m0 != NULL && offset + minsz < IWL_RBUF_SIZE) {
		pkt = (struct iwl_rx_packet *)(mtod(m0, uint8_t *) + offset);
		qid = pkt->hdr.qid;
		idx = pkt->hdr.idx;

		code = IWL_WIDE_ID(pkt->hdr.flags, pkt->hdr.code);

		if (!iwl_rx_pkt_valid(pkt))
			break;

		len = sizeof(pkt->len_n_flags) + iwl_rx_packet_len(pkt);
		if (len < minsz || len > (IWL_RBUF_SIZE - offset))
			break;
		nextoff = offset + roundup(len, IWL_FH_RSCSR_FRAME_ALIGN);

		IWL_DPRINTF(sc, IWL_DEBUG_NOTIF,
		    "rx packet qid=%d idx=%d code=0x%x len=%u\n",
		    qid & ~0x80, idx, code, len);

		/* Hand command responses to the waiting thread. */
		if (!(qid & 0x80) && (qid & ~0x80) == sc->cmdqid &&
		    sc->sc_cmd_resp_pkt[idx] != NULL) {
			size_t pkt_len = len;

			if ((pkt->hdr.flags & IWL_CMD_FAILED_MSK) ||
			    pkt_len < sizeof(*pkt) ||
			    pkt_len > sc->sc_cmd_resp_len[idx]) {
				free(sc->sc_cmd_resp_pkt[idx], M_DEVBUF);
				sc->sc_cmd_resp_pkt[idx] = NULL;
			} else
				memcpy(sc->sc_cmd_resp_pkt[idx], pkt, pkt_len);
		}

		switch (code) {
		case IWL_REPLY_RX_MPDU_CMD: {
			size_t maxlen = IWL_RBUF_SIZE - offset - minsz;

			nextpkt = (struct iwl_rx_packet *)
			    (mtod(m0, uint8_t *) + nextoff);
			if (nextoff + minsz >= IWL_RBUF_SIZE ||
			    !iwl_rx_pkt_valid(nextpkt)) {
				/*
				 * Last packet in this buffer: hand the whole
				 * buffer to net80211 if we can replace it in
				 * the RX ring.
				 */
				if (iwl_rx_addbuf(sc, ring->cur) == 0) {
					m_adj(m0, offset + minsz);
					iwl_rx_mpdu_mq(sc, m0, maxlen, ml);
					m0 = NULL; /* stack owns m0 now */
					break;
				}
			}
			/* Copy the frame out of the receive buffer. */
			m = m_get2(len - minsz, M_NOWAIT, MT_DATA, M_PKTHDR);
			if (m == NULL) {
				counter_u64_add(ic->ic_ierrors, 1);
				break;
			}
			memcpy(mtod(m, void *), pkt->data, len - minsz);
			m->m_len = m->m_pkthdr.len = len - minsz;
			iwl_rx_mpdu_mq(sc, m, len - minsz, ml);
			break;
		}

		case IWL_TX_CMD:
			iwl_rx_tx_cmd(sc, pkt);
			break;

		case IWL_BA_NOTIF:
			iwl_rx_ba_notif(sc, pkt);
			break;

		case IWL_FRAME_RELEASE:
		case IWL_BAR_FRAME_RELEASE:
			/*
			 * Reordering is done by net80211.  Count these so
			 * it can be seen whether the firmware expects the
			 * driver to reorder.
			 */
			sc->sc_frame_release++;
			break;

		case IWL_MISSED_BEACONS_NOTIFICATION: {
			struct iwl_missed_beacons_notif *resp = (void *)pkt->data;
			struct ieee80211vap *vap = TAILQ_FIRST(&ic->ic_vaps);
			uint32_t missed;

			if (iwl_rx_packet_payload_len(pkt) < sizeof(*resp))
				break;
			missed = le32toh(resp->consec_missed_beacons_since_last_rx);
			/* RUN or CSA; iwl_bmiss_task() makes the exact check. */
			if (vap != NULL && vap->iv_state >= IEEE80211_S_RUN &&
			    (ic->ic_flags & IEEE80211_F_SCAN) == 0 &&
			    missed > vap->iv_bmissthreshold)
				taskqueue_enqueue(sc->sc_tq, &sc->sc_bmiss_task);
			break;
		}

		case IWL_MFUART_LOAD_NOTIFICATION:
			break;

		case IWL_CARD_STATE_NOTIFICATION:
			/* iwl_rftoggle_task() reads the switch from CSR. */
			if ((sc->sc_flags & IWL_FLAG_DETACHING) == 0)
				taskqueue_enqueue(sc->sc_tq,
				    &sc->sc_rftoggle_task);
			break;

		case IWL_ALIVE:
			iwl_rx_alive(sc, pkt);
			break;

		case IWL_CALIB_RES_NOTIF_PHY_DB: {
			struct iwl_calib_res_notif_phy_db *phy_db_notif;

			phy_db_notif = (void *)pkt->data;
			if (iwl_phy_db_set_section(sc, phy_db_notif,
			    iwl_rx_packet_payload_len(pkt)) != 0)
				device_printf(sc->sc_dev,
				    "could not store PHY DB section\n");
			sc->sc_init_complete |= IWL_CALIB_COMPLETE;
			wakeup(&sc->sc_init_complete);
			break;
		}

		case IWL_INIT_COMPLETE_NOTIF:
			sc->sc_init_complete |= IWL_INIT_COMPLETE;
			wakeup(&sc->sc_init_complete);
			break;

		case IWL_STATISTICS_NOTIFICATION:
			break;

		case IWL_MCC_CHUB_UPDATE_CMD: {
			struct iwl_mcc_chub_notif *notif = (void *)pkt->data;

			if (iwl_rx_packet_payload_len(pkt) < sizeof(*notif))
				break;
			IWL_DPRINTF(sc, IWL_DEBUG_NOTIF,
			    "firmware regulatory domain '%c%c'\n",
			    (le16toh(notif->mcc) & 0xff00) >> 8,
			    le16toh(notif->mcc) & 0xff);
			break;
		}

		case IWL_WIDE_ID(IWL_PHY_OPS_GROUP, IWL_CT_KILL_NOTIFICATION): {
			struct iwl_ct_kill_notif *notif = (void *)pkt->data;
			u_int backoff;

			if (iwl_rx_packet_payload_len(pkt) < sizeof(*notif))
				break;
			if (sc->sc_flags & (IWL_FLAG_CTKILL |
			    IWL_FLAG_DETACHING))
				break;
			backoff = MAX(1, MIN(sc->sc_ctkill_duration,
			    IWL_CTKILL_DURATION_MAX));
			device_printf(sc->sc_dev, "device at critical "
			    "temperature (%u degC), radio off for %u s\n",
			    le16toh(notif->temperature), backoff);
			sc->sc_flags |= IWL_FLAG_CTKILL;
			taskqueue_enqueue(sc->sc_tq, &sc->sc_ctkill_task);
			callout_reset(&sc->sc_ctkill_ch, backoff * hz,
			    iwl_ctkill_timeout, sc);
			break;
		}

		case IWL_SCAN_ITERATION_COMPLETE_UMAC:
			break;

		case IWL_SCAN_COMPLETE_UMAC:
			if (sc->sc_flags & IWL_FLAG_SCANNING) {
				sc->sc_flags &= ~IWL_FLAG_SCANNING;
				wakeup(&sc->sc_flags);
				ieee80211_runtask(ic, &sc->sc_es_task);
			}
			break;

		case IWL_REPLY_ERROR: {
			struct iwl_error_resp *resp = (void *)pkt->data;

			device_printf(sc->sc_dev,
			    "firmware error 0x%x, cmd 0x%x\n",
			    le32toh(resp->error_type), resp->cmd_id);
			break;
		}

		case IWL_TIME_EVENT_NOTIFICATION: {
			struct iwl_time_event_notif *notif = (void *)pkt->data;

			if (iwl_rx_packet_payload_len(pkt) < sizeof(*notif) ||
			    sc->sc_time_event_uid != le32toh(notif->unique_id))
				break;
			if (le32toh(notif->action) &
			    IWL_TE_V2_NOTIF_HOST_EVENT_END)
				sc->sc_flags &= ~IWL_FLAG_TE_ACTIVE;
			break;
		}

		case IWL_DEBUG_LOG_MSG:
			break;

		default:
			/* Command responses are handled above. */
			if (qid & 0x80)
				IWL_DPRINTF(sc, IWL_DEBUG_NOTIF,
				    "unhandled notification 0x%x\n", code);
			break;
		}

		/*
		 * uCode sets bit 0x80 when it originates the notification,
		 * i.e. when the notification is not a direct response to a
		 * command sent by the driver.
		 */
		if (!(qid & 0x80))
			iwl_cmd_done(sc, qid, idx, code);

		offset = nextoff;
	}
}

static device_method_t iwl_pci_methods[] = {
	/* Device interface */
	DEVMETHOD(device_probe,		iwl_probe),
	DEVMETHOD(device_attach,	iwl_attach),
	DEVMETHOD(device_detach,	iwl_detach),
	DEVMETHOD(device_suspend,	iwl_suspend),
	DEVMETHOD(device_resume,	iwl_resume),

	DEVMETHOD_END
};

static driver_t iwl_pci_driver = {
	"iwlng",
	iwl_pci_methods,
	sizeof (struct iwl_softc)
};

DRIVER_MODULE(iwlng, pci, iwl_pci_driver, NULL, NULL);
MODULE_PNP_INFO("U16:device;T:vendor=0x8086", pci, iwlng, iwl_devices,
    nitems(iwl_devices));
MODULE_DEPEND(iwlng, firmware, 1, 1, 1);
MODULE_DEPEND(iwlng, pci, 1, 1, 1);
MODULE_DEPEND(iwlng, wlan, 1, 1, 1);
MODULE_VERSION(iwlng, 1);
