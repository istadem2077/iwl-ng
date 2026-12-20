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
 * iwlng(4) - native net80211 driver for the Intel Wireless-AC 9560.
 *
 * Internal definitions shared by the driver's source files.
 */

#ifndef _IF_IWLNGVAR_H_
#define _IF_IWLNGVAR_H_

/* Firmware images, in order of preference. */
#define	IWL_FW_NAME_9000	"iwlwifi-9000-pu-b0-jf-b0-46.ucode"
#define	IWL_FW_NAME_9000_ALT	"iwm9000fw"

/* Station / MAC IDs used with the firmware. */
#define	IWL_STATION_ID		0
#define	IWL_AUX_STA_ID		1
#define	IWL_DEFAULT_MACID	0
#define	IWL_DEFAULT_COLOR	0

/* Ring geometry. */
#define	IWL_TX_RING_COUNT	256
#define	IWL_TX_RING_LOMARK	192
#define	IWL_TX_RING_HIMARK	224
/* TX ring slot for a scheduler SSN reported in a TX response. */
#define	IWL_AGG_SSN_TO_TXQ_IDX(x)	((x) & (IWL_TX_RING_COUNT - 1))
#define	IWL_RX_MQ_RING_COUNT	512
/*
 * Most frames queued for net80211 in one interrupt pass: a full RX
 * ring, with room for several frames per receive buffer.  Frames past
 * this bound are dropped and counted in ic_ierrors.
 */
#define	IWL_RX_DELIVER_MAX	(IWL_RX_MQ_RING_COUNT * 8)
#define	IWL_RBUF_SIZE		4096
#define	IWL_MAX_SCATTER		20	/* TBs per TFD */
/*
 * TX rings 0..IWL_LAST_AGG_TX_QUEUE: the command queue, one DQA queue
 * per access category and one aggregation queue per TID.  Queue masks
 * (qfullmsk, qenablemsk, tfd_queue_msk) are 1 << qid in an int or
 * uint32_t; if_iwlng.c checks that IWL_NTXQ fits.
 */
#define	IWL_NTXQ		(IWL_LAST_AGG_TX_QUEUE + 1)

/* Interrupt cause table. */
#define	IWL_ICT_SIZE		4096
#define	IWL_ICT_COUNT		(IWL_ICT_SIZE / sizeof(uint32_t))
#define	IWL_ICT_PADDR_SHIFT	12

/* Firmware DMA bounce buffer (largest single section chunk). */
#define	IWL_FWDMASEGSZ		(320 * 1024)
#define	IWL_UCODE_SECT_MAX	16
#define	IWL_MAX_SCAN_CHANNELS	52
#define	IWL_MAX_FW_CMD_VERSIONS	64
#define	IWL_NVM_MAX_SECTION_SIZE 32768
#define	IWL_CMD_RESP_MAX	PAGE_SIZE
#define	IWL_MAX_RX_BA_SESSIONS	8
#define	IWL_NUM_CHANNELS_8000	51
#define	IWL_NUM_2GHZ_CHANNELS	14

#define	IWL_ANT_A		(1 << 0)
#define	IWL_ANT_B		(1 << 1)
#define	IWL_ANT_C		(1 << 2)
#define	IWL_ANT_AB		(IWL_ANT_A | IWL_ANT_B)

#define	IWL_SILICON_C_STEP	2

/* TX command "power management frame timeout" values. */
#define	IWL_PM_FRAME_NONE	0
#define	IWL_PM_FRAME_MGMT	2
#define	IWL_PM_FRAME_ASSOC	3

/* Max/min signal levels reported by the firmware (dBm). */
#define	IWL_MIN_DBM		-100
#define	IWL_MAX_DBM		-33

enum iwl_ucode_type {
	IWL_UCODE_TYPE_REGULAR,
	IWL_UCODE_TYPE_INIT,
	IWL_UCODE_TYPE_WOW,
	IWL_UCODE_TYPE_REGULAR_USNIFFER,
	IWL_UCODE_TYPE_MAX
};

struct iwl_dma_info {
	bus_dma_tag_t		tag;
	bus_dmamap_t		map;
	bus_addr_t		paddr;
	void			*vaddr;
	bus_size_t		size;
};

