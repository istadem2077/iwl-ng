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
 * iwlng(4) firmware ("MVM") command helpers: PHY/MAC contexts, bindings,
 * stations, time events, power, smart FIFO, regulatory, scanning and the
 * link quality (rate) table.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/endian.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/mbuf.h>
#include <sys/mutex.h>
#include <sys/socket.h>
#include <sys/taskqueue.h>

#include <machine/bus.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>
#include <net80211/ieee80211_ht.h>
#include <net80211/ieee80211_radiotap.h>
#include <net80211/ieee80211_regdomain.h>

#include <dev/iwlng/if_iwlngreg.h>
#include <dev/iwlng/if_iwlngvar.h>

/* WME access category to firmware TX FIFO. */
static const uint8_t iwl_ac_to_tx_fifo[] = {
	IWL_TX_FIFO_BE,
	IWL_TX_FIFO_BK,
	IWL_TX_FIFO_VI,
	IWL_TX_FIFO_VO,
};

/*
 * Legacy rates (in 500 kb/s units) with their PLCP signals, in firmware
 * rate index order.
 */
static const struct iwl_rate {
	uint8_t		rate;
	uint8_t		plcp;
} iwl_rates[] = {
	{   2,	IWL_RATE_1M_PLCP  },
	{   4,	IWL_RATE_2M_PLCP  },
	{  11,	IWL_RATE_5M_PLCP  },
	{  22,	IWL_RATE_11M_PLCP },
	{  12,	IWL_RATE_6M_PLCP  },
	{  18,	IWL_RATE_9M_PLCP  },
	{  24,	IWL_RATE_12M_PLCP },
	{  36,	IWL_RATE_18M_PLCP },
	{  48,	IWL_RATE_24M_PLCP },
	{  72,	IWL_RATE_36M_PLCP },
	{  96,	IWL_RATE_48M_PLCP },
	{ 108,	IWL_RATE_54M_PLCP },
};
#define	IWL_RIDX_CCK	0
#define	IWL_RIDX_OFDM	4
#define	IWL_RIDX_MAX	(nitems(iwl_rates) - 1)
#define	IWL_RIDX_IS_CCK(_i_) ((_i_) < IWL_RIDX_OFDM)

static int
iwl_rate2ridx(uint8_t rate)
{
	int i;

	for (i = 0; i < nitems(iwl_rates); i++)
		if (iwl_rates[i].rate == rate)
			return (i);
	return (-1);
}

/*
 * Basic firmware configuration.
 */

int
iwl_send_tx_ant_cfg(struct iwl_softc *sc, uint8_t valid_tx_ant)
{
	struct iwl_tx_ant_cfg_cmd tx_ant_cmd = {
		.valid = htole32(valid_tx_ant),
	};

	return (iwl_send_cmd_pdu(sc, IWL_TX_ANT_CONFIGURATION_CMD,
	    0, sizeof(tx_ant_cmd), &tx_ant_cmd));
}

int
iwl_send_phy_cfg_cmd(struct iwl_softc *sc)
{
	struct iwl_phy_cfg_cmd phy_cfg_cmd;
	enum iwl_ucode_type ucode_type = sc->sc_uc_current;

	phy_cfg_cmd.phy_cfg = htole32(sc->sc_fw_phy_config |
	    sc->sc_extra_phy_config);
	phy_cfg_cmd.calib_control.event_trigger =
	    sc->sc_default_calib[ucode_type].event_trigger;
	phy_cfg_cmd.calib_control.flow_trigger =
	    sc->sc_default_calib[ucode_type].flow_trigger;

	return (iwl_send_cmd_pdu(sc, IWL_PHY_CONFIGURATION_CMD, 0,
	    sizeof(phy_cfg_cmd), &phy_cfg_cmd));
}

int
iwl_send_bt_init_conf(struct iwl_softc *sc)
{
	struct iwl_bt_coex_cmd bt_cmd;

	bt_cmd.mode = htole32(IWL_BT_COEX_WIFI);
	bt_cmd.enabled_modules = htole32(IWL_BT_COEX_HIGH_BAND_RET);

	return (iwl_send_cmd_pdu(sc, IWL_BT_CONFIG, 0, sizeof(bt_cmd),
	    &bt_cmd));
}

/* The 9560 is integrated (CNVi); tell the firmware the XTAL latency. */
int
iwl_send_soc_conf(struct iwl_softc *sc)
{
	struct iwl_soc_configuration_cmd cmd;
	uint32_t cmd_id, flags = 0;
	int error;

	memset(&cmd, 0, sizeof(cmd));

	if (!sc->sc_integrated)
		flags = IWL_SOC_CONFIG_CMD_FLAGS_DISCRETE;
	cmd.flags = htole32(flags);
	cmd.latency = htole32(sc->sc_xtal_latency);

	cmd_id = iwl_cmd_id(IWL_SOC_CONFIGURATION_CMD, IWL_SYSTEM_GROUP, 0);
	error = iwl_send_cmd_pdu(sc, cmd_id, 0, sizeof(cmd), &cmd);
	if (error != 0)
		device_printf(sc->sc_dev, "failed to set soc latency: %d\n",
		    error);
	return (error);
}

int
iwl_send_dqa_cmd(struct iwl_softc *sc)
{
	struct iwl_dqa_enable_cmd dqa_cmd = {
		.cmd_queue = htole32(IWL_DQA_CMD_QUEUE),
	};
	uint32_t cmd_id;

	cmd_id = iwl_cmd_id(IWL_DQA_ENABLE_CMD, IWL_DATA_PATH_GROUP, 0);
	return (iwl_send_cmd_pdu(sc, cmd_id, 0, sizeof(dqa_cmd), &dqa_cmd));
}

int
iwl_send_temp_report_ths_cmd(struct iwl_softc *sc)
{
	struct iwl_temp_report_ths_cmd cmd;
	int error;

	/*
	 * In order to give responsibility for critical-temperature-kill
	 * and TX backoff to FW we need to send an empty temperature
	 * reporting command at init time.
	 */
	memset(&cmd, 0, sizeof(cmd));

	error = iwl_send_cmd_pdu(sc,
	    iwl_cmd_id(IWL_TEMP_REPORTING_THRESHOLDS_CMD, IWL_PHY_OPS_GROUP, 0),
	    0, sizeof(cmd), &cmd);
	if (error != 0)
		device_printf(sc->sc_dev,
		    "TEMP_REPORT_THS_CMD command failed (error %d)\n", error);

	return (error);
}

int
iwl_config_ltr(struct iwl_softc *sc)
{
	struct iwl_ltr_config_cmd cmd = {
		.flags = htole32(IWL_LTR_CFG_FLAG_FEATURE_ENABLE),
	};

	if (!sc->sc_ltr_enabled)
		return (0);

	return (iwl_send_cmd_pdu(sc, IWL_LTR_CONFIG, 0, sizeof(cmd), &cmd));
}

/*
 * Location aware regulatory: ask the firmware to use the world domain
 * ("ZZ"); it will then follow the country advertised by nearby APs.
 */
int
iwl_send_update_mcc_cmd(struct iwl_softc *sc, const char *alpha2)
{
	struct iwl_mcc_update_cmd mcc_cmd;
	struct iwl_host_cmd hcmd = {
		.id = IWL_MCC_UPDATE_CMD,
		.flags = IWL_CMD_WANT_RESP,
		.resp_pkt_len = IWL_CMD_RESP_MAX,
		.data = { &mcc_cmd },
	};
	struct iwl_rx_packet *pkt;
	int error;

	if (!sc->sc_nvm.lar_enabled)
		return (0);

	memset(&mcc_cmd, 0, sizeof(mcc_cmd));
	mcc_cmd.mcc = htole16(alpha2[0] << 8 | alpha2[1]);
	if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_WIFI_MCC_UPDATE) ||
	    iwl_fw_has_capa(sc, IWL_UCODE_TLV_CAPA_LAR_MULTI_MCC))
		mcc_cmd.source_id = IWL_MCC_SOURCE_GET_CURRENT;
	else
		mcc_cmd.source_id = IWL_MCC_SOURCE_OLD_FW;

	if (iwl_fw_has_capa(sc, IWL_UCODE_TLV_CAPA_LAR_SUPPORT_V3))
		hcmd.len[0] = sizeof(struct iwl_mcc_update_cmd);
	else
		hcmd.len[0] = sizeof(struct iwl_mcc_update_cmd_v1);

	error = iwl_send_cmd(sc, &hcmd);
	if (error != 0)
		return (error);

	pkt = hcmd.resp_pkt;
	if (pkt == NULL || (pkt->hdr.flags & IWL_CMD_FAILED_MSK))
		error = EIO;

	iwl_free_resp(sc, &hcmd);
	return (error);
}

/*
 * Smart FIFO.
 */

/*
 * Aging and idle timeouts for the different possible scenarios
 * in default configuration
 */
static const uint32_t
iwl_sf_full_timeout_def[IWL_SF_NUM_SCENARIO][IWL_SF_NUM_TIMEOUT_TYPES] = {
	{
		htole32(IWL_SF_SINGLE_UNICAST_AGING_TIMER_DEF),
		htole32(IWL_SF_SINGLE_UNICAST_IDLE_TIMER_DEF)
	},
	{
		htole32(IWL_SF_AGG_UNICAST_AGING_TIMER_DEF),
		htole32(IWL_SF_AGG_UNICAST_IDLE_TIMER_DEF)
	},
	{
		htole32(IWL_SF_MCAST_AGING_TIMER_DEF),
		htole32(IWL_SF_MCAST_IDLE_TIMER_DEF)
	},
	{
		htole32(IWL_SF_BA_AGING_TIMER_DEF),
		htole32(IWL_SF_BA_IDLE_TIMER_DEF)
	},
	{
		htole32(IWL_SF_TX_RE_AGING_TIMER_DEF),
		htole32(IWL_SF_TX_RE_IDLE_TIMER_DEF)
	},
};

/*
 * Aging and idle timeouts for the different possible scenarios
 * in single BSS MAC configuration.
 */
static const uint32_t
iwl_sf_full_timeout[IWL_SF_NUM_SCENARIO][IWL_SF_NUM_TIMEOUT_TYPES] = {
	{
		htole32(IWL_SF_SINGLE_UNICAST_AGING_TIMER),
		htole32(IWL_SF_SINGLE_UNICAST_IDLE_TIMER)
	},
	{
		htole32(IWL_SF_AGG_UNICAST_AGING_TIMER),
		htole32(IWL_SF_AGG_UNICAST_IDLE_TIMER)
	},
	{
		htole32(IWL_SF_MCAST_AGING_TIMER),
		htole32(IWL_SF_MCAST_IDLE_TIMER)
	},
	{
		htole32(IWL_SF_BA_AGING_TIMER),
		htole32(IWL_SF_BA_IDLE_TIMER)
	},
	{
		htole32(IWL_SF_TX_RE_AGING_TIMER),
		htole32(IWL_SF_TX_RE_IDLE_TIMER)
	},
};

static void
iwl_fill_sf_command(struct iwl_softc *sc, struct iwl_sf_cfg_cmd *sf_cmd,
    struct ieee80211_node *ni)
{
	int i, j, watermark;

