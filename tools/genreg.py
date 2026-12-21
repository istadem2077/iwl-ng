#!/usr/bin/env python3
"""
Generate sys/dev/iwlng/if_iwlngreg.h from the OpenBSD if_iwmreg.h
firmware-interface header (dual BSD/GPL licensed, Intel).

Only the definitions that the iwlng driver (Intel Wireless-AC 9560,
firmware API 46) actually needs are kept; everything is renamed from the
IWM_/iwm_ prefix to IWL_/iwl_.  This script is kept in the tree so the
header can be regenerated/audited; the generated header is the one that
is compiled.

usage: genreg.py <OpenBSD if_iwmreg.h> <output>
"""
import re, sys

src, out = sys.argv[1], sys.argv[2]
lines = open(src).read().split('\n')

KEEP_STRUCTS = set("""
iwm_rb_status iwm_tfd_tb iwm_tfd iwm_agn_scd_bc_tbl
iwm_tlv_calib_ctrl iwm_ucode_tlv iwm_ucode_api iwm_ucode_capa iwm_tlv_ucode_header
iwm_dqa_enable_cmd iwm_cmd_response iwm_tx_ant_cfg_cmd iwm_calib_ctrl iwm_phy_cfg_cmd
iwm_ct_kill_notif iwm_temp_report_ths_cmd iwm_phy_db_cmd iwm_phy_db_chg_txp
iwm_calib_res_notif_phy_db iwm_nvm_access_cmd iwm_fw_paging_cmd iwm_nvm_access_resp
iwm_alive_resp_v3 iwm_soc_configuration_cmd iwm_error_resp iwm_fw_cmd_version
iwm_time_event_cmd iwm_time_event_resp iwm_time_event_notif iwm_binding_cmd_v1
iwm_time_quota_data_v1 iwm_time_quota_cmd_v1 iwm_time_quota_data iwm_time_quota_cmd
iwm_fw_channel_info_v1 iwm_fw_channel_info iwm_phy_context_cmd_uhb iwm_phy_context_cmd
iwm_rx_mpdu_desc_v1 iwm_rx_mpdu_desc iwm_missed_beacons_notif iwm_mcast_filter_cmd
iwm_sf_cfg_cmd iwm_mac_data_sta iwm_ac_qos iwm_mac_ctx_cmd iwm_ltr_config_cmd_v1
iwm_ltr_config_cmd iwm_device_power_cmd iwm_mac_power_cmd iwm_beacon_filter_cmd
iwm_lq_cmd iwm_tx_cmd iwm_agg_tx_status iwm_tx_resp iwm_ba_notif
iwm_tx_path_flush_cmd_v1 iwm_scd_txq_cfg_cmd iwm_scd_txq_cfg_rsp iwm_ssid_ie
iwm_scan_probe_segment iwm_scan_probe_req_v1 iwm_scan_probe_req iwm_scan_config
iwm_scan_channel_cfg_umac iwm_scan_umac_schedule iwm_scan_req_umac_tail_v1
iwm_scan_req_umac_tail_v2 iwm_scan_umac_chan_param iwm_scan_req_umac
iwm_umac_scan_abort iwm_umac_scan_complete iwm_umac_scan_iter_complete_notif
iwm_keyinfo iwm_add_sta_cmd_v7 iwm_add_sta_cmd iwm_rm_sta_cmd iwm_bt_coex_cmd
iwm_mcc_update_cmd_v1 iwm_mcc_update_cmd iwm_mcc_update_resp_v3 iwm_mcc_chub_notif
iwm_cmd_header iwm_cmd_header_wide iwm_device_cmd iwm_rx_packet
iwm_mac_data_ap iwm_mac_data_ibss iwm_mac_data_go iwm_mac_data_p2p_sta
iwm_mac_data_pibss iwm_mac_data_p2p_dev iwm_scan_results_notif
""".split())

KEEP_ENUMS_AT = set()   # filled below by name match on the next line(s)
KEEP_ENUM_NAMES = set("""iwm_phy_db_section_type iwm_sf_state iwm_sf_scenario
iwm_nvm_type""".split())