struct iwl_fw_sect {
	const void		*data;
	uint32_t		len;
	uint32_t		devoff;
};

struct iwl_fw_img {
	struct iwl_fw_sect	sect[IWL_UCODE_SECT_MAX];
	int			nsect;
	int			is_dual_cpus;
	uint32_t		paging_mem_size;
};

struct iwl_fw_info {
	const struct firmware	*fw_fp;
	const char		*fw_name;
	struct iwl_fw_img	img[IWL_UCODE_TYPE_MAX];
};

/* Firmware paging: block 0 holds the CSS, blocks 1..n the image. */
#define	IWL_NUM_FW_PAGING_BLOCKS	(IWL_NUM_OF_FW_PAGING_BLOCKS)
struct iwl_fw_paging {
	struct iwl_dma_info	block;
	uint32_t		size;
};

struct iwl_phy_db_entry {
	uint16_t		size;
	uint8_t			*data;
};

#define	IWL_PHY_DB_MAX_GROUPS	16
struct iwl_phy_db {
	struct iwl_phy_db_entry	cfg;
	struct iwl_phy_db_entry	calib_nch;
	int			n_papd;
	struct iwl_phy_db_entry	papd[IWL_PHY_DB_MAX_GROUPS];
	int			n_txp;
	struct iwl_phy_db_entry	txp[IWL_PHY_DB_MAX_GROUPS];
};

struct iwl_nvm_data {
	int			n_hw_addrs;
	uint8_t			hw_addr[IEEE80211_ADDR_LEN];
	int			sku_cap_band_24GHz_enable;
	int			sku_cap_band_52GHz_enable;
	int			sku_cap_11n_enable;
	int			sku_cap_11ac_enable;
	int			sku_cap_mimo_disable;
	uint8_t			radio_cfg_type;
	uint8_t			radio_cfg_step;
	uint8_t			radio_cfg_dash;
	uint8_t			radio_cfg_pnum;
	uint8_t			valid_tx_ant;
	uint8_t			valid_rx_ant;
	uint16_t		nvm_version;
	int			lar_enabled;
	/* Channel flags straight from the NVM regulatory section. */
	int			n_ch_flags;
	uint16_t		ch_flags[IWL_NUM_CHANNELS_8000];
};

struct iwl_host_cmd {
	const void		*data[2];
	struct iwl_rx_packet	*resp_pkt;
	size_t			resp_pkt_len;
	unsigned long		_rx_page_addr;
	uint32_t		_rx_page_order;
	int			handler_status;
	uint32_t		flags;
	uint16_t		len[2];
	uint32_t		id;
};

#define	IWL_CMD_ASYNC		(1 << 0)
#define	IWL_CMD_WANT_RESP	(1 << 1)
#define	IWL_CMD_SEND_IN_RFKILL	(1 << 2)

struct iwl_tx_data {
	bus_dmamap_t		map;
	bus_addr_t		cmd_paddr;
	struct mbuf		*m;
	struct ieee80211_node	*ni;
	int			totlen;
	int			status;	/* ieee80211_tx_complete() status */
	/* Rate control's rate when queued; UNDEFINED: no feedback. */
	struct ieee80211_node_txrate txrate;
	uint8_t			tid;	/* tid_tspec sent in TX_CMD */
};

struct iwl_tx_ring {
	struct iwl_dma_info	desc_dma;
	struct iwl_dma_info	cmd_dma;
	struct iwl_tfd		*desc;
	struct iwl_device_cmd	*cmd;
	bus_dma_tag_t		data_dmat;
	struct iwl_tx_data	data[IWL_TX_RING_COUNT];
	int			qid;
	int			queued;
	int			cur;
	int			tail;
};

struct iwl_rx_data {
	struct mbuf		*m;
	bus_dmamap_t		map;
};

struct iwl_rx_ring {
	struct iwl_dma_info	free_desc_dma;
	struct iwl_dma_info	used_desc_dma;
	struct iwl_dma_info	stat_dma;
	void			*desc;
	struct iwl_rb_status	*stat;
	bus_dma_tag_t		data_dmat;
	bus_dmamap_t		spare_map;
	struct iwl_rx_data	data[IWL_RX_MQ_RING_COUNT];
	int			cur;
};