	sf_cmd->watermark[IWL_SF_LONG_DELAY_ON] = htole32(IWL_SF_W_MARK_SCAN);

	/*
	 * If we are in association flow - check antenna configuration
	 * capabilities of the AP station, and choose the watermark accordingly.
	 */
	if (ni != NULL) {
		if (ni->ni_flags & IEEE80211_NODE_HT) {
			if (ni->ni_htrates.rs_nrates > 8)
				watermark = IWL_SF_W_MARK_MIMO2;
			else
				watermark = IWL_SF_W_MARK_SISO;
		} else {
			watermark = IWL_SF_W_MARK_LEGACY;
		}
	/* default watermark value for unassociated mode. */
	} else {
		watermark = IWL_SF_W_MARK_MIMO2;
	}
	sf_cmd->watermark[IWL_SF_FULL_ON] = htole32(watermark);

	for (i = 0; i < IWL_SF_NUM_SCENARIO; i++) {
		for (j = 0; j < IWL_SF_NUM_TIMEOUT_TYPES; j++) {
			sf_cmd->long_delay_timeouts[i][j] =
			    htole32(IWL_SF_LONG_DELAY_AGING_TIMER);
		}
	}

	if (ni != NULL) {
		memcpy(sf_cmd->full_on_timeouts, iwl_sf_full_timeout,
		    sizeof(iwl_sf_full_timeout));
	} else {
		memcpy(sf_cmd->full_on_timeouts, iwl_sf_full_timeout_def,
		    sizeof(iwl_sf_full_timeout_def));
	}
}

int
iwl_sf_config(struct iwl_softc *sc, int new_state)
{
	struct ieee80211com *ic = &sc->sc_ic;
	struct ieee80211vap *vap = TAILQ_FIRST(&ic->ic_vaps);
	struct iwl_sf_cfg_cmd sf_cmd = {
		.state = htole32(new_state),
	};
	int error;

	switch (new_state) {
	case IWL_SF_UNINIT:
	case IWL_SF_INIT_OFF:
		iwl_fill_sf_command(sc, &sf_cmd, NULL);
		break;
	case IWL_SF_FULL_ON:
		if (vap == NULL || vap->iv_bss == NULL)
			return (EINVAL);
		iwl_fill_sf_command(sc, &sf_cmd, vap->iv_bss);
		break;
	default:
		return (EINVAL);
	}

	error = iwl_send_cmd_pdu(sc, IWL_REPLY_SF_CFG_CMD, IWL_CMD_ASYNC,
	    sizeof(sf_cmd), &sf_cmd);
	if (error == 0)
		sc->sc_sf_state = new_state;
	return (error);
}

/*
 * Power management.  The device is allowed to save power while idle, but
 * 802.11 power save (PS-Poll / U-APSD) is not used.
 */

#define	IWL_POWER_KEEP_ALIVE_PERIOD_SEC	25

int
iwl_power_update_device(struct iwl_softc *sc)
{
	struct iwl_device_power_cmd cmd = {
		.flags = htole16(IWL_DEVICE_POWER_FLAGS_POWER_SAVE_ENA_MSK),
	};

	return (iwl_send_cmd_pdu(sc, IWL_POWER_TABLE_CMD, 0, sizeof(cmd),
	    &cmd));
}

int
iwl_power_mac_update_mode(struct iwl_softc *sc, struct iwl_node *in)
{
	struct ieee80211_node *ni = &in->in_ni;
	struct iwl_mac_power_cmd cmd;
	int dtim_period, dtim_msec, keep_alive;

	memset(&cmd, 0, sizeof(cmd));
	cmd.id_and_color = htole32(IWL_FW_CMD_ID_AND_COLOR(in->in_id,
	    in->in_color));

	dtim_period = ni->ni_dtim_period ? ni->ni_dtim_period : 1;
	/*
	 * Regardless of power management state the driver must set
	 * keep alive period. FW will use it for sending keep alive NDPs
	 * immediately after association. Check that keep alive period
	 * is at least 3 * DTIM.
	 */
	dtim_msec = dtim_period * ni->ni_intval;
	keep_alive = MAX(3 * dtim_msec, 1000 * IWL_POWER_KEEP_ALIVE_PERIOD_SEC);
	keep_alive = roundup(keep_alive, 1000) / 1000;
	cmd.keep_alive_seconds = htole16(keep_alive);
	cmd.flags = htole16(IWL_POWER_FLAGS_POWER_SAVE_ENA_MSK);

	return (iwl_send_cmd_pdu(sc, IWL_MAC_PM_POWER_TABLE, 0, sizeof(cmd),
	    &cmd));
}

int
iwl_disable_beacon_filter(struct iwl_softc *sc)
{
	struct iwl_beacon_filter_cmd cmd;

	memset(&cmd, 0, sizeof(cmd));
	return (iwl_send_cmd_pdu(sc, IWL_REPLY_BEACON_FILTERING_CMD, 0,
	    sizeof(cmd), &cmd));
}

/*
 * PHY contexts.
 */

static void
iwl_phy_ctxt_chan(struct iwl_softc *sc, struct ieee80211_channel *chan,
    uint8_t sco, uint8_t *band, uint8_t *width, uint8_t *ctrl_pos)
{
	*band = IEEE80211_IS_CHAN_2GHZ(chan) ? IWL_PHY_BAND_24 : IWL_PHY_BAND_5;
	if (IEEE80211_IS_CHAN_HT40(chan) &&
	    sco == IEEE80211_HTINFO_2NDCHAN_ABOVE) {
		*ctrl_pos = IWL_PHY_VHT_CTRL_POS_1_BELOW;
		*width = IWL_PHY_VHT_CHANNEL_MODE40;
	} else if (IEEE80211_IS_CHAN_HT40(chan) &&
	    sco == IEEE80211_HTINFO_2NDCHAN_BELOW) {
		*ctrl_pos = IWL_PHY_VHT_CTRL_POS_1_ABOVE;
		*width = IWL_PHY_VHT_CHANNEL_MODE40;
	} else {
		*width = IWL_PHY_VHT_CHANNEL_MODE20;
		*ctrl_pos = IWL_PHY_VHT_CTRL_POS_1_BELOW;
	}
}

int
iwl_phy_ctxt_cmd(struct iwl_softc *sc, struct iwl_phy_ctxt *ctxt,
    uint8_t chains_static, uint8_t chains_dynamic, uint32_t action,
    uint32_t apply_time)
{
	struct ieee80211com *ic = &sc->sc_ic;
	struct ieee80211_channel *chan = ctxt->channel;
	uint32_t rxchain, txchain;
	uint8_t band, width, ctrl_pos;

	iwl_phy_ctxt_chan(sc, chan, ctxt->sco, &band, &width, &ctrl_pos);

	rxchain = htole32(iwl_fw_valid_rx_ant(sc) << IWL_PHY_RX_CHAIN_VALID_POS);
	rxchain |= htole32(chains_static << IWL_PHY_RX_CHAIN_CNT_POS);
	rxchain |= htole32(chains_dynamic << IWL_PHY_RX_CHAIN_MIMO_CNT_POS);
	txchain = htole32(iwl_fw_valid_tx_ant(sc));

	/*
	 * With "ultra high band" support the firmware expects a 32-bit
	 * channel number in the channel info.
	 */
	if (iwl_fw_has_capa(sc, IWL_UCODE_TLV_CAPA_ULTRA_HB_CHANNELS)) {
		struct iwl_phy_context_cmd_uhb cmd;

		memset(&cmd, 0, sizeof(cmd));
		cmd.id_and_color = htole32(IWL_FW_CMD_ID_AND_COLOR(ctxt->id,
		    ctxt->color));
		cmd.action = htole32(action);
		cmd.apply_time = htole32(apply_time);
		cmd.ci.band = band;
		cmd.ci.channel = htole32(ieee80211_chan2ieee(ic, chan));
		cmd.ci.width = width;
		cmd.ci.ctrl_pos = ctrl_pos;
		cmd.rxchain_info = rxchain;
		cmd.txchain_info = txchain;
		return (iwl_send_cmd_pdu(sc, IWL_PHY_CONTEXT_CMD, 0,
		    sizeof(cmd), &cmd));
	} else {
		struct iwl_phy_context_cmd cmd;

		memset(&cmd, 0, sizeof(cmd));
		cmd.id_and_color = htole32(IWL_FW_CMD_ID_AND_COLOR(ctxt->id,
		    ctxt->color));
		cmd.action = htole32(action);
		cmd.apply_time = htole32(apply_time);
		cmd.ci.band = band;
		cmd.ci.channel = ieee80211_chan2ieee(ic, chan);
		cmd.ci.width = width;
		cmd.ci.ctrl_pos = ctrl_pos;
		cmd.rxchain_info = rxchain;
		cmd.txchain_info = txchain;
		return (iwl_send_cmd_pdu(sc, IWL_PHY_CONTEXT_CMD, 0,
		    sizeof(cmd), &cmd));
	}
}

int
iwl_phy_ctxt_update(struct iwl_softc *sc, struct iwl_phy_ctxt *phyctxt,
    struct ieee80211_channel *chan, uint8_t chains_static,
    uint8_t chains_dynamic, uint8_t sco)
{
	uint8_t old_sco = phyctxt->sco;
	struct ieee80211_channel *old_chan = phyctxt->channel;
	int error;

	phyctxt->channel = chan;
	phyctxt->sco = sco;
	error = iwl_phy_ctxt_cmd(sc, phyctxt, chains_static, chains_dynamic,
	    IWL_FW_CTXT_ACTION_MODIFY, 0);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not update PHY context (error %d)\n", error);
		phyctxt->channel = old_chan;
		phyctxt->sco = old_sco;
	}
	return (error);
}

/*
 * MAC context.
 */

static uint8_t
iwl_ridx2rate(const struct ieee80211_rateset *rs, int ridx)
{
	int i;
	uint8_t rval;

	for (i = 0; i < rs->rs_nrates; i++) {
		rval = (rs->rs_rates[i] & IEEE80211_RATE_VAL);
		if (rval == iwl_rates[ridx].rate)
			return (rs->rs_rates[i]);
	}

	return (0);
}

