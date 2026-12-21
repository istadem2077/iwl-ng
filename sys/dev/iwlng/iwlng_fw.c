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
 * iwlng(4) firmware handling: TLV image parsing, CPU2 paging, the PHY
 * calibration database and NVM (EEPROM/OTP) parsing.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/endian.h>
#include <sys/firmware.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/mbuf.h>
#include <sys/mutex.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/taskqueue.h>

#include <machine/bus.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>
#include <net80211/ieee80211_regdomain.h>
#include <net80211/ieee80211_radiotap.h>

#include <dev/iwlng/if_iwlngreg.h>
#include <dev/iwlng/if_iwlngvar.h>

static char iwl_fw_override[64];
TUNABLE_STR("hw.iwlng.firmware", iwl_fw_override, sizeof(iwl_fw_override));

static const uint8_t iwl_nvm_channels_8000[IWL_NUM_CHANNELS_8000] = {
	/* 2.4 GHz */
	1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14,
	/* 5 GHz */
	36, 40, 44, 48, 52, 56, 60, 64, 68, 72, 76, 80, 84, 88, 92,
	96, 100, 104, 108, 112, 116, 120, 124, 128, 132, 136, 140, 144,
	149, 153, 157, 161, 165, 169, 173, 177, 181
};

uint8_t
iwl_lookup_cmd_ver(struct iwl_softc *sc, uint8_t grp, uint8_t cmd)
{
	const struct iwl_fw_cmd_version *entry;
	int i;

	for (i = 0; i < sc->n_cmd_versions; i++) {
		entry = &sc->cmd_versions[i];
		if (entry->group == grp && entry->cmd == cmd)
			return (entry->cmd_ver);
	}

	return (IWL_FW_CMD_VER_UNKNOWN);
}

/*
 * Firmware image parsing.
 */

static int
iwl_firmware_store_section(struct iwl_softc *sc, enum iwl_ucode_type type,
    const uint8_t *data, size_t dlen)
{
	struct iwl_fw_img *fws;
	struct iwl_fw_sect *fwone;

	if (type >= IWL_UCODE_TYPE_MAX)
		return (EINVAL);
	if (dlen < sizeof(uint32_t))
		return (EINVAL);

	fws = &sc->sc_fw.img[type];
	if (fws->nsect >= IWL_UCODE_SECT_MAX)
		return (EINVAL);

	fwone = &fws->sect[fws->nsect];

	/* first 32bit are device load offset */
	memcpy(&fwone->devoff, data, sizeof(uint32_t));
	fwone->devoff = le32toh(fwone->devoff);

	/* rest is data */
	fwone->data = data + sizeof(uint32_t);
	fwone->len = dlen - sizeof(uint32_t);

	fws->nsect++;

	return (0);
}

struct iwl_tlv_calib_data {
	uint32_t ucode_type;
	struct iwl_tlv_calib_ctrl calib;
} __packed;

static int
iwl_set_default_calib(struct iwl_softc *sc, const void *data)
{
	const struct iwl_tlv_calib_data *def_calib = data;
	uint32_t ucode_type = le32toh(def_calib->ucode_type);

	if (ucode_type >= IWL_UCODE_TYPE_MAX)
		return (EINVAL);

	sc->sc_default_calib[ucode_type].flow_trigger =
	    def_calib->calib.flow_trigger;
	sc->sc_default_calib[ucode_type].event_trigger =
	    def_calib->calib.event_trigger;

	return (0);
}

void
iwl_fw_info_free(struct iwl_fw_info *fw)
{
	if (fw->fw_fp != NULL)
		firmware_put(fw->fw_fp, FIRMWARE_UNLOAD);
	fw->fw_fp = NULL;
	memset(fw->img, 0, sizeof(fw->img));
}

static const struct firmware *
iwl_firmware_get(struct iwl_softc *sc)
{
	const struct firmware *fwp;
	const char *names[3];
	int i, n = 0;

	if (iwl_fw_override[0] != '\0')
		names[n++] = iwl_fw_override;
	names[n++] = IWL_FW_NAME_9000;
	names[n++] = IWL_FW_NAME_9000_ALT;

	for (i = 0; i < n; i++) {
		fwp = firmware_get_flags(names[i], FIRMWARE_GET_NOWARN);
		if (fwp != NULL) {
			sc->sc_fw.fw_name = names[i];
			return (fwp);
		}
	}
	device_printf(sc->sc_dev, "could not load firmware image \"%s\"; "
	    "install the iwlwifi 9000 firmware (e.g. the "
	    "wifi-firmware-iwlwifi-kmod-9000 package, or copy %s to "
	    "/boot/firmware/)\n", IWL_FW_NAME_9000, IWL_FW_NAME_9000);
	return (NULL);
}

/*
 * Read and parse the TLV firmware image.  The image stays referenced
 * until detach since the section pointers point straight into it.
 */