# #define names to drop (unused subsystems).
DROP = re.compile(r'^IWM_(LMAC_SCAN|SCAN_OFFLOAD_(?!PROBE_REQ_SIZE)|STA_KEY|WOWLAN|NET_DETECT|GSCAN|'
                  r'TE_P2P|BT_MBOX|DTS_|OFDM_(RSSI|AGC)|CSR_EEPROM|CSR_OTP|CSR_SECURE|'
                  r'P2P|PROT_OFFLOAD|D3_|D0I3|WEP|FW_CMD_ID_NAN|NAN_|LDBG|EEPROM|'
                  r'MAC_BEACON|BEACON_TEMPLATE|TOF_|LOCATION|MCC_RESP|LQ_FLAG_DYNAMIC|'
                  r'RATE_VHT|CSR_LED|CSR_GIO_(?!REG|CHICKEN)|CSR_MSIX|MSIX|'
                  r'STATISTICS_DBG|UCODE_TLV_FLAGS_(BCAST|P2P|PM_CMD|UAPSD|EBS_SUPPORT_WAS)|'
                  r'SCD_TRANS_TBL_OFFSET_QUEUE|AGG_TX_TRY|HOTSPOT|'
                  r'(READ|WRITE|WRITE_1|READ_1|SETBITS|CLRBITS|BARRIER_\w+)$)')

out_lines = []
i = 0
n = len(lines)
def emit(block):
    out_lines.extend(block)
    out_lines.append('')

while i < n:
    l = lines[i]
    m = re.match(r'^struct (iwm_\w+) \{', l)
    if m:
        j = i
        while not re.match(r'^\}.*;', lines[j]):
            j += 1
        # the closing line may open a multi-line comment
        if '/*' in lines[j] and '*/' not in lines[j].split('/*', 1)[1]:
            while '*/' not in lines[j]:
                j += 1
        if m.group(1) in KEEP_STRUCTS:
            # include an immediately preceding comment block
            k = i
            if k > 0 and lines[k-1].strip().endswith('*/'):
                k -= 1
                while k > 0 and not lines[k].lstrip().startswith('/*'):
                    k -= 1
            emit(lines[k:j+1])
        i = j + 1
        continue
    m = re.match(r'^enum (\w+)? ?\{', l)
    if m:
        j = i
        while not re.match(r'^\}.*;', lines[j]):
            j += 1
        name = m.group(1) or ''
        body = '\n'.join(lines[i:j+1])
        if name in KEEP_ENUM_NAMES or (name == '' and ('IWM_RATE_1M_INDEX' in body
                                                     or 'IWM_RATE_6M_PLCP' in body
                                                     or 'IWM_LAST_NON_HT_RATE' in body)):
            emit(lines[i:j+1])
        i = j + 1
        continue
    m = re.match(r'^static inline .*\b(IWM_\w+)\(', l)
    if m:
        j = i
        while lines[j] != '}':
            j += 1
        emit(lines[i:j+1])
        i = j + 1
        continue
    m = re.match(r'^#define\s+(IWM_\w+)', l)
    if m and not DROP.match(m.group(1)):
        blk = [l]
        while blk[-1].rstrip().endswith('\\'):
            i += 1
            blk.append(lines[i])
        out_lines.extend(blk)
        i += 1
        continue
    if m:   # dropped define, skip continuation
        while lines[i].rstrip().endswith('\\'):
            i += 1
        i += 1
        continue
    i += 1

text = '\n'.join(out_lines)
text = re.sub(r'\n{3,}', '\n\n', text)
text = text.replace('IWM_', 'IWL_').replace('iwm_', 'iwl_')

hdr = '''/*
 * Intel Wireless-AC 9560 ("iwlng") firmware/hardware interface definitions.
 *
 * GENERATED by tools/genreg.py from OpenBSD sys/dev/pci/if_iwmreg.h.
 * Do not edit by hand; edit the generator and regenerate instead.
 *
 * The definitions describe Intel's documented firmware/host interface and
 * are distributed under the BSD license reproduced below.
 *
 ******************************************************************************
 *
 * Copyright(c) 2005 - 2014 Intel Corporation. All rights reserved.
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

#ifndef _IF_IWLNGREG_H_
#define _IF_IWLNGREG_H_

'''
open(out, 'w').write(hdr + text.strip() + '\n\n#endif /* _IF_IWLNGREG_H_ */\n')
print("wrote", out, len(text.split('\n')), "lines")