static void
iwl_ack_rates(struct iwl_softc *sc, struct iwl_node *in, int *cck_rates,
    int *ofdm_rates)
{
	struct ieee80211_node *ni = &in->in_ni;
	struct ieee80211_rateset *rs = &ni->ni_rates;
	int lowest_present_ofdm = -1;
	int lowest_present_cck = -1;
	uint8_t cck = 0;
	uint8_t ofdm = 0;
	int i;

	if (ni->ni_chan == IEEE80211_CHAN_ANYC ||
	    IEEE80211_IS_CHAN_2GHZ(ni->ni_chan)) {
		for (i = IWL_FIRST_CCK_RATE; i < IWL_FIRST_OFDM_RATE; i++) {
			if ((iwl_ridx2rate(rs, i) & IEEE80211_RATE_BASIC) == 0)
				continue;
			cck |= (1 << i);
			if (lowest_present_cck == -1 || lowest_present_cck > i)
				lowest_present_cck = i;
		}
	}
	for (i = IWL_FIRST_OFDM_RATE; i <= IWL_LAST_NON_HT_RATE; i++) {
		if ((iwl_ridx2rate(rs, i) & IEEE80211_RATE_BASIC) == 0)
			continue;
		ofdm |= (1 << (i - IWL_FIRST_OFDM_RATE));
		if (lowest_present_ofdm == -1 || lowest_present_ofdm > i)
			lowest_present_ofdm = i;
	}

	/*
	 * Now we've got the basic rates as bitmaps in the ofdm and cck
	 * variables. This isn't sufficient though, as there might not
	 * be all the right rates in the bitmap. E.g. if the only basic
	 * rates are 5.5 Mbps and 11 Mbps, we still need to add 1 Mbps
	 * and 6 Mbps because the 802.11-2007 standard says in 9.6:
	 *
	 *    [...] a STA responding to a received frame shall transmit
	 *    its Control Response frame [...] at the highest rate in the
	 *    BSSBasicRateSet parameter that is less than or equal to the
	 *    rate of the immediately previous frame in the frame exchange
	 *    sequence ([...]) and that is of the same modulation class
	 *    ([...]) as the received frame. If no rate contained in the
	 *    BSSBasicRateSet parameter meets these conditions, then the
	 *    control frame sent in response to a received frame shall be
	 *    transmitted at the highest mandatory rate of the PHY that is
	 *    less than or equal to the rate of the received frame, and
	 *    that is of the same modulation class as the received frame.
	 *
	 * As a consequence, we need to add all mandatory rates that are
	 * lower than all of the basic rates to these bitmaps.
	 */

	if (IWL_RATE_24M_INDEX < lowest_present_ofdm)
		ofdm |= IWL_RATE_BIT_MSK(24) >> IWL_FIRST_OFDM_RATE;
	if (IWL_RATE_12M_INDEX < lowest_present_ofdm)
		ofdm |= IWL_RATE_BIT_MSK(12) >> IWL_FIRST_OFDM_RATE;
	/* 6M already there or needed so always add */
	ofdm |= IWL_RATE_BIT_MSK(6) >> IWL_FIRST_OFDM_RATE;

	/*
	 * CCK is a bit more complex with DSSS vs. HR/DSSS vs. ERP.
	 * Note, however:
	 *  - if no CCK rates are basic, it must be ERP since there must
	 *    be some basic rates at all, so they're OFDM => ERP PHY
	 *    (or we're in 5 GHz, and the cck bitmap will never be used)
	 *  - if 11M is a basic rate, it must be ERP as well, so add 5.5M
	 *  - if 5.5M is basic, 1M and 2M are mandatory
	 *  - if 2M is basic, 1M is mandatory
	 *  - if 1M is basic, that's the only valid ACK rate.
	 * As a consequence, it's not as complicated as it sounds, just add
	 * any lower rates to the ACK rate bitmap.
	 */
	if (IWL_RATE_11M_INDEX < lowest_present_cck)
		cck |= IWL_RATE_BIT_MSK(11) >> IWL_FIRST_CCK_RATE;
	if (IWL_RATE_5M_INDEX < lowest_present_cck)
		cck |= IWL_RATE_BIT_MSK(5) >> IWL_FIRST_CCK_RATE;
	if (IWL_RATE_2M_INDEX < lowest_present_cck)
		cck |= IWL_RATE_BIT_MSK(2) >> IWL_FIRST_CCK_RATE;
	/* 1M already there or needed so always add */
	cck |= IWL_RATE_BIT_MSK(1) >> IWL_FIRST_CCK_RATE;

	*cck_rates = cck;
	*ofdm_rates = ofdm;
}

/*
 * Rate index of the lowest basic rate of the BSS, the equivalent of
 * OpenBSD ieee80211_min_basic_rate().  Every station of the BSS can
 * receive it, so it is the floor of the LQ retry table.  As in
 * iwl_ack_rates(), CCK rates count only on 2 GHz.  A BSS without basic
 * rates falls back to 1 Mbit/s on 2 GHz and 6 Mbit/s on 5 GHz.
 */
static int
iwl_min_basic_ridx(const struct ieee80211_node *ni)
{
	const struct ieee80211_rateset *rs = &ni->ni_rates;
	int is2ghz, ridx, ridx_min = -1;

	is2ghz = (ni->ni_chan == IEEE80211_CHAN_ANYC ||
	    IEEE80211_IS_CHAN_2GHZ(ni->ni_chan));
	for (ridx = is2ghz ? IWL_RIDX_CCK : IWL_RIDX_OFDM;
	    ridx <= IWL_LAST_NON_HT_RATE; ridx++) {
		if ((iwl_ridx2rate(rs, ridx) & IEEE80211_RATE_BASIC) == 0)
			continue;
		if (ridx_min == -1 ||
		    iwl_rates[ridx].rate < iwl_rates[ridx_min].rate)
			ridx_min = ridx;
	}
	if (ridx_min == -1)
		ridx_min = is2ghz ? IWL_RIDX_CCK : IWL_RIDX_OFDM;
	return (ridx_min);
}

/* Reciprocal of a beacon interval, as expected by the firmware. */
static uint32_t
iwl_reciprocal(uint32_t v)
{
	if (v == 0)
		return (0);
	return (0xFFFFFFFF / v);
}

#define	IWL_EXP2(x)	((1 << (x)) - 1)	/* CWmin = 2^ECWmin - 1 */

int
iwl_mac_ctxt_cmd(struct iwl_softc *sc, struct iwl_node *in, uint32_t action,
    int assoc)
{
	struct ieee80211com *ic = &sc->sc_ic;
	struct ieee80211_node *ni = &in->in_ni;
	struct ieee80211vap *vap = ni->ni_vap;
	struct chanAccParams chp;
	struct iwl_mac_ctx_cmd cmd;
	int cck_ack_rates, ofdm_ack_rates;
	int i;

	memset(&cmd, 0, sizeof(cmd));

	cmd.id_and_color = htole32(IWL_FW_CMD_ID_AND_COLOR(in->in_id,
	    in->in_color));
	cmd.action = htole32(action);

	cmd.mac_type = htole32(IWL_FW_MAC_TYPE_BSS_STA);
	cmd.tsf_id = htole32(IWL_TSF_ID_A);

	IEEE80211_ADDR_COPY(cmd.node_addr, vap->iv_myaddr);
	IEEE80211_ADDR_COPY(cmd.bssid_addr, ni->ni_bssid);

	iwl_ack_rates(sc, in, &cck_ack_rates, &ofdm_ack_rates);
	cmd.cck_rates = htole32(cck_ack_rates);
	cmd.ofdm_rates = htole32(ofdm_ack_rates);

	cmd.cck_short_preamble = htole32((ic->ic_flags &
	    IEEE80211_F_SHPREAMBLE) ? IWL_MAC_FLG_SHORT_PREAMBLE : 0);
	cmd.short_slot = htole32((ic->ic_flags & IEEE80211_F_SHSLOT) ?
	    IWL_MAC_FLG_SHORT_SLOT : 0);

	ieee80211_wme_vap_getparams(vap, &chp);
	for (i = 0; i < WME_NUM_AC; i++) {
		const struct wmeParams *ac = &chp.cap_wmeParams[i];
		int txf = iwl_ac_to_tx_fifo[i];

		cmd.ac[txf].cw_min = htole16(IWL_EXP2(ac->wmep_logcwmin));
		cmd.ac[txf].cw_max = htole16(IWL_EXP2(ac->wmep_logcwmax));
		cmd.ac[txf].aifsn = ac->wmep_aifsn;
		cmd.ac[txf].fifos_mask = (1 << txf);
		cmd.ac[txf].edca_txop =
		    htole16(IEEE80211_TXOP_TO_US(ac->wmep_txopLimit));
	}
	if (ni->ni_flags & IEEE80211_NODE_QOS)
		cmd.qos_flags |= htole32(IWL_MAC_QOS_FLG_UPDATE_EDCA);

	if (ni->ni_flags & IEEE80211_NODE_HT) {
		switch (vap->iv_curhtprotmode & IEEE80211_HTINFO_OPMODE) {
		case IEEE80211_HTINFO_OPMODE_PURE:
			break;
		case IEEE80211_HTINFO_OPMODE_PROTOPT:
		case IEEE80211_HTINFO_OPMODE_MIXED:
			cmd.protection_flags |=
			    htole32(IWL_MAC_PROT_FLG_HT_PROT |
			    IWL_MAC_PROT_FLG_FAT_PROT);
			break;
		case IEEE80211_HTINFO_OPMODE_HT20PR:
			if (in->in_phyctxt != NULL &&
			    in->in_phyctxt->sco != IEEE80211_HTINFO_2NDCHAN_NONE)
				cmd.protection_flags |=
				    htole32(IWL_MAC_PROT_FLG_HT_PROT |
				    IWL_MAC_PROT_FLG_FAT_PROT);
			break;
		}
		cmd.qos_flags |= htole32(IWL_MAC_QOS_FLG_TGN);
	}
	if (ic->ic_flags & IEEE80211_F_USEPROT)
		cmd.protection_flags |= htole32(IWL_MAC_PROT_FLG_TGG_PROTECT);

	cmd.filter_flags = htole32(IWL_MAC_FILTER_ACCEPT_GRP);

	if (!assoc || ni->ni_associd == 0 || vap->iv_dtim_period == 0) {
		/*
		 * Allow beacons to pass through as long as we are not
		 * associated or we do not have dtim period information.
		 */
		cmd.filter_flags |= htole32(IWL_MAC_FILTER_IN_BEACON);
	} else {
		struct iwl_mac_data_sta *sta = &cmd.sta;
		uint32_t dtim_off;
		uint64_t tsf;

		dtim_off = vap->iv_dtim_count * ni->ni_intval *
		    IEEE80211_DUR_TU;
		tsf = le64toh(ni->ni_tstamp.tsf);

		sta->is_assoc = htole32(1);
		sta->dtim_time = htole32((uint32_t)tsf + dtim_off);
		sta->dtim_tsf = htole64(tsf + dtim_off);
		sta->bi = htole32(ni->ni_intval);
		sta->bi_reciprocal = htole32(iwl_reciprocal(ni->ni_intval));
		sta->dtim_interval = htole32(ni->ni_intval *
		    vap->iv_dtim_period);
		sta->dtim_reciprocal = htole32(iwl_reciprocal(ni->ni_intval *
		    vap->iv_dtim_period));
		sta->listen_interval = htole32(10);
		sta->assoc_id = htole32(IEEE80211_AID(ni->ni_associd));
	}

	return (iwl_send_cmd_pdu(sc, IWL_MAC_CONTEXT_CMD, 0, sizeof(cmd),
	    &cmd));
}

#undef IWL_EXP2