int
iwl_read_firmware(struct iwl_softc *sc)
{
	struct iwl_fw_info *fw = &sc->sc_fw;
	const struct iwl_tlv_ucode_header *uhdr;
	const struct iwl_ucode_tlv *tlv;
	const struct firmware *fwp;
	const uint8_t *data, *tlv_data;
	uint32_t tlv_len, tlv_type, paging_mem_size;
	size_t len;
	int error = 0;

	if (fw->fw_fp != NULL)
		return (0);

	fwp = iwl_firmware_get(sc);
	if (fwp == NULL)
		return (ENOENT);
	fw->fw_fp = fwp;

	sc->sc_capaflags = 0;
	sc->sc_capa_max_probe_len = IWL_SCAN_OFFLOAD_PROBE_REQ_SIZE;
	sc->sc_capa_n_scan_channels = 40;
	memset(sc->sc_enabled_capa, 0, sizeof(sc->sc_enabled_capa));
	memset(sc->sc_ucode_api, 0, sizeof(sc->sc_ucode_api));
	sc->n_cmd_versions = 0;

	if (fwp->datasize < sizeof(*uhdr)) {
		error = EINVAL;
		goto out;
	}
	uhdr = (const void *)fwp->data;
	if (uhdr->zero != 0 || le32toh(uhdr->magic) != IWL_TLV_UCODE_MAGIC) {
		device_printf(sc->sc_dev, "invalid firmware %s\n",
		    fw->fw_name);
		error = EINVAL;
		goto out;
	}

	snprintf(sc->sc_fwver, sizeof(sc->sc_fwver), "%u.%u (API ver %u)",
	    IWL_UCODE_MAJOR(le32toh(uhdr->ver)),
	    IWL_UCODE_MINOR(le32toh(uhdr->ver)),
	    IWL_UCODE_API(le32toh(uhdr->ver)));

	data = uhdr->data;
	len = fwp->datasize - sizeof(*uhdr);

	while (len >= sizeof(*tlv)) {
		len -= sizeof(*tlv);
		tlv = (const void *)data;

		tlv_len = le32toh(tlv->length);
		tlv_type = le32toh(tlv->type);
		tlv_data = tlv->data;

		if (len < tlv_len) {
			device_printf(sc->sc_dev,
			    "firmware too short: %zu bytes\n", len);
			error = EINVAL;
			goto parse_out;
		}

		switch (tlv_type) {
		case IWL_UCODE_TLV_PROBE_MAX_LEN:
			if (tlv_len < sizeof(uint32_t)) {
				error = EINVAL;
				goto parse_out;
			}
			sc->sc_capa_max_probe_len =
			    le32toh(*(const uint32_t *)tlv_data);
			if (sc->sc_capa_max_probe_len >
			    IWL_SCAN_OFFLOAD_PROBE_REQ_SIZE) {
				error = EINVAL;
				goto parse_out;
			}
			break;
		case IWL_UCODE_TLV_PAN:
			if (tlv_len) {
				error = EINVAL;
				goto parse_out;
			}
			sc->sc_capaflags |= IWL_UCODE_TLV_FLAGS_PAN;
			break;
		case IWL_UCODE_TLV_FLAGS:
			if (tlv_len < sizeof(uint32_t)) {
				error = EINVAL;
				goto parse_out;
			}
			/*
			 * Apparently there can be many flags, but the
			 * only ones that matter fit in the first 32 bits.
			 */
			sc->sc_capaflags = le32toh(*(const uint32_t *)tlv_data);
			break;
		case IWL_UCODE_TLV_CSCHEME:
			/* No hardware crypto offload; ignore cipher schemes. */
			break;
		case IWL_UCODE_TLV_NUM_OF_CPU: {
			uint32_t num_cpu;
			if (tlv_len != sizeof(uint32_t)) {
				error = EINVAL;
				goto parse_out;
			}
			num_cpu = le32toh(*(const uint32_t *)tlv_data);
			if (num_cpu < 1 || num_cpu > 2) {
				error = EINVAL;
				goto parse_out;
			}
			if (num_cpu == 2) {
				int t;
				for (t = 0; t < IWL_UCODE_TYPE_MAX; t++)
					fw->img[t].is_dual_cpus = 1;
			}
			break;
		}
		case IWL_UCODE_TLV_SEC_RT:
			error = iwl_firmware_store_section(sc,
			    IWL_UCODE_TYPE_REGULAR, tlv_data, tlv_len);
			if (error != 0)
				goto parse_out;
			break;
		case IWL_UCODE_TLV_SEC_INIT:
			error = iwl_firmware_store_section(sc,
			    IWL_UCODE_TYPE_INIT, tlv_data, tlv_len);
			if (error != 0)
				goto parse_out;
			break;
		case IWL_UCODE_TLV_SEC_WOWLAN:
			error = iwl_firmware_store_section(sc,
			    IWL_UCODE_TYPE_WOW, tlv_data, tlv_len);
			if (error != 0)
				goto parse_out;
			break;
		case IWL_UCODE_TLV_DEF_CALIB:
			if (tlv_len != sizeof(struct iwl_tlv_calib_data)) {
				error = EINVAL;
				goto parse_out;
			}
			error = iwl_set_default_calib(sc, tlv_data);
			if (error != 0)
				goto parse_out;
			break;
		case IWL_UCODE_TLV_PHY_SKU:
			if (tlv_len != sizeof(uint32_t)) {
				error = EINVAL;
				goto parse_out;
			}
			sc->sc_fw_phy_config =
			    le32toh(*(const uint32_t *)tlv_data);
			break;

		case IWL_UCODE_TLV_API_CHANGES_SET: {
			const struct iwl_ucode_api *api;
			int idx, i;
			if (tlv_len != sizeof(*api)) {
				error = EINVAL;
				goto parse_out;
			}
			api = (const struct iwl_ucode_api *)tlv_data;
			idx = le32toh(api->api_index);
			if (idx >= howmany(IWL_NUM_UCODE_TLV_API, 32))
				break;	/* unknown future API bits */
			for (i = 0; i < 32; i++) {
				if ((le32toh(api->api_flags) & (1U << i)) == 0)
					continue;
				setbit(sc->sc_ucode_api, i + (32 * idx));
			}
			break;
		}

		case IWL_UCODE_TLV_ENABLED_CAPABILITIES: {
			const struct iwl_ucode_capa *capa;
			int idx, i;
			if (tlv_len != sizeof(*capa)) {
				error = EINVAL;
				goto parse_out;
			}
			capa = (const struct iwl_ucode_capa *)tlv_data;
			idx = le32toh(capa->api_index);
			if (idx >= howmany(IWL_NUM_UCODE_TLV_CAPA, 32))
				break;
			for (i = 0; i < 32; i++) {
				if ((le32toh(capa->api_capa) & (1U << i)) == 0)
					continue;
				setbit(sc->sc_enabled_capa, i + (32 * idx));
			}
			break;
		}

		case IWL_UCODE_TLV_CMD_VERSIONS:
			if (tlv_len % sizeof(struct iwl_fw_cmd_version)) {
				tlv_len /= sizeof(struct iwl_fw_cmd_version);
				tlv_len *= sizeof(struct iwl_fw_cmd_version);
			}
			if (sc->n_cmd_versions != 0) {
				error = EINVAL;
				goto parse_out;
			}
			if (tlv_len > sizeof(sc->cmd_versions)) {
				error = EINVAL;
				goto parse_out;
			}
			memcpy(&sc->cmd_versions[0], tlv_data, tlv_len);
			sc->n_cmd_versions =
			    tlv_len / sizeof(struct iwl_fw_cmd_version);
			break;

		case IWL_UCODE_TLV_SDIO_ADMA_ADDR:
		case IWL_UCODE_TLV_FW_GSCAN_CAPA:
			/* ignore, not used by current driver */
			break;

		case IWL_UCODE_TLV_SEC_RT_USNIFFER:
			error = iwl_firmware_store_section(sc,
			    IWL_UCODE_TYPE_REGULAR_USNIFFER, tlv_data,
			    tlv_len);
			if (error != 0)
				goto parse_out;
			break;

		case IWL_UCODE_TLV_PAGING:
			if (tlv_len != sizeof(uint32_t)) {
				error = EINVAL;
				goto parse_out;
			}
			paging_mem_size = le32toh(*(const uint32_t *)tlv_data);
			if (paging_mem_size > IWL_MAX_PAGING_IMAGE_SIZE ||
			    (paging_mem_size & (IWL_FW_PAGING_SIZE - 1))) {
				error = EINVAL;
				goto parse_out;
			}
			fw->img[IWL_UCODE_TYPE_REGULAR].paging_mem_size =
			    paging_mem_size;
			fw->img[IWL_UCODE_TYPE_REGULAR_USNIFFER].paging_mem_size =
			    paging_mem_size;
			break;

		case IWL_UCODE_TLV_N_SCAN_CHANNELS:
			if (tlv_len != sizeof(uint32_t)) {
				error = EINVAL;
				goto parse_out;
			}
			sc->sc_capa_n_scan_channels =
			  le32toh(*(const uint32_t *)tlv_data);
			if (sc->sc_capa_n_scan_channels >
			    IWL_MAX_SCAN_CHANNELS) {
				error = ERANGE;
				goto parse_out;
			}
			break;

		case IWL_UCODE_TLV_FW_VERSION:
			if (tlv_len != sizeof(uint32_t) * 3) {
				error = EINVAL;
				goto parse_out;
			}
			snprintf(sc->sc_fwver, sizeof(sc->sc_fwver),
			    "%u.%u.%u",
			    le32toh(((const uint32_t *)tlv_data)[0]),
			    le32toh(((const uint32_t *)tlv_data)[1]),
			    le32toh(((const uint32_t *)tlv_data)[2]));
			break;

		default:
			/*
			 * Debug TLVs, memory segment descriptions, hardware
			 * type, and anything newer firmware may add are not
			 * needed to operate the device.
			 */
			IWL_DPRINTF(sc, IWL_DEBUG_FW,
			    "ignoring firmware TLV type 0x%x len %u\n",
			    tlv_type, tlv_len);
			break;
		}

		/*
		 * Check for size_t overflow and ignore missing padding at
		 * end of firmware file.
		 */
		if (roundup(tlv_len, 4) > len)
			break;

		len -= roundup(tlv_len, 4);
		data += sizeof(*tlv) + roundup(tlv_len, 4);
	}

	KASSERT(error == 0, ("unhandled error"));

	if (fw->img[IWL_UCODE_TYPE_REGULAR].nsect == 0 ||
	    fw->img[IWL_UCODE_TYPE_INIT].nsect == 0) {
		device_printf(sc->sc_dev,
		    "firmware %s lacks INIT or runtime image\n", fw->fw_name);
		error = EINVAL;
		goto out;
	}
	if (!iwl_fw_has_capa(sc, IWL_UCODE_TLV_CAPA_UMAC_SCAN) ||
	    !iwl_fw_has_capa(sc, IWL_UCODE_TLV_CAPA_DQA_SUPPORT)) {
		device_printf(sc->sc_dev, "firmware %s is too old "
		    "(UMAC scan and DQA support are required)\n",
		    fw->fw_name);
		error = ENOTSUP;
		goto out;
	}

parse_out:
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "firmware parse error %d, section type %d\n",
		    error, tlv_type);
	}