struct iwl_phy_ctxt {
	uint16_t		id;
	uint16_t		color;
	uint32_t		ref;
	struct ieee80211_channel *channel;
	uint8_t			sco;	/* IEEE80211_HTINFO_2NDCHAN_* */
};

struct iwl_node {
	struct ieee80211_node	in_ni;
	struct iwl_phy_ctxt	*in_phyctxt;
	uint16_t		in_id;
	uint16_t		in_color;
	uint32_t		tfd_queue_msk;
	uint16_t		tid_disable_ampdu;
	struct iwl_lq_cmd	in_lq;
	/* Rate control's rate the LQ was built for. */
	struct ieee80211_node_txrate in_lq_rate;
	int			in_lq_rate_mismatch;
	uint8_t			in_rx_baid[IWL_MAX_TID_COUNT];
	/*
	 * TIDs whose aggregation queue (IWL_FIRST_AGG_TX_QUEUE + tid) is
	 * set up in the firmware, and the SSN it was enabled with.  Only
	 * then does iwl_tx() put the TID's A-MPDU frames on that queue.
	 */
	uint16_t		in_agg_qready;
	uint16_t		in_agg_ssn[IWL_MAX_TID_COUNT];
};
#define	IWL_NODE(_ni)		((struct iwl_node *)(_ni))

struct iwl_vap {
	struct ieee80211vap	iv_vap;
	int			(*iv_newstate)(struct ieee80211vap *,
				    enum ieee80211_state, int);
};
#define	IWL_VAP(_vap)		((struct iwl_vap *)(_vap))

struct iwl_rx_radiotap_header {
	struct ieee80211_radiotap_header wr_ihdr;
	uint64_t	wr_tsft;
	uint8_t		wr_flags;
	uint8_t		wr_rate;
	uint16_t	wr_chan_freq;
	uint16_t	wr_chan_flags;
	int8_t		wr_dbm_antsignal;
	int8_t		wr_dbm_antnoise;
} __packed __aligned(8);

#define	IWL_RX_RADIOTAP_PRESENT						\
	((1 << IEEE80211_RADIOTAP_TSFT) |				\
	 (1 << IEEE80211_RADIOTAP_FLAGS) |				\
	 (1 << IEEE80211_RADIOTAP_RATE) |				\
	 (1 << IEEE80211_RADIOTAP_CHANNEL) |				\
	 (1 << IEEE80211_RADIOTAP_DBM_ANTSIGNAL) |			\
	 (1 << IEEE80211_RADIOTAP_DBM_ANTNOISE))

struct iwl_tx_radiotap_header {
	struct ieee80211_radiotap_header wt_ihdr;
	uint8_t		wt_flags;
	uint8_t		wt_rate;
	uint16_t	wt_chan_freq;
	uint16_t	wt_chan_flags;
} __packed;

#define	IWL_TX_RADIOTAP_PRESENT						\
	((1 << IEEE80211_RADIOTAP_FLAGS) |				\
	 (1 << IEEE80211_RADIOTAP_RATE) |				\
	 (1 << IEEE80211_RADIOTAP_CHANNEL))

/* sc_flags */
#define	IWL_FLAG_USE_ICT	0x0001	/* interrupt cause table in use */
#define	IWL_FLAG_RFKILL		0x0002	/* hardware rfkill switch on */
#define	IWL_FLAG_SCANNING	0x0004	/* firmware scan running */
#define	IWL_FLAG_MAC_ACTIVE	0x0008	/* MAC context in firmware */
#define	IWL_FLAG_BINDING_ACTIVE	0x0010	/* binding in firmware */
#define	IWL_FLAG_STA_ACTIVE	0x0020	/* AP station in firmware */
#define	IWL_FLAG_TE_ACTIVE	0x0040	/* session protection running */
#define	IWL_FLAG_HW_ERR		0x0080	/* firmware/hardware error */
#define	IWL_FLAG_HW_INITED	0x0100	/* firmware is up */
#define	IWL_FLAG_STOPPED	0x0200	/* device is being stopped */
#define	IWL_FLAG_BUSY		0x0400	/* init/stop in progress */
#define	IWL_FLAG_DETACHING	0x0800
#define	IWL_FLAG_INIT_IN_PROGRESS 0x1000 /* iwl_init_hw() running */
#define	IWL_FLAG_CTKILL		0x2000	/* CT-kill back-off running */
#define	IWL_FLAG_SUSPENDED	0x4000	/* system suspend in progress */