int
iwl_binding_cmd(struct iwl_softc *sc, struct iwl_node *in, uint32_t action)
{
	struct iwl_binding_cmd_v1 cmd;
	struct iwl_phy_ctxt *phyctxt = in->in_phyctxt;
	uint32_t mac_id = IWL_FW_CMD_ID_AND_COLOR(in->in_id, in->in_color);
	uint32_t status;
	int i, error;

	if (phyctxt == NULL)
		return (EINVAL);

	memset(&cmd, 0, sizeof(cmd));

	cmd.id_and_color =
	    htole32(IWL_FW_CMD_ID_AND_COLOR(phyctxt->id, phyctxt->color));
	cmd.action = htole32(action);
	cmd.phy = htole32(IWL_FW_CMD_ID_AND_COLOR(phyctxt->id, phyctxt->color));

	cmd.macs[0] = htole32(mac_id);
	for (i = 1; i < IWL_MAX_MACS_IN_BINDING; i++)
		cmd.macs[i] = htole32(IWL_FW_CTXT_INVALID);

	status = 0;
	error = iwl_send_cmd_pdu_status(sc, IWL_BINDING_CONTEXT_CMD,
	    sizeof(cmd), &cmd, &status);
	if (error == 0 && status != 0)
		error = EIO;

	return (error);
}

int
iwl_update_quotas(struct iwl_softc *sc, struct iwl_node *in, int running)
{
	struct iwl_time_quota_cmd cmd;
	int i;

	/* Firmware with dynamic quota support handles this itself. */
	if (iwl_fw_has_capa(sc, IWL_UCODE_TLV_CAPA_DYNAMIC_QUOTA))
		return (0);

	memset(&cmd, 0, sizeof(cmd));
	for (i = 0; i < IWL_MAX_BINDINGS; i++)
		cmd.quotas[i].id_and_color = htole32(IWL_FW_CTXT_INVALID);

	if (in != NULL && in->in_phyctxt != NULL) {
		/* A single MAC bound to a single PHY gets all airtime. */
		cmd.quotas[0].id_and_color = htole32(IWL_FW_CMD_ID_AND_COLOR(
		    in->in_phyctxt->id, in->in_phyctxt->color));
		cmd.quotas[0].quota = htole32(running ? IWL_MAX_QUOTA : 0);
		cmd.quotas[0].max_duration = htole32(0);
	}

	if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_QUOTA_LOW_LATENCY))
		return (iwl_send_cmd_pdu(sc, IWL_TIME_QUOTA_CMD, 0,
		    sizeof(cmd), &cmd));
	else {
		struct iwl_time_quota_cmd_v1 cmd_v1;

		memset(&cmd_v1, 0, sizeof(cmd_v1));
		for (i = 0; i < IWL_MAX_BINDINGS; i++) {
			cmd_v1.quotas[i].id_and_color =
			    cmd.quotas[i].id_and_color;
			cmd_v1.quotas[i].quota = cmd.quotas[i].quota;
			cmd_v1.quotas[i].max_duration =
			    cmd.quotas[i].max_duration;
		}
		return (iwl_send_cmd_pdu(sc, IWL_TIME_QUOTA_CMD, 0,
		    sizeof(cmd_v1), &cmd_v1));
	}
}

int
iwl_allow_mcast(struct iwl_softc *sc, struct iwl_node *in)
{
	struct iwl_mcast_filter_cmd *cmd;
	size_t size;
	int error;

	size = roundup(sizeof(*cmd), 4);
	cmd = malloc(size, M_DEVBUF, M_NOWAIT | M_ZERO);
	if (cmd == NULL)
		return (ENOMEM);
	cmd->filter_own = 1;
	cmd->port_id = 0;
	cmd->count = 0;
	cmd->pass_all = 1;
	IEEE80211_ADDR_COPY(cmd->bssid, in->in_ni.ni_bssid);

	error = iwl_send_cmd_pdu(sc, IWL_MCAST_FILTER_CMD, 0, size, cmd);
	free(cmd, M_DEVBUF);
	return (error);
}

/*
 * Stations.
 */

int
iwl_add_sta_cmd(struct iwl_softc *sc, struct iwl_node *in, int update)
{
	struct ieee80211_node *ni = &in->in_ni;
	struct iwl_add_sta_cmd add_sta_cmd;
	uint32_t status, aggsize;
	const uint32_t max_aggsize = (IWL_STA_FLG_MAX_AGG_SIZE_64K >>
	    IWL_STA_FLG_MAX_AGG_SIZE_SHIFT);
	size_t cmdsize;
	int error, ac;

	memset(&add_sta_cmd, 0, sizeof(add_sta_cmd));

	add_sta_cmd.sta_id = IWL_STATION_ID;
	if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_STA_TYPE))
		add_sta_cmd.station_type = IWL_STA_LINK;
	add_sta_cmd.mac_id_n_color =
	    htole32(IWL_FW_CMD_ID_AND_COLOR(in->in_id, in->in_color));

	/*
	 * An update keeps the aggregation queues and TIDs that
	 * iwl_sta_tx_agg() set up; a new station starts without them.
	 */
	if (!update) {
		in->tfd_queue_msk = 0;
		for (ac = 0; ac < WME_NUM_AC; ac++)
			in->tfd_queue_msk |=
			    (1 << (IWL_DQA_MIN_MGMT_QUEUE + ac));
		IEEE80211_ADDR_COPY(&add_sta_cmd.addr, ni->ni_bssid);
	}
	add_sta_cmd.add_modify = update ? 1 : 0;
	add_sta_cmd.station_flags_msk |=
	    htole32(IWL_STA_FLG_FAT_EN_MSK | IWL_STA_FLG_MIMO_EN_MSK);
	if (update) {
		add_sta_cmd.modify_mask |= (IWL_STA_MODIFY_QUEUES |
		    IWL_STA_MODIFY_TID_DISABLE_TX);
	}
	add_sta_cmd.tid_disable_tx = htole16(in->tid_disable_ampdu);
	add_sta_cmd.tfd_queue_msk = htole32(in->tfd_queue_msk);

	if (ni->ni_flags & IEEE80211_NODE_HT) {
		add_sta_cmd.station_flags_msk |=
		    htole32(IWL_STA_FLG_MAX_AGG_SIZE_MSK |
		    IWL_STA_FLG_AGG_MPDU_DENS_MSK);

		if (iwl_mimo_enabled(sc) && ni->ni_htrates.rs_nrates > 8)
			add_sta_cmd.station_flags |=
			    htole32(IWL_STA_FLG_MIMO_EN_MIMO2);

		if (in->in_phyctxt != NULL &&
		    in->in_phyctxt->sco != IEEE80211_HTINFO_2NDCHAN_NONE)
			add_sta_cmd.station_flags |=
			    htole32(IWL_STA_FLG_FAT_EN_40MHZ);

		aggsize = _IEEE80211_MASKSHIFT(ni->ni_htparam,
		    IEEE80211_HTCAP_MAXRXAMPDU);
		if (aggsize > max_aggsize)
			aggsize = max_aggsize;
		add_sta_cmd.station_flags |= htole32((aggsize <<
		    IWL_STA_FLG_MAX_AGG_SIZE_SHIFT) &
		    IWL_STA_FLG_MAX_AGG_SIZE_MSK);

		switch (_IEEE80211_MASKSHIFT(ni->ni_htparam,
		    IEEE80211_HTCAP_MPDUDENSITY)) {
		case IEEE80211_HTCAP_MPDUDENSITY_2:
			add_sta_cmd.station_flags |=
			    htole32(IWL_STA_FLG_AGG_MPDU_DENS_2US);
			break;
		case IEEE80211_HTCAP_MPDUDENSITY_4:
			add_sta_cmd.station_flags |=
			    htole32(IWL_STA_FLG_AGG_MPDU_DENS_4US);
			break;
		case IEEE80211_HTCAP_MPDUDENSITY_8:
			add_sta_cmd.station_flags |=
			    htole32(IWL_STA_FLG_AGG_MPDU_DENS_8US);
			break;
		case IEEE80211_HTCAP_MPDUDENSITY_16:
			add_sta_cmd.station_flags |=
			    htole32(IWL_STA_FLG_AGG_MPDU_DENS_16US);
			break;
		default:
			break;
		}
	}

	status = IWL_ADD_STA_SUCCESS;
	if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_STA_TYPE))
		cmdsize = sizeof(add_sta_cmd);
	else
		cmdsize = sizeof(struct iwl_add_sta_cmd_v7);
	error = iwl_send_cmd_pdu_status(sc, IWL_ADD_STA, cmdsize,
	    &add_sta_cmd, &status);
	if (error == 0 &&
	    (status & IWL_ADD_STA_STATUS_MASK) != IWL_ADD_STA_SUCCESS)
		error = EIO;

	return (error);
}

int
iwl_add_aux_sta(struct iwl_softc *sc)
{
	struct iwl_add_sta_cmd cmd;
	uint32_t status;
	size_t cmdsize;
	int error, qid;

	qid = IWL_DQA_AUX_QUEUE;
	error = iwl_enable_txq(sc, IWL_AUX_STA_ID, qid, IWL_TX_FIFO_MCAST, 0,
	    IWL_MAX_TID_COUNT, 0);
	if (error != 0)
		return (error);

	memset(&cmd, 0, sizeof(cmd));
	cmd.sta_id = IWL_AUX_STA_ID;
	if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_STA_TYPE))
		cmd.station_type = IWL_STA_AUX_ACTIVITY;
	cmd.mac_id_n_color =
	    htole32(IWL_FW_CMD_ID_AND_COLOR(IWL_MAC_INDEX_AUX, 0));
	cmd.tfd_queue_msk = htole32(1 << qid);
	cmd.tid_disable_tx = htole16(0xffff);

	status = IWL_ADD_STA_SUCCESS;
	if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_STA_TYPE))
		cmdsize = sizeof(cmd);
	else
		cmdsize = sizeof(struct iwl_add_sta_cmd_v7);
	error = iwl_send_cmd_pdu_status(sc, IWL_ADD_STA, cmdsize, &cmd,
	    &status);
	if (error == 0 &&
	    (status & IWL_ADD_STA_STATUS_MASK) != IWL_ADD_STA_SUCCESS)
		error = EIO;

	return (error);
}

/*
 * Tell the firmware about an RX block ack agreement (it then sends the
 * block acks); reordering itself is left to net80211.  On a successful
 * start the BAID the firmware assigned is only logged.
 */