out:
	if (error != 0)
		iwl_fw_info_free(fw);
	return (error);
}

/*
 * Firmware paging (CPU2 image pages live in host memory).
 */

void
iwl_free_fw_paging(struct iwl_softc *sc)
{
	int i;

	if (sc->fw_paging_db[0].block.vaddr == NULL)
		return;

	for (i = 0; i < IWL_NUM_FW_PAGING_BLOCKS; i++)
		iwl_dma_contig_free(&sc->fw_paging_db[i].block);

	memset(sc->fw_paging_db, 0, sizeof(sc->fw_paging_db));
}

static int
iwl_fill_paging_mem(struct iwl_softc *sc, const struct iwl_fw_img *image)
{
	int sec_idx, idx;
	uint32_t offset = 0;

	/*
	 * find where is the paging image start point:
	 * if CPU2 exist and it's in paging format, then the image looks like:
	 * CPU1 sections (2 or more)
	 * CPU1_CPU2_SEPARATOR_SECTION delimiter - separate between CPU1 to CPU2
	 * CPU2 sections (not paged)
	 * PAGING_SEPARATOR_SECTION delimiter - separate between CPU2
	 * non paged to CPU2 paging sec
	 * CPU2 paging CSS
	 * CPU2 paging image (including instruction and data)
	 */
	for (sec_idx = 0; sec_idx < image->nsect; sec_idx++) {
		if (image->sect[sec_idx].devoff ==
		    IWL_PAGING_SEPARATOR_SECTION) {
			sec_idx++;
			break;
		}
	}

	/*
	 * If paging is enabled there should be at least 2 more sections left
	 * (one for CSS and one for Paging data)
	 */
	if (sec_idx >= image->nsect - 1) {
		device_printf(sc->sc_dev,
		    "paging: missing CSS and/or paging sections\n");
		iwl_free_fw_paging(sc);
		return (EINVAL);
	}

	/* copy the CSS block to the dram (the block itself is pre-zeroed) */
	if (image->sect[sec_idx].len > sc->fw_paging_db[0].size) {
		iwl_free_fw_paging(sc);
		return (EINVAL);
	}
	memcpy(sc->fw_paging_db[0].block.vaddr, image->sect[sec_idx].data,
	    image->sect[sec_idx].len);

	sec_idx++;

	/*
	 * copy the paging blocks to the dram
	 * loop index start from 1 since that CSS block already copied to dram
	 * and CSS index is 0.
	 * loop stop at num_of_paging_blk since that last block is not full.
	 */
	if (image->sect[sec_idx].len < image->paging_mem_size) {
		iwl_free_fw_paging(sc);
		return (EINVAL);
	}
	for (idx = 1; idx < sc->num_of_paging_blk; idx++) {
		memcpy(sc->fw_paging_db[idx].block.vaddr,
		    (const uint8_t *)image->sect[sec_idx].data + offset,
		    sc->fw_paging_db[idx].size);
		offset += sc->fw_paging_db[idx].size;
	}

	/* copy the last paging block */
	if (sc->num_of_pages_in_last_blk > 0) {
		memcpy(sc->fw_paging_db[idx].block.vaddr,
		    (const uint8_t *)image->sect[sec_idx].data + offset,
		    IWL_FW_PAGING_SIZE * sc->num_of_pages_in_last_blk);
	}

	return (0);
}