/*
 * CT-kill back-off: after the firmware reports critical temperature the
 * radio stays off for this many seconds (dev.iwlng.N.ctkill_backoff) and
 * is then turned back on.  The firmware does the thermal management
 * itself, as with Linux iwlwifi's ct_kill_duration.
 */
#define	IWL_CTKILL_DURATION	5	/* seconds */
#define	IWL_CTKILL_DURATION_MAX	3600	/* seconds */

/*
 * Firmware restart rate limit: after IWL_RESTART_MAX restarts, each less
 * than IWL_RESTART_WINDOW seconds after the previous one, the device is
 * left stopped until the interface is brought down and up again.
 */
#define	IWL_RESTART_MAX		3
#define	IWL_RESTART_WINDOW	60	/* seconds */

/* sc_init_complete */
#define	IWL_INIT_COMPLETE	0x01
#define	IWL_CALIB_COMPLETE	0x02

struct iwl_softc {
	device_t		sc_dev;
	struct ieee80211com	sc_ic;
	struct mtx		sc_mtx;
	struct mbufq		sc_snd[WME_NUM_AC];
	int			sc_flags;
	int			sc_generation;
	int			sc_attached;

	/* PCI resources. */
	struct resource		*sc_mem;
	bus_space_tag_t		sc_st;
	bus_space_handle_t	sc_sh;
	struct resource		*sc_irq;
	void			*sc_ih;
	bus_dma_tag_t		sc_dmat;
	int			sc_ltr_enabled;

	/* Hardware description. */
	uint16_t		sc_devid;
	uint32_t		sc_hw_rev;
	uint32_t		sc_hw_id;
	int			sc_integrated;
	uint32_t		sc_xtal_latency;
	uint32_t		sc_extra_phy_config;
	const char		*sc_name;

	/* NIC access (nested) lock counter. */
	int			sc_nic_locks;

	/* DMA areas. */
	struct iwl_dma_info	fw_dma;
	struct iwl_dma_info	kw_dma;
	struct iwl_dma_info	ict_dma;
	struct iwl_dma_info	sched_dma;
	uint32_t		sched_base;
	int			ict_cur;
	uint32_t		sc_intmask;

	struct iwl_tx_ring	txq[IWL_NTXQ];
	struct iwl_rx_ring	rxq;
	int			qfullmsk;
	int			qenablemsk;
	int			cmdqid;

	/* Firmware. */
	struct iwl_fw_info	sc_fw;
	char			sc_fwver[32];
	uint32_t		sc_fw_phy_config;
	struct iwl_tlv_calib_ctrl sc_default_calib[IWL_UCODE_TYPE_MAX];
	uint8_t			sc_ucode_api[howmany(IWL_NUM_UCODE_TLV_API, NBBY)];
	uint8_t			sc_enabled_capa[howmany(IWL_NUM_UCODE_TLV_CAPA, NBBY)];
	uint32_t		sc_capaflags;
	uint32_t		sc_capa_max_probe_len;
	int			sc_capa_n_scan_channels;
	struct iwl_fw_cmd_version cmd_versions[IWL_MAX_FW_CMD_VERSIONS];
	int			n_cmd_versions;
	enum iwl_ucode_type	sc_uc_current;
	int			sc_uc_ok;
	int			sc_uc_intr;
	uint32_t		sc_uc_error_event_table;
	uint32_t		sc_uc_umac_error_event_table;
	uint32_t		sc_uc_log_event_table;
	int			sc_fw_chunk_done;
	int			sc_init_complete;
	struct iwl_fw_paging	fw_paging_db[IWL_NUM_FW_PAGING_BLOCKS];
	uint16_t		num_of_paging_blk;
	uint16_t		num_of_pages_in_last_blk;