int
iwl_sta_rx_agg(struct iwl_softc *sc, struct iwl_node *in, uint8_t tid,
    uint16_t ssn, uint16_t winsize, int start)
{
	struct iwl_add_sta_cmd cmd;
	uint32_t status;
	size_t cmdsize;
	int error;

	memset(&cmd, 0, sizeof(cmd));

	cmd.sta_id = IWL_STATION_ID;
	cmd.mac_id_n_color =
	    htole32(IWL_FW_CMD_ID_AND_COLOR(in->in_id, in->in_color));
	cmd.add_modify = IWL_STA_MODE_MODIFY;

	if (start) {
		cmd.add_immediate_ba_tid = (uint8_t)tid;
		cmd.add_immediate_ba_ssn = htole16(ssn);
		cmd.rx_ba_window = htole16(winsize);
	} else {
		cmd.remove_immediate_ba_tid = (uint8_t)tid;
	}
	cmd.modify_mask = start ? IWL_STA_MODIFY_ADD_BA_TID :
	    IWL_STA_MODIFY_REMOVE_BA_TID;

	status = IWL_ADD_STA_SUCCESS;
	if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_STA_TYPE))
		cmdsize = sizeof(cmd);
	else
		cmdsize = sizeof(struct iwl_add_sta_cmd_v7);
	error = iwl_send_cmd_pdu_status(sc, IWL_ADD_STA, cmdsize, &cmd,
	    &status);
	if (error == 0 &&
	    (status & IWL_ADD_STA_STATUS_MASK) != IWL_ADD_STA_SUCCESS)
		error = EIO;
	if (error == 0 && start && !(status & IWL_ADD_STA_BAID_VALID_MASK))
		error = EIO;

	if (error == 0) {
		if (start) {
			sc->sc_rx_ba_sessions++;
			IWL_DPRINTF(sc, IWL_DEBUG_CMD,
			    "RX BA TID %d: BAID %d\n", tid,
			    (status & IWL_ADD_STA_BAID_MASK) >>
			    IWL_ADD_STA_BAID_SHIFT);
		} else if (sc->sc_rx_ba_sessions > 0)
			sc->sc_rx_ba_sessions--;
	}
	return (error);
}

static int
iwl_drain_sta(struct iwl_softc *sc, struct iwl_node *in, int drain)
{
	struct iwl_add_sta_cmd cmd;
	uint32_t status;
	size_t cmdsize;
	int error;

	memset(&cmd, 0, sizeof(cmd));
	cmd.mac_id_n_color = htole32(IWL_FW_CMD_ID_AND_COLOR(in->in_id,
	    in->in_color));
	cmd.sta_id = IWL_STATION_ID;
	cmd.add_modify = IWL_STA_MODE_MODIFY;
	cmd.station_flags = drain ? htole32(IWL_STA_FLG_DRAIN_FLOW) : 0;
	cmd.station_flags_msk = htole32(IWL_STA_FLG_DRAIN_FLOW);

	if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_STA_TYPE))
		cmdsize = sizeof(cmd);
	else
		cmdsize = sizeof(struct iwl_add_sta_cmd_v7);

	status = IWL_ADD_STA_SUCCESS;
	error = iwl_send_cmd_pdu_status(sc, IWL_ADD_STA, cmdsize, &cmd,
	    &status);
	if (error != 0)
		return (error);

	if ((status & IWL_ADD_STA_STATUS_MASK) != IWL_ADD_STA_SUCCESS) {
		device_printf(sc->sc_dev, "couldn't %s draining for station\n",
		    drain ? "enable" : "disable");
		error = EIO;
	}
	return (error);
}

static int
iwl_flush_tx_path(struct iwl_softc *sc, int tfd_queue_msk)
{
	struct iwl_tx_path_flush_cmd_v1 flush_cmd = {
		.queues_ctl = htole32(tfd_queue_msk),
		.flush_ctl = htole16(IWL_DUMP_TX_FIFO_FLUSH),
	};
	int error;

	error = iwl_send_cmd_pdu(sc, IWL_TXPATH_FLUSH, 0,
	    sizeof(flush_cmd), &flush_cmd);
	if (error != 0)
		device_printf(sc->sc_dev, "flushing tx queue failed: %d\n",
		    error);
	return (error);
}

/* Wait (up to ~1 s) for the station's TX queues to drain. */
static int
iwl_wait_tx_queues_empty(struct iwl_softc *sc, uint32_t qmsk)
{
	int qid, error, ntries;

	for (qid = 0; qid < nitems(sc->txq); qid++) {
		struct iwl_tx_ring *ring = &sc->txq[qid];

		if ((qmsk & (1 << qid)) == 0)
			continue;
		for (ntries = 0; ring->queued > 0 && ntries < 10; ntries++) {
			error = msleep(ring, &sc->sc_mtx, 0, "iwlflush",
			    hz / 10);
			if (error != 0 && error != EWOULDBLOCK)
				return (error);
		}
		if (ring->queued > 0)
			return (ETIMEDOUT);
	}
	return (0);
}

int
iwl_flush_sta(struct iwl_softc *sc, struct iwl_node *in)
{
	int error;

	error = iwl_drain_sta(sc, in, 1);
	if (error != 0)
		return (error);

	error = iwl_flush_tx_path(sc, in->tfd_queue_msk);
	if (error != 0)
		goto done;

	error = iwl_wait_tx_queues_empty(sc, in->tfd_queue_msk);
	if (error != 0)
		device_printf(sc->sc_dev, "TX queues did not drain\n");
done:
	(void)iwl_drain_sta(sc, in, 0);
	return (error);
}

/*
 * Start or stop a TX block ack session on TID tid's aggregation queue.
 * Starting (re)configures the queue so that its ring index is ssn's;
 * the ring must be empty for that.  Stopping keeps the queue enabled,
 * because the firmware asserts if an aggregation queue is disabled
 * while it still has the session.  iwm's SCD write pointer workaround,
 * which may skip ssn, is only for devices without multi-queue RX, so
 * here ring->cur always equals ssn's index after a start.  Port of
 * OpenBSD iwm_sta_tx_agg(); see also Linux iwl_mvm_sta_tx_agg_oper().
 */
int
iwl_sta_tx_agg(struct iwl_softc *sc, struct iwl_node *in, uint8_t tid,
    uint16_t ssn, int start)
{
	struct iwl_add_sta_cmd cmd;
	uint32_t status, qmsk;
	uint16_t tid_disable;
	size_t cmdsize;
	int error, qid;

	IWL_LOCK_ASSERT(sc);

	if (tid >= IWL_MAX_TID_COUNT)
		return (EINVAL);
	qid = IWL_FIRST_AGG_TX_QUEUE + tid;

	qmsk = in->tfd_queue_msk;
	if (start) {
		if (sc->txq[qid].queued != 0)
			return (EBUSY);
		error = iwl_enable_txq(sc, IWL_STATION_ID, qid,
		    iwl_ac_to_tx_fifo[TID_TO_WME_AC(tid)], 1, tid, ssn);
		if (error != 0)
			return (error);
		qmsk |= (1 << qid);
		tid_disable = in->tid_disable_ampdu & ~(1 << tid);
	} else {
		/* Later ADD_STA updates must not enable the TID again. */
		in->tid_disable_ampdu |= (1 << tid);
		tid_disable = in->tid_disable_ampdu;
		/* The firmware never had the queue: nothing to stop. */
		if ((qmsk & (1 << qid)) == 0)
			return (0);
	}

	memset(&cmd, 0, sizeof(cmd));
	cmd.sta_id = IWL_STATION_ID;
	cmd.mac_id_n_color =
	    htole32(IWL_FW_CMD_ID_AND_COLOR(in->in_id, in->in_color));
	cmd.add_modify = IWL_STA_MODE_MODIFY;
	cmd.modify_mask = IWL_STA_MODIFY_QUEUES |
	    IWL_STA_MODIFY_TID_DISABLE_TX;
	cmd.tfd_queue_msk = htole32(qmsk);
	cmd.tid_disable_tx = htole16(tid_disable);

	status = IWL_ADD_STA_SUCCESS;
	if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_STA_TYPE))
		cmdsize = sizeof(cmd);
	else
		cmdsize = sizeof(struct iwl_add_sta_cmd_v7);
	error = iwl_send_cmd_pdu_status(sc, IWL_ADD_STA, cmdsize, &cmd,
	    &status);
	if (error == 0 &&
	    (status & IWL_ADD_STA_STATUS_MASK) != IWL_ADD_STA_SUCCESS)
		error = EIO;
	if (error != 0)
		return (error);

	in->tfd_queue_msk = qmsk;
	in->tid_disable_ampdu = tid_disable;
	if (start)
		return (0);

	/* Drop the frames still queued for the session. */
	error = iwl_flush_tx_path(sc, 1 << qid);
	if (error == 0)
		error = iwl_wait_tx_queues_empty(sc, 1 << qid);
	return (error);
}

int
iwl_rm_sta_cmd(struct iwl_softc *sc, struct iwl_node *in)
{
	struct iwl_rm_sta_cmd rm_sta_cmd;

	memset(&rm_sta_cmd, 0, sizeof(rm_sta_cmd));
	rm_sta_cmd.sta_id = IWL_STATION_ID;

	return (iwl_send_cmd_pdu(sc, IWL_REMOVE_STA, 0, sizeof(rm_sta_cmd),
	    &rm_sta_cmd));
}

/*
 * Time events: "session protection" keeps the firmware on the AP's
 * channel while authentication and association are in progress.
 */

static int
iwl_send_time_event_cmd(struct iwl_softc *sc,
    const struct iwl_time_event_cmd *cmd)
{
	struct iwl_rx_packet *pkt;
	struct iwl_time_event_resp *resp;
	struct iwl_host_cmd hcmd = {
		.id = IWL_TIME_EVENT_CMD,
		.flags = IWL_CMD_WANT_RESP,
		.resp_pkt_len = sizeof(*pkt) + sizeof(*resp),
	};
	uint32_t resp_len;
	int error;

	hcmd.data[0] = cmd;
	hcmd.len[0] = sizeof(*cmd);
	error = iwl_send_cmd(sc, &hcmd);
	if (error != 0)
		return (error);

	pkt = hcmd.resp_pkt;
	if (pkt == NULL || (pkt->hdr.flags & IWL_CMD_FAILED_MSK)) {
		error = EIO;
		goto out;
	}

	resp_len = iwl_rx_packet_payload_len(pkt);
	if (resp_len != sizeof(*resp)) {
		error = EIO;
		goto out;
	}

	resp = (void *)pkt->data;
	if (le32toh(resp->status) == 0)
		sc->sc_time_event_uid = le32toh(resp->unique_id);
	else
		error = EIO;
out:
	iwl_free_resp(sc, &hcmd);
	return (error);
}

void
iwl_protect_session(struct iwl_softc *sc, struct iwl_node *in,
    uint32_t duration, uint32_t max_delay)
{
	struct iwl_time_event_cmd time_cmd;

	/* Do nothing if a time event is already scheduled. */
	if (sc->sc_flags & IWL_FLAG_TE_ACTIVE)
		return;

	memset(&time_cmd, 0, sizeof(time_cmd));

	time_cmd.action = htole32(IWL_FW_CTXT_ACTION_ADD);
	time_cmd.id_and_color =
	    htole32(IWL_FW_CMD_ID_AND_COLOR(in->in_id, in->in_color));
	time_cmd.id = htole32(IWL_TE_BSS_STA_AGGRESSIVE_ASSOC);

	time_cmd.apply_time = htole32(0);

	time_cmd.max_frags = IWL_TE_V2_FRAG_NONE;
	time_cmd.max_delay = htole32(max_delay);
	/* TODO: why do we need to interval = bi if it is not periodic? */
	time_cmd.interval = htole32(1);
	time_cmd.duration = htole32(duration);
	time_cmd.repeat = 1;
	time_cmd.policy = htole16(IWL_TE_V2_NOTIF_HOST_EVENT_START |
	    IWL_TE_V2_NOTIF_HOST_EVENT_END | IWL_T2_V2_START_IMMEDIATELY);

	if (iwl_send_time_event_cmd(sc, &time_cmd) == 0)
		sc->sc_flags |= IWL_FLAG_TE_ACTIVE;

	DELAY(100);
}