static int
iwl_alloc_fw_paging_mem(struct iwl_softc *sc, const struct iwl_fw_img *image)
{
	int blk_idx = 0;
	int error, num_of_pages;

	if (sc->fw_paging_db[0].block.vaddr != NULL)
		return (0);

	num_of_pages = image->paging_mem_size / IWL_FW_PAGING_SIZE;
	sc->num_of_paging_blk = ((num_of_pages - 1) /
	    IWL_NUM_OF_PAGE_PER_GROUP) + 1;
	sc->num_of_pages_in_last_blk = num_of_pages -
	    IWL_NUM_OF_PAGE_PER_GROUP * (sc->num_of_paging_blk - 1);
	if (sc->num_of_paging_blk + 1 > IWL_NUM_FW_PAGING_BLOCKS)
		return (EINVAL);

	/*
	 * Allocate CSS and paging blocks in dram.
	 */
	error = iwl_dma_contig_alloc(sc->sc_dmat, &sc->fw_paging_db[0].block,
	    IWL_FW_PAGING_SIZE, 4096);
	if (error != 0) {
		iwl_free_fw_paging(sc);
		return (ENOMEM);
	}
	sc->fw_paging_db[0].size = IWL_FW_PAGING_SIZE;

	for (blk_idx = 1; blk_idx < sc->num_of_paging_blk + 1; blk_idx++) {
		/* allocate block of PAGING_BLOCK_SIZE (32K) */
		error = iwl_dma_contig_alloc(sc->sc_dmat,
		    &sc->fw_paging_db[blk_idx].block, IWL_PAGING_BLOCK_SIZE,
		    4096);
		if (error != 0) {
			iwl_free_fw_paging(sc);
			return (ENOMEM);
		}
		sc->fw_paging_db[blk_idx].size = IWL_PAGING_BLOCK_SIZE;
	}

	return (0);
}

int
iwl_save_fw_paging(struct iwl_softc *sc, const struct iwl_fw_img *fw)
{
	int error;

	error = iwl_alloc_fw_paging_mem(sc, fw);
	if (error != 0)
		return (error);

	return (iwl_fill_paging_mem(sc, fw));
}

/* send paging cmd to FW in case CPU2 has paging image */
int
iwl_send_paging_cmd(struct iwl_softc *sc, const struct iwl_fw_img *fw)
{
	struct iwl_fw_paging_cmd fw_paging_cmd = {
		.flags = htole32(IWL_PAGING_CMD_IS_SECURED |
		    IWL_PAGING_CMD_IS_ENABLED |
		    (sc->num_of_pages_in_last_blk <<
		    IWL_PAGING_CMD_NUM_OF_PAGES_IN_LAST_GRP_POS)),
		.block_size = htole32(IWL_BLOCK_2_EXP_SIZE),
		.block_num = htole32(sc->num_of_paging_blk),
	};
	int blk_idx;

	/* loop for all paging blocks + CSS block */
	for (blk_idx = 0; blk_idx < sc->num_of_paging_blk + 1; blk_idx++) {
		struct iwl_dma_info *blk = &sc->fw_paging_db[blk_idx].block;

		fw_paging_cmd.device_phy_addr[blk_idx] =
		    htole32(blk->paddr >> IWL_PAGE_2_EXP_SIZE);
		bus_dmamap_sync(blk->tag, blk->map,
		    BUS_DMASYNC_PREWRITE | BUS_DMASYNC_PREREAD);
	}

	return (iwl_send_cmd_pdu(sc,
	    iwl_cmd_id(IWL_FW_PAGING_BLOCK_CMD, IWL_LONG_GROUP, 0),
	    0, sizeof(fw_paging_cmd), &fw_paging_cmd));
}