	struct iwl_phy_db	sc_phy_db;
	struct iwl_nvm_data	sc_nvm;
	struct iwl_phy_ctxt	sc_phyctxt[IWL_NUM_PHY_CTX];

	/* Command responses, indexed by command ring slot. */
	struct iwl_rx_packet	*sc_cmd_resp_pkt[IWL_TX_RING_COUNT];
	size_t			sc_cmd_resp_len[IWL_TX_RING_COUNT];

	/* Station state. */
	uint32_t		sc_time_event_uid;
	int			sc_rx_ba_sessions;
	int			sc_noise;
	int			sc_tx_timer[IWL_NTXQ];
	int			sc_sf_state;

	/* A vap came up under rfkill; start it on release. */
	int			sc_rfkill_pending_start;

	/* ppsratecheck(9) state for TX mapping failure messages. */
	struct timeval		sc_txmap_lasterr;
	int			sc_txmap_errpps;

	/* Firmware restart accounting (iwl_restart_task). */
	int			sc_restart_count; /* recent restarts in a row */
	int			sc_restart_last;  /* ticks at last restart */
	u_int			sc_restarts;	  /* total, for sysctl */

	/* Ignored (BAR_)FRAME_RELEASE notifications, for sysctl. */
	u_int			sc_frame_release;

	/* Critical temperature back-off (iwl_ctkill_task). */
	u_int			sc_ctkill_duration; /* seconds */
	struct callout		sc_ctkill_ch;
	struct task		sc_ctkill_task;
	struct task		sc_ctkill_exit_task;

	struct callout		sc_watchdog_to;
	struct task		sc_es_task;	/* end of scan */
	struct task		sc_rftoggle_task;
	struct task		sc_restart_task;
	struct task		sc_bmiss_task;
	struct task		sc_ba_task;
	struct task		sc_mac_ctxt_task;
	struct task		sc_setrates_task;
	uint16_t		sc_ba_start_tidmask;
	uint16_t		sc_ba_stop_tidmask;
	/* TX BA sessions iwl_ba_task sets up or tears down in firmware. */
	uint16_t		sc_ba_tx_start_tidmask;
	uint16_t		sc_ba_tx_stop_tidmask;
	/* TX BA sessions iwl_ba_task stops in net80211 (iwl_tx(), BAR). */
	uint16_t		sc_ba_tx_abort_tidmask;
	/* TIDs iwl_ba_task sends a BAR for, with its start sequence. */
	uint16_t		sc_ba_tx_bar_tidmask;
	uint16_t		sc_ba_tx_bar_ssn[IWL_MAX_TID_COUNT];
	uint16_t		sc_ba_ssn[IWL_MAX_TID_COUNT];
	uint16_t		sc_ba_winsize[IWL_MAX_TID_COUNT];
	struct taskqueue	*sc_tq;

	/* Saved net80211 A-MPDU RX hooks. */
	int			(*sc_ampdu_rx_start)(struct ieee80211_node *,
				    struct ieee80211_rx_ampdu *, int, int, int);
	void			(*sc_ampdu_rx_stop)(struct ieee80211_node *,
				    struct ieee80211_rx_ampdu *);

	/* Saved net80211 A-MPDU TX hooks. */
	int			(*sc_addba_request)(struct ieee80211_node *,
				    struct ieee80211_tx_ampdu *, int, int, int);
	int			(*sc_addba_response)(struct ieee80211_node *,
				    struct ieee80211_tx_ampdu *, int, int, int);
	void			(*sc_addba_stop)(struct ieee80211_node *,
				    struct ieee80211_tx_ampdu *);
	void			(*sc_bar_response)(struct ieee80211_node *,
				    struct ieee80211_tx_ampdu *, int);

	struct intr_config_hook	sc_preinit_hook;

	struct iwl_rx_radiotap_header sc_rxtap;
	struct iwl_tx_radiotap_header sc_txtap;

	int			sc_debug;
};