void
iwl_unprotect_session(struct iwl_softc *sc, struct iwl_node *in)
{
	struct iwl_time_event_cmd time_cmd;

	/* Do nothing if the time event has already ended. */
	if ((sc->sc_flags & IWL_FLAG_TE_ACTIVE) == 0)
		return;

	memset(&time_cmd, 0, sizeof(time_cmd));

	time_cmd.action = htole32(IWL_FW_CTXT_ACTION_REMOVE);
	time_cmd.id_and_color =
	    htole32(IWL_FW_CMD_ID_AND_COLOR(in->in_id, in->in_color));
	time_cmd.id = htole32(sc->sc_time_event_uid);

	if (iwl_send_time_event_cmd(sc, &time_cmd) == 0)
		sc->sc_flags &= ~IWL_FLAG_TE_ACTIVE;

	DELAY(100);
}

/*
 * Scanning (UMAC scan API).
 */

int
iwl_config_umac_scan(struct iwl_softc *sc)
{
	struct ieee80211com *ic = &sc->sc_ic;
	struct iwl_scan_config *scan_config;
	struct ieee80211_channel *c;
	size_t cmd_size;
	int error, nchan, i;
	uint8_t seen[256 / NBBY];
	struct iwl_host_cmd hcmd = {
		.id = iwl_cmd_id(IWL_SCAN_CFG_CMD, IWL_LONG_GROUP, 0),
		.flags = 0,
	};
	static const uint32_t rates = (IWL_SCAN_CONFIG_RATE_1M |
	    IWL_SCAN_CONFIG_RATE_2M | IWL_SCAN_CONFIG_RATE_5M |
	    IWL_SCAN_CONFIG_RATE_11M | IWL_SCAN_CONFIG_RATE_6M |
	    IWL_SCAN_CONFIG_RATE_9M | IWL_SCAN_CONFIG_RATE_12M |
	    IWL_SCAN_CONFIG_RATE_18M | IWL_SCAN_CONFIG_RATE_24M |
	    IWL_SCAN_CONFIG_RATE_36M | IWL_SCAN_CONFIG_RATE_48M |
	    IWL_SCAN_CONFIG_RATE_54M);

	cmd_size = sizeof(*scan_config) + sc->sc_capa_n_scan_channels;

	scan_config = malloc(cmd_size, M_DEVBUF, M_NOWAIT | M_ZERO);
	if (scan_config == NULL)
		return (ENOMEM);

	scan_config->tx_chains = htole32(iwl_fw_valid_tx_ant(sc));
	scan_config->rx_chains = htole32(iwl_fw_valid_rx_ant(sc));
	scan_config->legacy_rates = htole32(rates |
	    IWL_SCAN_CONFIG_SUPPORTED_RATE(rates));

	/* These timings correspond to iwlwifi's UNASSOC scan. */
	scan_config->dwell_active = 10;
	scan_config->dwell_passive = 110;
	scan_config->dwell_fragmented = 44;
	scan_config->dwell_extended = 90;
	scan_config->out_of_channel_time = htole32(0);
	scan_config->suspend_time = htole32(0);

	IEEE80211_ADDR_COPY(scan_config->mac_addr, ic->ic_macaddr);

	scan_config->bcast_sta_id = IWL_AUX_STA_ID;
	scan_config->channel_flags = 0;

	/* One entry per distinct IEEE channel number. */
	memset(seen, 0, sizeof(seen));
	for (i = 0, nchan = 0; i < ic->ic_nchans &&
	    nchan < sc->sc_capa_n_scan_channels; i++) {
		c = &ic->ic_channels[i];
		if (isset(seen, c->ic_ieee))
			continue;
		setbit(seen, c->ic_ieee);
		scan_config->channel_array[nchan++] = c->ic_ieee;
	}

	scan_config->flags = htole32(IWL_SCAN_CONFIG_FLAG_ACTIVATE |
	    IWL_SCAN_CONFIG_FLAG_ALLOW_CHUB_REQS |
	    IWL_SCAN_CONFIG_FLAG_SET_TX_CHAINS |
	    IWL_SCAN_CONFIG_FLAG_SET_RX_CHAINS |
	    IWL_SCAN_CONFIG_FLAG_SET_AUX_STA_ID |
	    IWL_SCAN_CONFIG_FLAG_SET_ALL_TIMES |
	    IWL_SCAN_CONFIG_FLAG_SET_LEGACY_RATES |
	    IWL_SCAN_CONFIG_FLAG_SET_MAC_ADDR |
	    IWL_SCAN_CONFIG_FLAG_SET_CHANNEL_FLAGS|
	    IWL_SCAN_CONFIG_N_CHANNELS(nchan) |
	    IWL_SCAN_CONFIG_FLAG_CLEAR_FRAGMENTED);

	hcmd.data[0] = scan_config;
	hcmd.len[0] = cmd_size;

	error = iwl_send_cmd(sc, &hcmd);
	free(scan_config, M_DEVBUF);
	return (error);
}

static int
iwl_umac_scan_size(struct iwl_softc *sc)
{
	int base_size = IWL_SCAN_REQ_UMAC_SIZE_V1;
	int tail_size;

	if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_ADAPTIVE_DWELL_V2))
		base_size = IWL_SCAN_REQ_UMAC_SIZE_V8;
	else if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_ADAPTIVE_DWELL))
		base_size = IWL_SCAN_REQ_UMAC_SIZE_V7;
	if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_SCAN_EXT_CHAN_VER))
		tail_size = sizeof(struct iwl_scan_req_umac_tail_v2);
	else
		tail_size = sizeof(struct iwl_scan_req_umac_tail_v1);

	return (base_size + sizeof(struct iwl_scan_channel_cfg_umac) *
	    sc->sc_capa_n_scan_channels + tail_size);
}

static struct iwl_scan_umac_chan_param *
iwl_get_scan_req_umac_chan_param(struct iwl_softc *sc,
    struct iwl_scan_req_umac *req)
{
	if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_ADAPTIVE_DWELL_V2))
		return (&req->v8.channel);
	if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_ADAPTIVE_DWELL))
		return (&req->v7.channel);
	return (&req->v1.channel);
}

static void *
iwl_get_scan_req_umac_data(struct iwl_softc *sc, struct iwl_scan_req_umac *req)
{
	if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_ADAPTIVE_DWELL_V2))
		return ((void *)&req->v8.data);
	if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_ADAPTIVE_DWELL))
		return ((void *)&req->v7.data);
	return ((void *)&req->v1.data);
}

/* Bitmap of the direct-scan SSIDs to probe for on a channel. */
#define	IWL_SCAN_CHANNEL_UMAC_NSSIDS(x)	((1 << (x)) - 1)

/* Fill the scan channel list from net80211's scan state. */
static uint8_t
iwl_umac_scan_fill_channels(struct iwl_softc *sc,
    struct iwl_scan_channel_cfg_umac *chan, int n_ssids)
{
	struct ieee80211com *ic = &sc->sc_ic;
	struct ieee80211_scan_state *ss = ic->ic_scan;
	struct ieee80211_channel *c;
	uint8_t nchan;
	int j, k;

	for (nchan = 0, j = 0; j < ss->ss_last &&
	    nchan < sc->sc_capa_n_scan_channels; j++) {
		c = ss->ss_chans[j];
		if (!IEEE80211_IS_CHAN_2GHZ(c) && !IEEE80211_IS_CHAN_5GHZ(c))
			continue;
		/* Skip duplicates (e.g. 11b/11g/HT variants). */
		for (k = 0; k < nchan; k++) {
			struct iwl_scan_channel_cfg_umac *p = chan - nchan + k;
			if (p->channel_num == c->ic_ieee)
				break;
		}
		if (k != nchan)
			continue;
		chan->channel_num = c->ic_ieee;
		chan->iter_count = 1;
		chan->iter_interval = htole16(0);
		/*
		 * Select no SSIDs on channels where net80211 forbids
		 * transmitting, so that they are only listened on.
		 */
		if (IEEE80211_IS_CHAN_PASSIVE(c))
			chan->flags = htole32(0);
		else
			chan->flags =
			    htole32(IWL_SCAN_CHANNEL_UMAC_NSSIDS(n_ssids));
		chan++;
		nchan++;
	}

	return (nchan);
}

static int
iwl_fill_probe_req(struct iwl_softc *sc, struct iwl_scan_probe_req *preq)
{
	struct ieee80211com *ic = &sc->sc_ic;
	struct ieee80211vap *vap = TAILQ_FIRST(&ic->ic_vaps);
	struct ieee80211_frame *wh = (struct ieee80211_frame *)preq->buf;
	struct ieee80211_rateset *rs;
	size_t remain = sizeof(preq->buf);
	uint8_t *frm, *pos;

	memset(preq, 0, sizeof(*preq));

	if (remain < sizeof(*wh) + 2)
		return (ENOBUFS);

	/*
	 * Build a probe request frame.  Most of the following code is a
	 * copy & paste of what is done in net80211.
	 */
	wh->i_fc[0] = IEEE80211_FC0_VERSION_0 | IEEE80211_FC0_TYPE_MGT |
	    IEEE80211_FC0_SUBTYPE_PROBE_REQ;
	wh->i_fc[1] = IEEE80211_FC1_DIR_NODS;
	IEEE80211_ADDR_COPY(wh->i_addr1, ieee80211broadcastaddr);
	IEEE80211_ADDR_COPY(wh->i_addr2,
	    vap != NULL ? vap->iv_myaddr : ic->ic_macaddr);
	IEEE80211_ADDR_COPY(wh->i_addr3, ieee80211broadcastaddr);
	*(uint16_t *)&wh->i_dur[0] = 0;	/* filled by HW */
	*(uint16_t *)&wh->i_seq[0] = 0;	/* filled by HW */

	frm = (uint8_t *)(wh + 1);

	/*
	 * Wildcard (zero-length) SSID IE.  The firmware replaces it with
	 * the direct_scan SSID selected by the channel's SSID bitmap.
	 */
	*frm++ = IEEE80211_ELEMID_SSID;
	*frm++ = 0;

	/* Tell firmware where the MAC header and SSID IE are. */
	preq->mac_header.offset = 0;
	preq->mac_header.len = htole16(frm - (uint8_t *)wh);
	remain -= frm - (uint8_t *)wh;

	/* Fill in 2GHz IEs and tell firmware where they are. */
	rs = &ic->ic_sup_rates[IEEE80211_MODE_11G];
	if (rs->rs_nrates > IEEE80211_RATE_SIZE) {
		if (remain < 4 + rs->rs_nrates)
			return (ENOBUFS);
	} else if (remain < 2 + rs->rs_nrates)
		return (ENOBUFS);
	preq->band_data[0].offset = htole16(frm - (uint8_t *)wh);
	pos = frm;
	frm = ieee80211_add_rates(frm, rs);
	if (rs->rs_nrates > IEEE80211_RATE_SIZE)
		frm = ieee80211_add_xrates(frm, rs);
	remain -= frm - pos;

	if (iwl_fw_has_capa(sc, IWL_UCODE_TLV_CAPA_DS_PARAM_SET_IE_SUPPORT)) {
		if (remain < 3)
			return (ENOBUFS);
		*frm++ = IEEE80211_ELEMID_DSPARMS;
		*frm++ = 1;
		*frm++ = 0;
		remain -= 3;
	}
	preq->band_data[0].len = htole16(frm - pos);

	if (sc->sc_nvm.sku_cap_band_52GHz_enable) {
		/* Fill in 5GHz IEs. */
		rs = &ic->ic_sup_rates[IEEE80211_MODE_11A];
		if (rs->rs_nrates > IEEE80211_RATE_SIZE) {
			if (remain < 4 + rs->rs_nrates)
				return (ENOBUFS);
		} else if (remain < 2 + rs->rs_nrates)
			return (ENOBUFS);
		preq->band_data[1].offset = htole16(frm - (uint8_t *)wh);
		pos = frm;
		frm = ieee80211_add_rates(frm, rs);
		if (rs->rs_nrates > IEEE80211_RATE_SIZE)
			frm = ieee80211_add_xrates(frm, rs);
		preq->band_data[1].len = htole16(frm - pos);
		remain -= frm - pos;
	}

	/* Send 11n IEs on both 2GHz and 5GHz bands. */
	preq->common_data.offset = htole16(frm - (uint8_t *)wh);
	pos = frm;
	if (vap != NULL && (vap->iv_flags_ht & IEEE80211_FHT_HT)) {
		if (remain < 28)
			return (ENOBUFS);
		frm = ieee80211_add_htcap_ch(frm, vap, ic->ic_curchan);
		remain -= frm - pos;
	}
	preq->common_data.len = htole16(frm - pos);

	return (0);
}