/*
 * PHY database: calibration results delivered by the INIT firmware which
 * must be handed back to the runtime firmware.
 */

static struct iwl_phy_db_entry *
iwl_phy_db_get_section(struct iwl_softc *sc, uint16_t type, uint16_t chg_id)
{
	struct iwl_phy_db *phy_db = &sc->sc_phy_db;

	if (type >= IWL_PHY_DB_MAX)
		return (NULL);

	switch (type) {
	case IWL_PHY_DB_CFG:
		return (&phy_db->cfg);
	case IWL_PHY_DB_CALIB_NCH:
		return (&phy_db->calib_nch);
	case IWL_PHY_DB_CALIB_CHG_PAPD:
		if (chg_id >= IWL_PHY_DB_MAX_GROUPS)
			return (NULL);
		if (chg_id >= phy_db->n_papd)
			phy_db->n_papd = chg_id + 1;
		return (&phy_db->papd[chg_id]);
	case IWL_PHY_DB_CALIB_CHG_TXP:
		if (chg_id >= IWL_PHY_DB_MAX_GROUPS)
			return (NULL);
		if (chg_id >= phy_db->n_txp)
			phy_db->n_txp = chg_id + 1;
		return (&phy_db->txp[chg_id]);
	default:
		return (NULL);
	}
}

int
iwl_phy_db_set_section(struct iwl_softc *sc,
    const struct iwl_calib_res_notif_phy_db *phy_db_notif, size_t maxlen)
{
	uint16_t type = le16toh(phy_db_notif->type);
	uint16_t size = le16toh(phy_db_notif->length);
	struct iwl_phy_db_entry *entry;
	uint16_t chg_id = 0;

	if (size + sizeof(*phy_db_notif) > maxlen)
		return (EINVAL);

	if (type == IWL_PHY_DB_CALIB_CHG_PAPD ||
	    type == IWL_PHY_DB_CALIB_CHG_TXP) {
		if (size < sizeof(uint16_t))
			return (EINVAL);
		chg_id = le16dec(phy_db_notif->data);
	}

	entry = iwl_phy_db_get_section(sc, type, chg_id);
	if (entry == NULL)
		return (EINVAL);

	if (entry->data != NULL)
		free(entry->data, M_DEVBUF);
	entry->data = malloc(size, M_DEVBUF, M_NOWAIT);
	if (entry->data == NULL) {
		entry->size = 0;
		return (ENOMEM);
	}
	memcpy(entry->data, phy_db_notif->data, size);
	entry->size = size;

	return (0);
}

void
iwl_phy_db_free(struct iwl_softc *sc)
{
	struct iwl_phy_db *phy_db = &sc->sc_phy_db;
	int i;

	free(phy_db->cfg.data, M_DEVBUF);
	free(phy_db->calib_nch.data, M_DEVBUF);
	for (i = 0; i < IWL_PHY_DB_MAX_GROUPS; i++) {
		free(phy_db->papd[i].data, M_DEVBUF);
		free(phy_db->txp[i].data, M_DEVBUF);
	}
	memset(phy_db, 0, sizeof(*phy_db));
}

static int
iwl_send_phy_db_cmd(struct iwl_softc *sc, uint16_t type, uint16_t length,
    const void *data)
{
	struct iwl_phy_db_cmd phy_db_cmd;
	struct iwl_host_cmd cmd = {
		.id = IWL_PHY_DB_CMD,
		.flags = IWL_CMD_ASYNC,
	};

	phy_db_cmd.type = htole16(type);
	phy_db_cmd.length = htole16(length);

	cmd.data[0] = &phy_db_cmd;
	cmd.len[0] = sizeof(struct iwl_phy_db_cmd);
	cmd.data[1] = data;
	cmd.len[1] = length;

	return (iwl_send_cmd(sc, &cmd));
}

static int
iwl_phy_db_send_entry(struct iwl_softc *sc, uint16_t type,
    const struct iwl_phy_db_entry *entry)
{
	if (entry->size == 0 || entry->data == NULL)
		return (0);
	return (iwl_send_phy_db_cmd(sc, type, entry->size, entry->data));
}

int
iwl_send_phy_db_data(struct iwl_softc *sc)
{
	struct iwl_phy_db *phy_db = &sc->sc_phy_db;
	int error, i;

	if (phy_db->cfg.size == 0 || phy_db->calib_nch.size == 0) {
		device_printf(sc->sc_dev, "PHY DB is incomplete\n");
		return (EINVAL);
	}

	/* Send PHY DB CFG section */
	if ((error = iwl_phy_db_send_entry(sc, IWL_PHY_DB_CFG,
	    &phy_db->cfg)) != 0)
		return (error);

	/* Send PHY DB CALIB_NCH section */
	if ((error = iwl_phy_db_send_entry(sc, IWL_PHY_DB_CALIB_NCH,
	    &phy_db->calib_nch)) != 0)
		return (error);

	/* Send all the TXP channel specific data */
	for (i = 0; i < phy_db->n_papd; i++) {
		if ((error = iwl_phy_db_send_entry(sc,
		    IWL_PHY_DB_CALIB_CHG_PAPD, &phy_db->papd[i])) != 0)
			return (error);
	}

	/* Send all the TXP channel specific data */
	for (i = 0; i < phy_db->n_txp; i++) {
		if ((error = iwl_phy_db_send_entry(sc,
		    IWL_PHY_DB_CALIB_CHG_TXP, &phy_db->txp[i])) != 0)
			return (error);
	}

	return (0);
}

/*
 * NVM.
 */

static const int iwl_nvm_to_read[] = {
	IWL_NVM_SECTION_TYPE_SW,
	IWL_NVM_SECTION_TYPE_REGULATORY,
	IWL_NVM_SECTION_TYPE_CALIBRATION,
	IWL_NVM_SECTION_TYPE_PRODUCTION,
	IWL_NVM_SECTION_TYPE_HW_8000,
	IWL_NVM_SECTION_TYPE_MAC_OVERRIDE,
	IWL_NVM_SECTION_TYPE_PHY_SKU,
};