#define	IWL_LOCK_INIT(_sc) \
	mtx_init(&(_sc)->sc_mtx, device_get_nameunit((_sc)->sc_dev), \
	    MTX_NETWORK_LOCK, MTX_DEF)
#define	IWL_LOCK(_sc)		mtx_lock(&(_sc)->sc_mtx)
#define	IWL_UNLOCK(_sc)		mtx_unlock(&(_sc)->sc_mtx)
#define	IWL_LOCK_ASSERT(_sc)	mtx_assert(&(_sc)->sc_mtx, MA_OWNED)
#define	IWL_LOCK_DESTROY(_sc)	mtx_destroy(&(_sc)->sc_mtx)

#define	IWL_READ(sc, reg)						\
	bus_space_read_4((sc)->sc_st, (sc)->sc_sh, (reg))
#define	IWL_WRITE(sc, reg, val)						\
	bus_space_write_4((sc)->sc_st, (sc)->sc_sh, (reg), (val))
#define	IWL_WRITE_1(sc, reg, val)					\
	bus_space_write_1((sc)->sc_st, (sc)->sc_sh, (reg), (val))
#define	IWL_SETBITS(sc, reg, mask)					\
	IWL_WRITE(sc, reg, IWL_READ(sc, reg) | (mask))
#define	IWL_CLRBITS(sc, reg, mask)					\
	IWL_WRITE(sc, reg, IWL_READ(sc, reg) & ~(mask))
#define	IWL_BARRIER_WRITE(sc)						\
	bus_space_barrier((sc)->sc_st, (sc)->sc_sh, 0, 0,		\
	    BUS_SPACE_BARRIER_WRITE)
#define	IWL_BARRIER_READ_WRITE(sc)					\
	bus_space_barrier((sc)->sc_st, (sc)->sc_sh, 0, 0,		\
	    BUS_SPACE_BARRIER_READ | BUS_SPACE_BARRIER_WRITE)

enum {
	IWL_DEBUG_XMIT		= 0x00000001,
	IWL_DEBUG_RECV		= 0x00000002,
	IWL_DEBUG_STATE		= 0x00000004,
	IWL_DEBUG_CMD		= 0x00000008,
	IWL_DEBUG_FW		= 0x00000010,
	IWL_DEBUG_RESET		= 0x00000020,
	IWL_DEBUG_SCAN		= 0x00000040,
	IWL_DEBUG_INTR		= 0x00000080,
	IWL_DEBUG_RATE		= 0x00000100,
	IWL_DEBUG_NOTIF		= 0x00000200,
	IWL_DEBUG_ANY		= 0xffffffff
};

#define	IWL_DPRINTF(sc, m, fmt, ...) do {				\
	if ((sc)->sc_debug & (m))					\
		device_printf((sc)->sc_dev, fmt, ##__VA_ARGS__);	\
} while (0)

static inline int
iwl_fw_has_api(const struct iwl_softc *sc, unsigned int api)
{
	return (isset(sc->sc_ucode_api, api));
}

static inline int
iwl_fw_has_capa(const struct iwl_softc *sc, unsigned int capa)
{
	return (isset(sc->sc_enabled_capa, capa));
}

static inline uint32_t
iwl_cmd_id(uint8_t opcode, uint8_t groupid, uint8_t version)
{
	return ((groupid << 8) | opcode | ((uint32_t)version << 16));
}

static inline uint8_t
iwl_cmd_opcode(uint32_t cmdid)
{
	return (cmdid & 0xff);
}

static inline uint8_t
iwl_cmd_groupid(uint32_t cmdid)
{
	return ((cmdid & 0xff00) >> 8);
}

static inline uint8_t
iwl_cmd_version(uint32_t cmdid)
{
	return ((cmdid & 0xff0000) >> 16);
}

static inline uint32_t
iwl_rx_packet_len(const struct iwl_rx_packet *pkt)
{
	return (le32toh(pkt->len_n_flags) & IWL_FH_RSCSR_FRAME_SIZE_MSK);
}

static inline uint32_t
iwl_rx_packet_payload_len(const struct iwl_rx_packet *pkt)
{
	return (iwl_rx_packet_len(pkt) - sizeof(pkt->hdr));
}