static int
iwl_fill_probe_req_v1(struct iwl_softc *sc, struct iwl_scan_probe_req_v1 *preq1)
{
	struct iwl_scan_probe_req *preq2;
	int error, i;

	preq2 = malloc(sizeof(*preq2), M_DEVBUF, M_NOWAIT | M_ZERO);
	if (preq2 == NULL)
		return (ENOMEM);
	error = iwl_fill_probe_req(sc, preq2);
	if (error == 0) {
		preq1->mac_header = preq2->mac_header;
		for (i = 0; i < nitems(preq1->band_data); i++)
			preq1->band_data[i] = preq2->band_data[i];
		preq1->common_data = preq2->common_data;
		memcpy(preq1->buf, preq2->buf, sizeof(preq1->buf));
	}
	free(preq2, M_DEVBUF);
	return (error);
}

#define	IWL_SCAN_ADWELL_MAX_BUDGET_FULL_SCAN 300
#define	IWL_SCAN_ADWELL_MAX_BUDGET_DIRECTED_SCAN 100
#define	IWL_SCAN_ADWELL_DEFAULT_LB_N_APS 2
#define	IWL_SCAN_ADWELL_DEFAULT_N_APS_SOCIAL 10

/*
 * Off-channel limits (TU) while associated: return to the BSS channel
 * after at most IWL_SCAN_ASSOC_MAX_OUT_TIME and stay there for
 * IWL_SCAN_ASSOC_SUSPEND_TIME, as OpenBSD's background scan and
 * iwlwifi's "mild" scan timing do.
 */
#define	IWL_SCAN_ASSOC_MAX_OUT_TIME	120
#define	IWL_SCAN_ASSOC_SUSPEND_TIME	120

/*
 * Start a one-shot UMAC scan of net80211's channel list.  'assoc' is
 * set when the vap is associated, which bounds the time spent away
 * from the BSS channel.
 */
int
iwl_umac_scan(struct iwl_softc *sc, int assoc)
{
	struct ieee80211com *ic = &sc->sc_ic;
	struct ieee80211_scan_state *ss = ic->ic_scan;
	struct iwl_host_cmd hcmd = {
		.id = iwl_cmd_id(IWL_SCAN_REQ_UMAC, IWL_LONG_GROUP, 0),
		.len = { 0, },
		.data = { NULL, },
		.flags = 0,
	};
	struct iwl_scan_req_umac *req;
	void *cmd_data, *tail_data;
	struct iwl_scan_req_umac_tail_v2 *tail;
	struct iwl_scan_req_umac_tail_v1 *tailv1;
	struct iwl_scan_umac_chan_param *chanparam;
	struct iwl_ssid_ie *direct_scan;
	uint32_t general_flags, max_out, suspend;
	size_t req_len;
	int error, nssid, nprobe, wildcard, i;

	req_len = iwl_umac_scan_size(sc);
	if ((req_len < IWL_SCAN_REQ_UMAC_SIZE_V1 +
	    sizeof(struct iwl_scan_req_umac_tail_v1)) ||
	    req_len > IWL_MAX_CMD_PAYLOAD_SIZE)
		return (ERANGE);
	req = malloc(req_len, M_DEVBUF, M_NOWAIT | M_ZERO);
	if (req == NULL)
		return (ENOMEM);

	hcmd.len[0] = (uint16_t)req_len;
	hcmd.data[0] = (void *)req;

	nssid = MIN(ss->ss_nssid, IWL_PROBE_OPTION_MAX);
	/*
	 * An active scan without directed SSIDs probes for the wildcard
	 * SSID, which net80211's software scan does as well.  As in
	 * iwlwifi, it is a zero-length entry in direct_scan[0].
	 */
	wildcard = nssid == 0 && (ss->ss_flags & IEEE80211_SCAN_ACTIVE) != 0;
	nprobe = wildcard ? 1 : nssid;

	max_out = htole32(assoc ? IWL_SCAN_ASSOC_MAX_OUT_TIME : 0);
	suspend = htole32(assoc ? IWL_SCAN_ASSOC_SUSPEND_TIME : 0);

	if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_ADAPTIVE_DWELL_V2)) {
		req->v8.adwell_default_n_aps_social =
		    IWL_SCAN_ADWELL_DEFAULT_N_APS_SOCIAL;
		req->v8.adwell_default_n_aps =
		    IWL_SCAN_ADWELL_DEFAULT_LB_N_APS;
		req->v8.adwell_max_budget = htole16(nssid != 0 ?
		    IWL_SCAN_ADWELL_MAX_BUDGET_DIRECTED_SCAN :
		    IWL_SCAN_ADWELL_MAX_BUDGET_FULL_SCAN);
		req->v8.scan_priority = htole32(IWL_SCAN_PRIORITY_HIGH);
		req->v8.max_out_time[IWL_SCAN_LB_LMAC_IDX] = max_out;
		req->v8.suspend_time[IWL_SCAN_LB_LMAC_IDX] = suspend;
		req->v8.active_dwell[IWL_SCAN_LB_LMAC_IDX] = 10;
		req->v8.passive_dwell[IWL_SCAN_LB_LMAC_IDX] = 110;
		req->v8.general_flags2 =
		    IWL_UMAC_SCAN_GEN_FLAGS2_ALLOW_CHNL_REORDER;
	} else if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_ADAPTIVE_DWELL)) {
		req->v7.adwell_default_n_aps_social =
		    IWL_SCAN_ADWELL_DEFAULT_N_APS_SOCIAL;
		req->v7.adwell_default_n_aps =
		    IWL_SCAN_ADWELL_DEFAULT_LB_N_APS;
		req->v7.adwell_max_budget = htole16(nssid != 0 ?
		    IWL_SCAN_ADWELL_MAX_BUDGET_DIRECTED_SCAN :
		    IWL_SCAN_ADWELL_MAX_BUDGET_FULL_SCAN);
		req->v7.scan_priority = htole32(IWL_SCAN_PRIORITY_HIGH);
		req->v7.max_out_time[IWL_SCAN_LB_LMAC_IDX] = max_out;
		req->v7.suspend_time[IWL_SCAN_LB_LMAC_IDX] = suspend;
		req->v7.active_dwell = 10;
		req->v7.passive_dwell = 110;
		req->v7.fragmented_dwell = 44;
	} else {
		req->v1.active_dwell = 10;
		req->v1.passive_dwell = 110;
		req->v1.fragmented_dwell = 44;
		req->v1.extended_dwell = 90;
		req->v1.max_out_time = max_out;
		req->v1.suspend_time = suspend;
		req->v1.scan_priority = htole32(IWL_SCAN_PRIORITY_HIGH);
	}

	req->ooc_priority = htole32(IWL_SCAN_PRIORITY_HIGH);

	cmd_data = iwl_get_scan_req_umac_data(sc, req);
	chanparam = iwl_get_scan_req_umac_chan_param(sc, req);
	chanparam->count = iwl_umac_scan_fill_channels(sc,
	    (struct iwl_scan_channel_cfg_umac *)cmd_data, nprobe);
	chanparam->flags = 0;

	tail_data = (uint8_t *)cmd_data +
	    sizeof(struct iwl_scan_channel_cfg_umac) *
	    sc->sc_capa_n_scan_channels;
	tail = tail_data;
	tailv1 = tail_data;

	general_flags = IWL_UMAC_SCAN_GEN_FLAGS_PASS_ALL |
	    IWL_UMAC_SCAN_GEN_FLAGS_ITER_COMPLETE;

	if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_SCAN_EXT_CHAN_VER))
		direct_scan = tail->direct_scan;
	else
		direct_scan = tailv1->direct_scan;
	for (i = 0; i < nssid; i++) {
		direct_scan[i].id = IEEE80211_ELEMID_SSID;
		direct_scan[i].len = MIN(ss->ss_ssid[i].len,
		    IEEE80211_NWID_LEN);
		memcpy(direct_scan[i].ssid, ss->ss_ssid[i].ssid,
		    direct_scan[i].len);
	}
	if (wildcard) {
		direct_scan[0].id = IEEE80211_ELEMID_SSID;
		direct_scan[0].len = 0;
	}
	if (nssid != 0)
		general_flags |= IWL_UMAC_SCAN_GEN_FLAGS_PRE_CONNECT;
	else if (!wildcard)
		general_flags |= IWL_UMAC_SCAN_GEN_FLAGS_PASSIVE;

	if (iwl_fw_has_capa(sc, IWL_UCODE_TLV_CAPA_DS_PARAM_SET_IE_SUPPORT) &&
	    iwl_fw_has_capa(sc, IWL_UCODE_TLV_CAPA_WFA_TPC_REP_IE_SUPPORT))
		general_flags |= IWL_UMAC_SCAN_GEN_FLAGS_RRM_ENABLED;

	if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_ADAPTIVE_DWELL))
		general_flags |= IWL_UMAC_SCAN_GEN_FLAGS_ADAPTIVE_DWELL;
	else
		general_flags |= IWL_UMAC_SCAN_GEN_FLAGS_EXTENDED_DWELL;
	req->general_flags = htole16(general_flags);

	if (iwl_fw_has_api(sc, IWL_UCODE_TLV_API_SCAN_EXT_CHAN_VER))
		error = iwl_fill_probe_req(sc, &tail->preq);
	else
		error = iwl_fill_probe_req_v1(sc, &tailv1->preq);
	if (error != 0) {
		free(req, M_DEVBUF);
		return (error);
	}

	/* Specify the scan plan: We'll do one iteration. */
	tail->schedule[0].interval = 0;
	tail->schedule[0].iter_count = 1;

	error = iwl_send_cmd(sc, &hcmd);
	free(req, M_DEVBUF);
	return (error);
}