#define	IWL_NVM_DEFAULT_CHUNK_SIZE	(2 * 1024)
#define	IWL_NVM_READ_OPCODE		0
#define	IWL_READ_NVM_CHUNK_NOT_VALID_ADDRESS 1

struct iwl_nvm_section {
	uint16_t	length;
	uint8_t		*data;
};

static int
iwl_nvm_read_chunk(struct iwl_softc *sc, uint16_t section, uint16_t offset,
    uint16_t length, uint8_t *data, uint16_t *len)
{
	struct iwl_nvm_access_cmd nvm_access_cmd = {
		.offset = htole16(offset),
		.length = htole16(length),
		.type = htole16(section),
		.op_code = IWL_NVM_READ_OPCODE,
	};
	struct iwl_nvm_access_resp *nvm_resp;
	struct iwl_rx_packet *pkt;
	struct iwl_host_cmd cmd = {
		.id = IWL_NVM_ACCESS_CMD,
		.flags = (IWL_CMD_WANT_RESP | IWL_CMD_SEND_IN_RFKILL),
		.resp_pkt_len = IWL_CMD_RESP_MAX,
		.data = { &nvm_access_cmd, },
	};
	int error, offset_read;
	size_t bytes_read;
	uint8_t *resp_data;

	cmd.len[0] = sizeof(struct iwl_nvm_access_cmd);

	error = iwl_send_cmd(sc, &cmd);
	if (error != 0)
		return (error);

	pkt = cmd.resp_pkt;
	if (pkt == NULL || (pkt->hdr.flags & IWL_CMD_FAILED_MSK)) {
		error = EIO;
		goto exit;
	}

	/* Extract NVM response */
	nvm_resp = (void *)pkt->data;
	if (iwl_rx_packet_payload_len(pkt) < sizeof(*nvm_resp)) {
		error = EIO;
		goto exit;
	}

	error = le16toh(nvm_resp->status);
	bytes_read = le16toh(nvm_resp->length);
	offset_read = le16toh(nvm_resp->offset);
	resp_data = nvm_resp->data;
	if (error != 0) {
		/*
		 * Reading past the end of a section whose size is a
		 * multiple of the chunk size is not an error.
		 */
		if (offset != 0 &&
		    error == IWL_READ_NVM_CHUNK_NOT_VALID_ADDRESS) {
			*len = 0;
			error = 0;
		} else
			error = EINVAL;
		goto exit;
	}

	if (offset_read != offset) {
		error = EINVAL;
		goto exit;
	}

	if (bytes_read > length ||
	    bytes_read + sizeof(*nvm_resp) > iwl_rx_packet_payload_len(pkt)) {
		error = EINVAL;
		goto exit;
	}

	memcpy(data + offset, resp_data, bytes_read);
	*len = bytes_read;

exit:
	iwl_free_resp(sc, &cmd);
	return (error);
}

/*
 * Reads an NVM section completely.
 * NICs prior to 7000 family doesn't have a real NVM, but just read
 * section 0 which is the EEPROM. Because the EEPROM reading is unlimited
 * by uCode, we need to manually check in this case that we don't
 * overflow and try to read more than the EEPROM size.
 */
static int
iwl_nvm_read_section(struct iwl_softc *sc, uint16_t section, uint8_t *data,
    uint16_t *len, size_t max_len)
{
	uint16_t chunklen, seglen;
	int error = 0;

	chunklen = seglen = IWL_NVM_DEFAULT_CHUNK_SIZE;
	*len = 0;

	/* Read NVM chunks until exhausted (reading less than requested) */
	while (seglen == chunklen && *len < max_len) {
		chunklen = MIN(IWL_NVM_DEFAULT_CHUNK_SIZE, max_len - *len);
		error = iwl_nvm_read_chunk(sc,
		    section, *len, chunklen, data, &seglen);
		if (error != 0)
			return (error);

		*len += seglen;
	}

	return (error);
}

uint8_t
iwl_fw_valid_tx_ant(struct iwl_softc *sc)
{
	uint8_t tx_ant;

	tx_ant = ((sc->sc_fw_phy_config & IWL_FW_PHY_CFG_TX_CHAIN)
	    >> IWL_FW_PHY_CFG_TX_CHAIN_POS);

	if (sc->sc_nvm.valid_tx_ant)
		tx_ant &= sc->sc_nvm.valid_tx_ant;

	return (tx_ant);
}

uint8_t
iwl_fw_valid_rx_ant(struct iwl_softc *sc)
{
	uint8_t rx_ant;

	rx_ant = ((sc->sc_fw_phy_config & IWL_FW_PHY_CFG_RX_CHAIN)
	    >> IWL_FW_PHY_CFG_RX_CHAIN_POS);

	if (sc->sc_nvm.valid_rx_ant)
		rx_ant &= sc->sc_nvm.valid_rx_ant;

	return (rx_ant);
}

static int
iwl_is_valid_mac_addr(const uint8_t *addr)
{
	static const uint8_t reserved_mac[] = {
		0x02, 0xcc, 0xaa, 0xff, 0xee, 0x00
	};
	static const uint8_t zero[IEEE80211_ADDR_LEN];

	return (memcmp(reserved_mac, addr, IEEE80211_ADDR_LEN) != 0 &&
	    !IEEE80211_ADDR_EQ(ieee80211broadcastaddr, addr) &&
	    !IEEE80211_ADDR_EQ(zero, addr) &&
	    !IEEE80211_IS_MULTICAST(addr));
}