/* Whether two TX rates name the same rate, whatever the unused fields. */
static inline int
iwl_txrate_eq(const struct ieee80211_node_txrate *a,
    const struct ieee80211_node_txrate *b)
{
	if (a->type != b->type)
		return (0);
	switch (a->type) {
	case IEEE80211_NODE_TXRATE_LEGACY:
		return (a->dot11rate == b->dot11rate);
	case IEEE80211_NODE_TXRATE_HT:
		return (a->mcs == b->mcs);
	case IEEE80211_NODE_TXRATE_VHT:
		return (a->mcs == b->mcs && a->nss == b->nss);
	default:
		return (1);
	}
}

static inline uint8_t
iwl_get_dma_hi_addr(bus_addr_t addr)
{
	return ((uint64_t)addr >> 32) & 0xf;
}

/* iwlng_pcie.c: transport. */
uint32_t iwl_read_prph(struct iwl_softc *, uint32_t);
void	iwl_write_prph(struct iwl_softc *, uint32_t, uint32_t);
int	iwl_read_mem(struct iwl_softc *, uint32_t, void *, int);
int	iwl_write_mem(struct iwl_softc *, uint32_t, const void *, int);
int	iwl_write_mem32(struct iwl_softc *, uint32_t, uint32_t);
int	iwl_poll_bit(struct iwl_softc *, int, uint32_t, uint32_t, int);
int	iwl_nic_lock(struct iwl_softc *);
void	iwl_nic_unlock(struct iwl_softc *);
int	iwl_set_bits_prph(struct iwl_softc *, uint32_t, uint32_t);
int	iwl_clear_bits_prph(struct iwl_softc *, uint32_t, uint32_t);
int	iwl_dma_contig_alloc(bus_dma_tag_t, struct iwl_dma_info *,
	    bus_size_t, bus_size_t);
void	iwl_dma_contig_free(struct iwl_dma_info *);
int	iwl_alloc_rx_ring(struct iwl_softc *, struct iwl_rx_ring *);
int	iwl_rx_addbuf(struct iwl_softc *, int);
void	iwl_free_rx_ring(struct iwl_softc *, struct iwl_rx_ring *);
int	iwl_alloc_tx_ring(struct iwl_softc *, struct iwl_tx_ring *, int);
void	iwl_free_tx_ring(struct iwl_softc *, struct iwl_tx_ring *);
void	iwl_enable_rfkill_int(struct iwl_softc *);
int	iwl_check_rfkill(struct iwl_softc *);
int	iwl_prepare_card_hw(struct iwl_softc *);
int	iwl_start_hw(struct iwl_softc *);
void	iwl_stop_device(struct iwl_softc *);
int	iwl_load_ucode_wait_alive(struct iwl_softc *, enum iwl_ucode_type);
int	iwl_enable_txq(struct iwl_softc *, int, int, int, int, uint8_t,
	    uint16_t);
int	iwl_send_cmd(struct iwl_softc *, struct iwl_host_cmd *);
int	iwl_send_cmd_pdu(struct iwl_softc *, uint32_t, uint32_t, uint16_t,
	    const void *);
int	iwl_send_cmd_status(struct iwl_softc *, struct iwl_host_cmd *,
	    uint32_t *);
int	iwl_send_cmd_pdu_status(struct iwl_softc *, uint32_t, uint16_t,
	    const void *, uint32_t *);
void	iwl_free_resp(struct iwl_softc *, struct iwl_host_cmd *);
void	iwl_update_sched(struct iwl_softc *, int, int, uint8_t, uint16_t);
void	iwl_txq_advance(struct iwl_softc *, struct iwl_tx_ring *, int);
void	iwl_intr(void *);
void	iwl_nic_error(struct iwl_softc *);

/* iwlng_fw.c: firmware image, paging, PHY DB, NVM. */
int	iwl_read_firmware(struct iwl_softc *);
void	iwl_fw_info_free(struct iwl_fw_info *);
int	iwl_save_fw_paging(struct iwl_softc *, const struct iwl_fw_img *);
int	iwl_send_paging_cmd(struct iwl_softc *, const struct iwl_fw_img *);
void	iwl_free_fw_paging(struct iwl_softc *);
int	iwl_phy_db_set_section(struct iwl_softc *,
	    const struct iwl_calib_res_notif_phy_db *, size_t);