int
iwl_umac_scan_abort(struct iwl_softc *sc)
{
	struct iwl_umac_scan_abort cmd = { 0 };

	return (iwl_send_cmd_pdu(sc,
	    iwl_cmd_id(IWL_SCAN_ABORT_UMAC, IWL_LONG_GROUP, 0),
	    0, sizeof(cmd), &cmd));
}

/*
 * Link quality (rate selection) table.
 */

int
iwl_mimo_enabled(struct iwl_softc *sc)
{
	return (!sc->sc_nvm.sku_cap_mimo_disable &&
	    (iwl_fw_valid_tx_ant(sc) & IWL_ANT_AB) == IWL_ANT_AB);
}

/*
 * According to iwlwifi antenna B should be preferred on 9000 devices
 * since it is not shared with Bluetooth.
 */
uint32_t
iwl_valid_siso_ant_rate_mask(struct iwl_softc *sc)
{
	if (iwl_fw_valid_tx_ant(sc) & IWL_ANT_B)
		return (IWL_RATE_MCS_ANT_B_MSK);
	return (IWL_RATE_MCS_ANT_A_MSK);
}

static int
iwl_node_supports_sgi(struct iwl_node *in, int ht40)
{
	struct ieee80211_node *ni = &in->in_ni;
	struct ieee80211vap *vap = ni->ni_vap;

	if (ht40)
		return ((ni->ni_htcap & IEEE80211_HTCAP_SHORTGI40) &&
		    (vap->iv_flags_ht & IEEE80211_FHT_SHORTGI40));
	return ((ni->ni_htcap & IEEE80211_HTCAP_SHORTGI20) &&
	    (vap->iv_flags_ht & IEEE80211_FHT_SHORTGI20));
}

static int
iwl_htrate_supported(const struct ieee80211_node *ni, int mcs)
{
	int i;

	for (i = 0; i < ni->ni_htrates.rs_nrates; i++)
		if ((ni->ni_htrates.rs_rates[i] & IEEE80211_RATE_VAL) == mcs)
			return (1);
	return (0);
}

/*
 * The MCS set with "ifconfig wlan0 ucastrate mcsN", or -1 when rate
 * control picks the rate.  Only an MCS the HT peer supports is pinned.
 * Follows OpenBSD iwm_media_change() and sc_fixed_ridx.
 */
int
iwl_fixed_mcs(const struct ieee80211_node *ni)
{
	const struct ieee80211_txparam *tp = ni->ni_txparms;
	int mcs;

	/* IEEE80211_FIXED_RATE_NONE has the MCS bit set too. */
	if (tp->ucastrate == IEEE80211_FIXED_RATE_NONE ||
	    (tp->ucastrate & IEEE80211_RATE_MCS) == 0 ||
	    (ni->ni_flags & IEEE80211_NODE_HT) == 0)
		return (-1);
	mcs = tp->ucastrate & IEEE80211_RATE_VAL;
	if (!iwl_htrate_supported(ni, mcs))
		return (-1);
	return (mcs);
}

/*
 * Turn a firmware rate_n_flags word into a net80211 TX rate.  Returns
 * EINVAL for a rate this driver never programs.  Pattern: FreeBSD
 * iwx_rs_update_node_txrate().
 */
int
iwl_rate_n_flags_to_txrate(uint32_t rate_n_flags,
    struct ieee80211_node_txrate *txr)
{
	uint8_t plcp;
	int cck, ridx;

	/* VHT is not advertised. */
	if (rate_n_flags & IWL_RATE_MCS_VHT_MSK)
		return (EINVAL);
	if (rate_n_flags & IWL_RATE_MCS_HT_MSK) {
		*txr = IEEE80211_NODE_TXRATE_INIT_HT(rate_n_flags &
		    IWL_RATE_HT_MCS_INDEX_MSK);
		return (0);
	}
	plcp = rate_n_flags & 0xff;
	cck = (rate_n_flags & IWL_RATE_MCS_CCK_MSK) != 0;
	for (ridx = 0; ridx < nitems(iwl_rates); ridx++) {
		if (IWL_RIDX_IS_CCK(ridx) == cck &&
		    iwl_rates[ridx].plcp == plcp) {
			*txr = IEEE80211_NODE_TXRATE_INIT_LEGACY(
			    iwl_rates[ridx].rate);
			return (0);
		}
	}
	return (EINVAL);
}

/*
 * Build the firmware's retry table starting at txr, falling back to
 * lower rates.  A fixed MCS fills the whole table, so that retries do
 * not fall back either.
 */
static void
iwl_set_rate_table(struct iwl_softc *sc, struct iwl_node *in,
    const struct ieee80211_node_txrate *txr, int fixed,
    struct iwl_lq_cmd *lq)
{
	struct ieee80211_node *ni = &in->in_ni;
	struct ieee80211_rateset *rs = &ni->ni_rates;
	uint32_t tab, siso_ant;
	int i, j = 0, ridx, ridx_min, ht40, mcs_min, mimo = 0;

	siso_ant = iwl_valid_siso_ant_rate_mask(sc);

	/* Lowest rate the table falls back to. */
	ridx_min = iwl_min_basic_ridx(ni);

	switch (txr->type) {
	case IEEE80211_NODE_TXRATE_HT:
		if ((ni->ni_flags & IEEE80211_NODE_HT) == 0) {
			ridx = ridx_min;
			break;
		}
		ht40 = in->in_phyctxt != NULL &&
		    in->in_phyctxt->sco != IEEE80211_HTINFO_2NDCHAN_NONE &&
		    IEEE80211_IS_CHAN_HT40(ni->ni_chan);
		mimo = (txr->mcs >= 8);
		mcs_min = fixed ? txr->mcs : (mimo ? 8 : 0);
		for (i = txr->mcs; i >= mcs_min && j < nitems(lq->rs_table);
		    i--) {
			if (!iwl_htrate_supported(ni, i))
				continue;
			tab = IWL_RATE_MCS_HT_MSK | (i & IWL_RATE_HT_MCS_INDEX_MSK);
			tab |= mimo ? IWL_RATE_MCS_ANT_AB_MSK : siso_ant;
			/*
			 * Only the first two attempts use 40 MHz and SGI;
			 * later retries fall back to the more robust 20 MHz
			 * long-GI rate.  40 MHz frames are protected with
			 * RTS, as in OpenBSD iwm_set_rate_table().
			 */
			if (j <= 1) {
				if (ht40)
					tab |= IWL_RATE_MCS_CHAN_WIDTH_40 |
					    IWL_RATE_MCS_RTS_REQUIRED_MSK;
				if (iwl_node_supports_sgi(in, ht40))
					tab |= IWL_RATE_MCS_SGI_MSK;
			}
			lq->rs_table[j++] = htole32(tab);
		}
		if (fixed && j > 0) {
			/* Repeat the MCS, at 20 MHz long GI after two tries. */
			tab = le32toh(lq->rs_table[0]);
			while (j < nitems(lq->rs_table)) {
				if (j > 1)
					tab &= ~(IWL_RATE_MCS_CHAN_WIDTH_40 |
					    IWL_RATE_MCS_RTS_REQUIRED_MSK |
					    IWL_RATE_MCS_SGI_MSK);
				lq->rs_table[j++] = htole32(tab);
			}
		}
		lq->mimo_delim = mimo ? j : 0;
		/* Continue with legacy OFDM rates below. */
		ridx = iwl_rate2ridx(24);	/* 12 Mbit/s */
		break;
	case IEEE80211_NODE_TXRATE_LEGACY:
		ridx = iwl_rate2ridx(txr->dot11rate & IEEE80211_RATE_VAL);
		if (ridx < 0)
			ridx = ridx_min;
		break;
	default:
		/* No usable rate yet: walk down all rates the AP supports. */
		ridx = IWL_RIDX_MAX;
		break;
	}

	for (; ridx >= ridx_min && j < nitems(lq->rs_table); ridx--) {
		/* Only rates the AP supports. */
		for (i = 0; i < rs->rs_nrates; i++)
			if ((rs->rs_rates[i] & IEEE80211_RATE_VAL) ==
			    iwl_rates[ridx].rate)
				break;
		if (i == rs->rs_nrates)
			continue;
		tab = iwl_rates[ridx].plcp | siso_ant;
		if (IWL_RIDX_IS_CCK(ridx))
			tab |= IWL_RATE_MCS_CCK_MSK;
		lq->rs_table[j++] = htole32(tab);
	}

	/* Fill the rest of the table with the lowest rate. */
	tab = iwl_rates[ridx_min].plcp | siso_ant;
	if (IWL_RIDX_IS_CCK(ridx_min))
		tab |= IWL_RATE_MCS_CCK_MSK;
	while (j < nitems(lq->rs_table))
		lq->rs_table[j++] = htole32(tab);
}

/*
 * Send the link quality table.  This sleeps, so the interrupt path asks
 * for it through sc_setrates_task.
 */
void
iwl_setrates(struct iwl_softc *sc, struct iwl_node *in)
{
	struct ieee80211com *ic = &sc->sc_ic;
	struct iwl_lq_cmd *lq = &in->in_lq;
	struct ieee80211_node_txrate txr;
	struct iwl_host_cmd cmd = {
		.id = IWL_LQ_CMD,
		.len = { sizeof(*lq), },
	};
	int fixed_mcs;

	IWL_LOCK_ASSERT(sc);

	fixed_mcs = iwl_fixed_mcs(&in->in_ni);
	if (fixed_mcs >= 0)
		txr = IEEE80211_NODE_TXRATE_INIT_HT(fixed_mcs);
	else
		ieee80211_node_get_txrate(&in->in_ni, &txr);

	memset(lq, 0, sizeof(*lq));
	lq->sta_id = IWL_STATION_ID;

	if (ic->ic_flags & IEEE80211_F_USEPROT)
		lq->flags |= IWL_LQ_FLAG_USE_RTS_MSK;

	iwl_set_rate_table(sc, in, &txr, fixed_mcs >= 0, lq);

	if (iwl_fw_valid_tx_ant(sc) & IWL_ANT_B)
		lq->single_stream_ant_msk = IWL_ANT_B;
	else
		lq->single_stream_ant_msk = IWL_ANT_A;
	lq->dual_stream_ant_msk = IWL_ANT_AB;

	lq->agg_time_limit = htole16(4000);	/* 4ms */
	lq->agg_disable_start_th = 3;
	lq->agg_frame_cnt_limit = 0x3f;

	in->in_lq_rate = txr;
	in->in_lq_rate_mismatch = 0;

	cmd.data[0] = lq;
	(void)iwl_send_cmd(sc, &cmd);
}