static void
iwl_set_hw_address_8000(struct iwl_softc *sc, struct iwl_nvm_data *data,
    const uint16_t *mac_override, const uint16_t *nvm_hw)
{
	const uint8_t *hw_addr;

	if (mac_override) {
		hw_addr = (const uint8_t *)(mac_override +
		    IWL_MAC_ADDRESS_OVERRIDE_8000);

		/*
		 * Store the MAC address from MAO section.
		 * No byte swapping is required in MAO section
		 */
		memcpy(data->hw_addr, hw_addr, IEEE80211_ADDR_LEN);

		/*
		 * Force the use of the OTP MAC address in case of reserved MAC
		 * address in the NVM, or if address is given but invalid.
		 */
		if (iwl_is_valid_mac_addr(data->hw_addr))
			return;
	}

	if (nvm_hw) {
		/* Read the mac address from WFMP registers. */
		uint32_t mac_addr0, mac_addr1;

		if (!iwl_nic_lock(sc))
			goto out;
		mac_addr0 = htole32(iwl_read_prph(sc, IWL_WFMP_MAC_ADDR_0));
		mac_addr1 = htole32(iwl_read_prph(sc, IWL_WFMP_MAC_ADDR_1));
		iwl_nic_unlock(sc);

		hw_addr = (const uint8_t *)&mac_addr0;
		data->hw_addr[0] = hw_addr[3];
		data->hw_addr[1] = hw_addr[2];
		data->hw_addr[2] = hw_addr[1];
		data->hw_addr[3] = hw_addr[0];

		hw_addr = (const uint8_t *)&mac_addr1;
		data->hw_addr[4] = hw_addr[1];
		data->hw_addr[5] = hw_addr[0];

		return;
	}
out:
	device_printf(sc->sc_dev, "mac address not found\n");
	memset(data->hw_addr, 0, sizeof(data->hw_addr));
}

static int
iwl_parse_nvm_sections(struct iwl_softc *sc, struct iwl_nvm_section *sections)
{
	struct iwl_nvm_data *data = &sc->sc_nvm;
	const uint16_t *hw, *sw, *mac_override, *phy_sku, *regulatory;
	uint32_t sku, radio_cfg;
	uint16_t lar_config, lar_offset;
	int i, n_regulatory;

	if (sections[IWL_NVM_SECTION_TYPE_SW].data == NULL ||
	    sections[IWL_NVM_SECTION_TYPE_REGULATORY].data == NULL ||
	    sections[IWL_NVM_SECTION_TYPE_PHY_SKU].data == NULL) {
		device_printf(sc->sc_dev, "missing NVM sections\n");
		return (ENOENT);
	}
	if (sections[IWL_NVM_SECTION_TYPE_HW_8000].data == NULL &&
	    sections[IWL_NVM_SECTION_TYPE_MAC_OVERRIDE].data == NULL) {
		device_printf(sc->sc_dev, "no MAC address in NVM\n");
		return (ENOENT);
	}

	sw = (const uint16_t *)sections[IWL_NVM_SECTION_TYPE_SW].data;
	hw = (const uint16_t *)sections[IWL_NVM_SECTION_TYPE_HW_8000].data;
	mac_override = (const uint16_t *)
	    sections[IWL_NVM_SECTION_TYPE_MAC_OVERRIDE].data;
	phy_sku = (const uint16_t *)sections[IWL_NVM_SECTION_TYPE_PHY_SKU].data;
	regulatory = (const uint16_t *)
	    sections[IWL_NVM_SECTION_TYPE_REGULATORY].data;
	n_regulatory = sections[IWL_NVM_SECTION_TYPE_REGULATORY].length /
	    sizeof(uint16_t);

	if (sections[IWL_NVM_SECTION_TYPE_SW].length < 2 * sizeof(uint16_t) ||
	    sections[IWL_NVM_SECTION_TYPE_PHY_SKU].length <
	    (IWL_SKU_8000 + 2) * sizeof(uint16_t))
		return (EINVAL);

	data->nvm_version = le16toh(sw[IWL_NVM_VERSION]);

	radio_cfg = le32dec(phy_sku + IWL_RADIO_CFG_8000);
	data->radio_cfg_type = IWL_NVM_RF_CFG_TYPE_MSK_8000(radio_cfg);
	data->radio_cfg_step = IWL_NVM_RF_CFG_STEP_MSK_8000(radio_cfg);
	data->radio_cfg_dash = IWL_NVM_RF_CFG_DASH_MSK_8000(radio_cfg);
	data->radio_cfg_pnum = IWL_NVM_RF_CFG_PNUM_MSK_8000(radio_cfg);
	data->valid_tx_ant = IWL_NVM_RF_CFG_TX_ANT_MSK_8000(radio_cfg);
	data->valid_rx_ant = IWL_NVM_RF_CFG_RX_ANT_MSK_8000(radio_cfg);

	sku = le32dec(phy_sku + IWL_SKU_8000);
	data->sku_cap_band_24GHz_enable = sku & IWL_NVM_SKU_CAP_BAND_24GHZ;
	data->sku_cap_band_52GHz_enable = sku & IWL_NVM_SKU_CAP_BAND_52GHZ;
	data->sku_cap_11n_enable = sku & IWL_NVM_SKU_CAP_11N_ENABLE;
	data->sku_cap_11ac_enable = sku & IWL_NVM_SKU_CAP_11AC_ENABLE;
	data->sku_cap_mimo_disable = sku & IWL_NVM_SKU_CAP_MIMO_DISABLE;

	lar_offset = data->nvm_version < 0xE39 ?
	    IWL_NVM_LAR_OFFSET_8000_OLD : IWL_NVM_LAR_OFFSET_8000;
	if (lar_offset < n_regulatory) {
		lar_config = le16toh(regulatory[lar_offset]);
		data->lar_enabled = !!(lar_config & IWL_NVM_LAR_ENABLED_8000);
	}
	if (sections[IWL_NVM_SECTION_TYPE_SW].length >
	    IWL_N_HW_ADDRS_8000 * sizeof(uint16_t))
		data->n_hw_addrs = le16toh(sw[IWL_N_HW_ADDRS_8000]);

	iwl_set_hw_address_8000(sc, data, mac_override, hw);

	data->n_ch_flags = MIN(n_regulatory - IWL_NVM_CHANNELS_8000,
	    IWL_NUM_CHANNELS_8000);
	if (data->n_ch_flags < 0)
		data->n_ch_flags = 0;
	for (i = 0; i < data->n_ch_flags; i++)
		data->ch_flags[i] =
		    le16toh(regulatory[IWL_NVM_CHANNELS_8000 + i]);

	return (0);
}