int	iwl_send_phy_db_data(struct iwl_softc *);
void	iwl_phy_db_free(struct iwl_softc *);
int	iwl_nvm_init(struct iwl_softc *);
uint8_t	iwl_fw_valid_tx_ant(struct iwl_softc *);
uint8_t	iwl_fw_valid_rx_ant(struct iwl_softc *);
void	iwl_getradiocaps(struct ieee80211com *, int, int *,
	    struct ieee80211_channel[]);
uint8_t	iwl_lookup_cmd_ver(struct iwl_softc *, uint8_t, uint8_t);

/* iwlng_mvm.c: firmware command helpers. */
int	iwl_send_tx_ant_cfg(struct iwl_softc *, uint8_t);
int	iwl_send_phy_cfg_cmd(struct iwl_softc *);
int	iwl_send_bt_init_conf(struct iwl_softc *);
int	iwl_send_soc_conf(struct iwl_softc *);
int	iwl_send_dqa_cmd(struct iwl_softc *);
int	iwl_add_aux_sta(struct iwl_softc *);
int	iwl_phy_ctxt_cmd(struct iwl_softc *, struct iwl_phy_ctxt *, uint8_t,
	    uint8_t, uint32_t, uint32_t);
int	iwl_phy_ctxt_update(struct iwl_softc *, struct iwl_phy_ctxt *,
	    struct ieee80211_channel *, uint8_t, uint8_t, uint8_t);
int	iwl_mac_ctxt_cmd(struct iwl_softc *, struct iwl_node *, uint32_t,
	    int);
int	iwl_binding_cmd(struct iwl_softc *, struct iwl_node *, uint32_t);
int	iwl_add_sta_cmd(struct iwl_softc *, struct iwl_node *, int);
int	iwl_sta_rx_agg(struct iwl_softc *, struct iwl_node *, uint8_t,
	    uint16_t, uint16_t, int, uint8_t *);
int	iwl_sta_tx_agg(struct iwl_softc *, struct iwl_node *, uint8_t,
	    uint16_t, int);
int	iwl_flush_sta(struct iwl_softc *, struct iwl_node *);
int	iwl_rm_sta_cmd(struct iwl_softc *, struct iwl_node *);
void	iwl_protect_session(struct iwl_softc *, struct iwl_node *, uint32_t,
	    uint32_t);
void	iwl_unprotect_session(struct iwl_softc *, struct iwl_node *);
int	iwl_power_update_device(struct iwl_softc *);
int	iwl_power_mac_update_mode(struct iwl_softc *, struct iwl_node *);
int	iwl_disable_beacon_filter(struct iwl_softc *);
int	iwl_sf_config(struct iwl_softc *, int);
int	iwl_send_update_mcc_cmd(struct iwl_softc *, const char *);
int	iwl_send_temp_report_ths_cmd(struct iwl_softc *);
int	iwl_config_ltr(struct iwl_softc *);
int	iwl_update_quotas(struct iwl_softc *, struct iwl_node *, int);
int	iwl_allow_mcast(struct iwl_softc *, struct iwl_node *);
int	iwl_config_umac_scan(struct iwl_softc *);
int	iwl_umac_scan(struct iwl_softc *, int);
int	iwl_umac_scan_abort(struct iwl_softc *);
void	iwl_setrates(struct iwl_softc *, struct iwl_node *);
int	iwl_fixed_mcs(const struct ieee80211_node *);
int	iwl_rate_n_flags_to_txrate(uint32_t, struct ieee80211_node_txrate *);
uint32_t iwl_valid_siso_ant_rate_mask(struct iwl_softc *);
int	iwl_mimo_enabled(struct iwl_softc *);

/* if_iwlng.c */
void	iwl_rx_pkt(struct iwl_softc *, struct iwl_rx_data *,
	    struct mbufq *);
void	iwl_cmd_done(struct iwl_softc *, int, int, int);

#endif /* _IF_IWLNGVAR_H_ */