int
iwl_nvm_init(struct iwl_softc *sc)
{
	struct iwl_nvm_section nvm_sections[IWL_NVM_NUM_OF_SECTIONS];
	int i, section, error = 0;
	uint16_t len;
	uint8_t *buf;
	const size_t bufsz = IWL_NVM_MAX_SECTION_SIZE;

	memset(nvm_sections, 0, sizeof(nvm_sections));

	buf = malloc(bufsz, M_DEVBUF, M_NOWAIT | M_ZERO);
	if (buf == NULL)
		return (ENOMEM);

	for (i = 0; i < nitems(iwl_nvm_to_read); i++) {
		section = iwl_nvm_to_read[i];
		KASSERT(section < nitems(nvm_sections), ("bad NVM section"));

		error = iwl_nvm_read_section(sc, section, buf, &len, bufsz);
		if (error != 0 || len == 0) {
			IWL_DPRINTF(sc, IWL_DEBUG_FW,
			    "NVM section %d unavailable (error %d)\n",
			    section, error);
			error = 0;
			continue;
		}
		nvm_sections[section].data = malloc(len, M_DEVBUF, M_NOWAIT);
		if (nvm_sections[section].data == NULL) {
			error = ENOMEM;
			break;
		}
		memcpy(nvm_sections[section].data, buf, len);
		nvm_sections[section].length = len;
	}
	free(buf, M_DEVBUF);
	if (error == 0)
		error = iwl_parse_nvm_sections(sc, nvm_sections);

	for (i = 0; i < IWL_NVM_NUM_OF_SECTIONS; i++)
		free(nvm_sections[i].data, M_DEVBUF);

	return (error);
}

/*
 * net80211 channel list from the NVM regulatory section.
 */
void
iwl_getradiocaps(struct ieee80211com *ic, int maxchans, int *nchans,
    struct ieee80211_channel chans[])
{
	struct iwl_softc *sc = ic->ic_softc;
	struct iwl_nvm_data *data = &sc->sc_nvm;
	uint8_t bands[IEEE80211_MODE_BYTES];
	uint32_t cflags;
	uint16_t ch_flags;
	int ch_idx, error;

	for (ch_idx = 0; ch_idx < data->n_ch_flags; ch_idx++) {
		ch_flags = data->ch_flags[ch_idx];
		if ((ch_flags & IWL_NVM_CHANNEL_VALID) == 0)
			continue;

		memset(bands, 0, sizeof(bands));
		if (ch_idx < IWL_NUM_2GHZ_CHANNELS) {
			if (!data->sku_cap_band_24GHz_enable)
				continue;
			setbit(bands, IEEE80211_MODE_11B);
			/* channel 14 is 11b only */
			if (iwl_nvm_channels_8000[ch_idx] != 14) {
				setbit(bands, IEEE80211_MODE_11G);
				if (data->sku_cap_11n_enable)
					setbit(bands, IEEE80211_MODE_11NG);
			}
		} else {
			if (!data->sku_cap_band_52GHz_enable)
				continue;
			setbit(bands, IEEE80211_MODE_11A);
			if (data->sku_cap_11n_enable)
				setbit(bands, IEEE80211_MODE_11NA);
		}

		cflags = 0;
		if ((ch_flags & IWL_NVM_CHANNEL_ACTIVE) == 0)
			cflags |= IEEE80211_CHAN_PASSIVE;
		if ((ch_flags & IWL_NVM_CHANNEL_IBSS) == 0)
			cflags |= IEEE80211_CHAN_NOADHOC;
		if (ch_flags & IWL_NVM_CHANNEL_RADAR)
			cflags |= IEEE80211_CHAN_DFS | IEEE80211_CHAN_NOADHOC;

		/* 20 MHz channels first; HT40 pairs are added below. */
		error = ieee80211_add_channel(chans, maxchans, nchans,
		    iwl_nvm_channels_8000[ch_idx], 0, 0, cflags, bands);
		if (error != 0 && error != EEXIST)
			break;
	}

	/* Second pass: HT40 channels need their 20 MHz pair present. */
	if (data->sku_cap_11n_enable) {
		for (ch_idx = 0; ch_idx < data->n_ch_flags; ch_idx++) {
			ch_flags = data->ch_flags[ch_idx];
			if ((ch_flags & IWL_NVM_CHANNEL_VALID) == 0 ||
			    (ch_flags & IWL_NVM_CHANNEL_40MHZ) == 0)
				continue;
			if (ch_idx >= IWL_NUM_2GHZ_CHANNELS &&
			    !data->sku_cap_band_52GHz_enable)
				continue;
			cflags = 0;
			if ((ch_flags & IWL_NVM_CHANNEL_ACTIVE) == 0)
				cflags |= IEEE80211_CHAN_PASSIVE;
			if (ch_flags & IWL_NVM_CHANNEL_RADAR)
				cflags |= IEEE80211_CHAN_DFS;
			cflags |= IEEE80211_CHAN_NOADHOC;
			(void)ieee80211_add_channel_ht40(chans, maxchans,
			    nchans, iwl_nvm_channels_8000[ch_idx], 0, cflags);
		}
	}
}
