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
 * iwlng(4) PCIe transport: register/periphery access, power management
 * (APM), DMA rings, firmware upload, the host command queue and the
 * interrupt handler.
 *
 * The 9560 is a "9000 family" device: it uses the legacy TFD based TX
 * scheduler together with the multi-queue RX hardware (RFH), of which
 * only queue 0 is used here.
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
#include <sys/module.h>
#include <sys/mutex.h>
#include <sys/socket.h>
#include <sys/sockio.h>
#include <sys/taskqueue.h>

#include <machine/bus.h>
#include <machine/resource.h>
#include <sys/rman.h>

#include <dev/pci/pcireg.h>
#include <dev/pci/pcivar.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>
#include <net80211/ieee80211_radiotap.h>

#include <dev/iwlng/if_iwlngreg.h>
#include <dev/iwlng/if_iwlngvar.h>

static void	iwl_enable_interrupts(struct iwl_softc *);
static void	iwl_restore_interrupts(struct iwl_softc *);
static void	iwl_disable_interrupts(struct iwl_softc *);
static void	iwl_enable_fwload_interrupt(struct iwl_softc *);
static void	iwl_ict_reset(struct iwl_softc *);
static void	iwl_reset_rx_ring(struct iwl_softc *, struct iwl_rx_ring *);
static void	iwl_tx_ring_wakeup(struct iwl_tx_ring *);
static void	iwl_reset_tx_ring(struct iwl_softc *, struct iwl_tx_ring *);
static void	iwl_notif_intr(struct iwl_softc *);

/*
 * Register and periphery ("prph") access.
 */

static uint32_t
iwl_read_prph_unlocked(struct iwl_softc *sc, uint32_t addr)
{
	IWL_WRITE(sc, IWL_HBUS_TARG_PRPH_RADDR,
	    ((addr & 0x000fffff) | (3 << 24)));
	IWL_BARRIER_READ_WRITE(sc);
	return (IWL_READ(sc, IWL_HBUS_TARG_PRPH_RDAT));
}

uint32_t
iwl_read_prph(struct iwl_softc *sc, uint32_t addr)
{
	KASSERT(sc->sc_nic_locks > 0, ("%s: NIC not locked", __func__));
	return (iwl_read_prph_unlocked(sc, addr));
}

static void
iwl_write_prph_unlocked(struct iwl_softc *sc, uint32_t addr, uint32_t val)
{
	IWL_WRITE(sc, IWL_HBUS_TARG_PRPH_WADDR,
	    ((addr & 0x000fffff) | (3 << 24)));
	IWL_BARRIER_WRITE(sc);
	IWL_WRITE(sc, IWL_HBUS_TARG_PRPH_WDAT, val);
}

void
iwl_write_prph(struct iwl_softc *sc, uint32_t addr, uint32_t val)
{
	KASSERT(sc->sc_nic_locks > 0, ("%s: NIC not locked", __func__));
	iwl_write_prph_unlocked(sc, addr, val);
}

static void
iwl_write_prph64(struct iwl_softc *sc, uint64_t addr, uint64_t val)
{
	iwl_write_prph(sc, (uint32_t)addr, val & 0xffffffff);
	iwl_write_prph(sc, (uint32_t)addr + 4, val >> 32);
}

int
iwl_read_mem(struct iwl_softc *sc, uint32_t addr, void *buf, int dwords)
{
	uint32_t *vals = buf;
	int offs;

	if (!iwl_nic_lock(sc))
		return (EBUSY);
	IWL_WRITE(sc, IWL_HBUS_TARG_MEM_RADDR, addr);
	for (offs = 0; offs < dwords; offs++)
		vals[offs] = IWL_READ(sc, IWL_HBUS_TARG_MEM_RDAT);
	iwl_nic_unlock(sc);
	return (0);
}

int
iwl_write_mem(struct iwl_softc *sc, uint32_t addr, const void *buf, int dwords)
{
	const uint32_t *vals = buf;
	int offs;

	if (!iwl_nic_lock(sc))
		return (EBUSY);
	IWL_WRITE(sc, IWL_HBUS_TARG_MEM_WADDR, addr);
	/* WADDR auto-increments */
	for (offs = 0; offs < dwords; offs++)
		IWL_WRITE(sc, IWL_HBUS_TARG_MEM_WDAT,
		    vals != NULL ? vals[offs] : 0);
	iwl_nic_unlock(sc);
	return (0);
}

int
iwl_write_mem32(struct iwl_softc *sc, uint32_t addr, uint32_t val)
{
	return (iwl_write_mem(sc, addr, &val, 1));
}

/* Returns non-zero if (reg & mask) == (bits & mask) within timo usecs. */
int
iwl_poll_bit(struct iwl_softc *sc, int reg, uint32_t bits, uint32_t mask,
    int timo)
{
	for (;;) {
		if ((IWL_READ(sc, reg) & mask) == (bits & mask))
			return (1);
		if (timo < 10)
			return (0);
		timo -= 10;
		DELAY(10);
	}
}

/*
 * Request MAC access, i.e. keep the device out of power saving so that
 * periphery registers and SRAM can be accessed.  Calls nest.
 */
int
iwl_nic_lock(struct iwl_softc *sc)
{
	if (sc->sc_nic_locks > 0) {
		sc->sc_nic_locks++;
		return (1);
	}

	IWL_SETBITS(sc, IWL_CSR_GP_CNTRL,
	    IWL_CSR_GP_CNTRL_REG_FLAG_MAC_ACCESS_REQ);
	DELAY(2);

	if (iwl_poll_bit(sc, IWL_CSR_GP_CNTRL,
	    IWL_CSR_GP_CNTRL_REG_VAL_MAC_ACCESS_EN,
	    IWL_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY |
	    IWL_CSR_GP_CNTRL_REG_FLAG_GOING_TO_SLEEP, 150000)) {
		sc->sc_nic_locks++;
		return (1);
	}

	device_printf(sc->sc_dev, "acquiring device failed\n");
	return (0);
}

void
iwl_nic_unlock(struct iwl_softc *sc)
{
	if (sc->sc_nic_locks > 0) {
		if (--sc->sc_nic_locks == 0)
			IWL_CLRBITS(sc, IWL_CSR_GP_CNTRL,
			    IWL_CSR_GP_CNTRL_REG_FLAG_MAC_ACCESS_REQ);
	} else
		device_printf(sc->sc_dev, "NIC already unlocked\n");
}

static int
iwl_set_bits_mask_prph(struct iwl_softc *sc, uint32_t reg, uint32_t bits,
    uint32_t mask)
{
	uint32_t val;

	if (!iwl_nic_lock(sc))
		return (EBUSY);
	val = iwl_read_prph(sc, reg) & mask;
	val |= bits;
	iwl_write_prph(sc, reg, val);
	iwl_nic_unlock(sc);
	return (0);
}

int
iwl_set_bits_prph(struct iwl_softc *sc, uint32_t reg, uint32_t bits)
{
	return (iwl_set_bits_mask_prph(sc, reg, bits, ~0));
}

int
iwl_clear_bits_prph(struct iwl_softc *sc, uint32_t reg, uint32_t bits)
{
	return (iwl_set_bits_mask_prph(sc, reg, 0, ~bits));
}

/*
 * DMA helpers.
 */

static void
iwl_dma_map_addr(void *arg, bus_dma_segment_t *segs, int nsegs, int error)
{
	if (error != 0)
		return;
	KASSERT(nsegs == 1, ("too many DMA segments, %d should be 1", nsegs));
	*(bus_addr_t *)arg = segs[0].ds_addr;
}

int
iwl_dma_contig_alloc(bus_dma_tag_t tag, struct iwl_dma_info *dma,
    bus_size_t size, bus_size_t alignment)
{
	int error;

	dma->tag = NULL;
	dma->map = NULL;
	dma->size = size;
	dma->vaddr = NULL;

	error = bus_dma_tag_create(tag, alignment, 0, BUS_SPACE_MAXADDR_32BIT,
	    BUS_SPACE_MAXADDR, NULL, NULL, size, 1, size, 0, NULL, NULL,
	    &dma->tag);
	if (error != 0)
		goto fail;

	error = bus_dmamem_alloc(dma->tag, (void **)&dma->vaddr,
	    BUS_DMA_NOWAIT | BUS_DMA_ZERO | BUS_DMA_COHERENT, &dma->map);
	if (error != 0)
		goto fail;

	error = bus_dmamap_load(dma->tag, dma->map, dma->vaddr, size,
	    iwl_dma_map_addr, &dma->paddr, BUS_DMA_NOWAIT);
	if (error != 0) {
		bus_dmamem_free(dma->tag, dma->vaddr, dma->map);
		dma->vaddr = NULL;
		goto fail;
	}

	bus_dmamap_sync(dma->tag, dma->map, BUS_DMASYNC_PREWRITE);
	return (0);

fail:
	iwl_dma_contig_free(dma);
	return (error);
}

void
iwl_dma_contig_free(struct iwl_dma_info *dma)
{
	if (dma->vaddr != NULL) {
		bus_dmamap_sync(dma->tag, dma->map,
		    BUS_DMASYNC_POSTREAD | BUS_DMASYNC_POSTWRITE);
		bus_dmamap_unload(dma->tag, dma->map);
		bus_dmamem_free(dma->tag, dma->vaddr, dma->map);
		dma->vaddr = NULL;
	}
	if (dma->tag != NULL) {
		bus_dma_tag_destroy(dma->tag);
		dma->tag = NULL;
	}
}

/*
 * RX ring (multi-queue RX hardware, queue 0).
 *
 * The "free" ring holds 64-bit buffer addresses handed to the device,
 * the "used" ring is written by the device, and the status area holds
 * the index of the last closed receive buffer.  Buffers are consumed in
 * order, so slot i of the free ring always backs data[i].
 */

int
iwl_alloc_rx_ring(struct iwl_softc *sc, struct iwl_rx_ring *ring)
{
	int i, error;

	ring->cur = 0;

	error = iwl_dma_contig_alloc(sc->sc_dmat, &ring->free_desc_dma,
	    IWL_RX_MQ_RING_COUNT * sizeof(uint64_t), 256);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not allocate RX ring DMA memory\n");
		goto fail;
	}
	ring->desc = ring->free_desc_dma.vaddr;

	error = iwl_dma_contig_alloc(sc->sc_dmat, &ring->stat_dma,
	    sizeof(*ring->stat), 16);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not allocate RX status DMA memory\n");
		goto fail;
	}
	ring->stat = ring->stat_dma.vaddr;

	error = iwl_dma_contig_alloc(sc->sc_dmat, &ring->used_desc_dma,
	    IWL_RX_MQ_RING_COUNT * sizeof(uint32_t), 256);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not allocate RX used ring DMA memory\n");
		goto fail;
	}

	error = bus_dma_tag_create(sc->sc_dmat, 1, 0,
	    BUS_SPACE_MAXADDR_32BIT, BUS_SPACE_MAXADDR, NULL, NULL,
	    IWL_RBUF_SIZE, 1, IWL_RBUF_SIZE, 0, NULL, NULL, &ring->data_dmat);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not create RX buf DMA tag, error %d\n", error);
		goto fail;
	}

	error = bus_dmamap_create(ring->data_dmat, 0, &ring->spare_map);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not create RX buf DMA map, error %d\n", error);
		goto fail;
	}

	for (i = 0; i < IWL_RX_MQ_RING_COUNT; i++) {
		struct iwl_rx_data *data = &ring->data[i];

		error = bus_dmamap_create(ring->data_dmat, 0, &data->map);
		if (error != 0) {
			device_printf(sc->sc_dev,
			    "could not create RX buf DMA map, error %d\n",
			    error);
			goto fail;
		}
		data->m = NULL;
		if ((error = iwl_rx_addbuf(sc, i)) != 0)
			goto fail;
	}
	return (0);

fail:
	iwl_free_rx_ring(sc, ring);
	return (error);
}

static void
iwl_reset_rx_ring(struct iwl_softc *sc, struct iwl_rx_ring *ring)
{
	ring->cur = 0;
	if (ring->stat == NULL)
		return;
	bus_dmamap_sync(ring->stat_dma.tag, ring->stat_dma.map,
	    BUS_DMASYNC_PREWRITE);
	memset(ring->stat, 0, sizeof(*ring->stat));
	bus_dmamap_sync(ring->stat_dma.tag, ring->stat_dma.map,
	    BUS_DMASYNC_POSTWRITE);
}

void
iwl_free_rx_ring(struct iwl_softc *sc, struct iwl_rx_ring *ring)
{
	int i;

	iwl_dma_contig_free(&ring->free_desc_dma);
	iwl_dma_contig_free(&ring->stat_dma);
	iwl_dma_contig_free(&ring->used_desc_dma);

	for (i = 0; i < IWL_RX_MQ_RING_COUNT; i++) {
		struct iwl_rx_data *data = &ring->data[i];

		if (data->m != NULL) {
			bus_dmamap_sync(ring->data_dmat, data->map,
			    BUS_DMASYNC_POSTREAD);
			bus_dmamap_unload(ring->data_dmat, data->map);
			m_freem(data->m);
			data->m = NULL;
		}
		if (data->map != NULL) {
			bus_dmamap_destroy(ring->data_dmat, data->map);
			data->map = NULL;
		}
	}
	if (ring->spare_map != NULL) {
		bus_dmamap_destroy(ring->data_dmat, ring->spare_map);
		ring->spare_map = NULL;
	}
	if (ring->data_dmat != NULL) {
		bus_dma_tag_destroy(ring->data_dmat);
		ring->data_dmat = NULL;
	}
}

/*
 * Attach a fresh receive buffer to slot idx.  On failure the slot keeps
 * its old buffer (which is then recycled by the caller).
 */
int
iwl_rx_addbuf(struct iwl_softc *sc, int idx)
{
	struct iwl_rx_ring *ring = &sc->rxq;
	struct iwl_rx_data *data = &ring->data[idx];
	bus_dma_segment_t seg;
	bus_dmamap_t dmamap;
	struct mbuf *m;
	int nsegs, error;

	m = m_getjcl(M_NOWAIT, MT_DATA, M_PKTHDR, IWL_RBUF_SIZE);
	if (m == NULL)
		return (ENOBUFS);

	m->m_len = m->m_pkthdr.len = m->m_ext.ext_size;
	error = bus_dmamap_load_mbuf_sg(ring->data_dmat, ring->spare_map, m,
	    &seg, &nsegs, BUS_DMA_NOWAIT);
	if (error != 0) {
		device_printf(sc->sc_dev, "%s: can't map mbuf, error %d\n",
		    __func__, error);
		m_freem(m);
		return (error);
	}

	if (data->m != NULL)
		bus_dmamap_unload(ring->data_dmat, data->map);

	/* Swap ring->spare_map with data->map */
	dmamap = data->map;
	data->map = ring->spare_map;
	ring->spare_map = dmamap;

	bus_dmamap_sync(ring->data_dmat, data->map, BUS_DMASYNC_PREREAD);
	data->m = m;

	/* RX buffers must be 256-byte aligned for the RFH. */
	KASSERT((seg.ds_addr & 255) == 0, ("RX buffer not aligned"));
	((uint64_t *)ring->desc)[idx] = htole64(seg.ds_addr);
	bus_dmamap_sync(ring->free_desc_dma.tag, ring->free_desc_dma.map,
	    BUS_DMASYNC_PREWRITE);

	return (0);
}

/*
 * TX rings.
 */

int
iwl_alloc_tx_ring(struct iwl_softc *sc, struct iwl_tx_ring *ring, int qid)
{
	bus_addr_t paddr;
	bus_size_t size;
	size_t maxsize, maxsegsz;
	int nsegments;
	int i, error;

	ring->qid = qid;
	ring->queued = 0;
	ring->cur = 0;
	ring->tail = 0;

	/* TFDs must be 256-byte aligned. */
	size = IWL_TX_RING_COUNT * sizeof(struct iwl_tfd);
	error = iwl_dma_contig_alloc(sc->sc_dmat, &ring->desc_dma, size, 256);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not allocate TX ring DMA memory\n");
		goto fail;
	}
	ring->desc = ring->desc_dma.vaddr;

	size = IWL_TX_RING_COUNT * sizeof(struct iwl_device_cmd);
	error = iwl_dma_contig_alloc(sc->sc_dmat, &ring->cmd_dma, size, 4);
	if (error != 0) {
		device_printf(sc->sc_dev,
		    "could not allocate TX cmd DMA memory\n");
		goto fail;
	}
	ring->cmd = ring->cmd_dma.vaddr;

	/*
	 * The command queue may carry large commands (e.g. scan requests)
	 * in a single external buffer; data queues map mbuf chains.
	 */
	if (qid == IWL_DQA_CMD_QUEUE) {
		maxsize = IWL_RBUF_SIZE;
		maxsegsz = IWL_RBUF_SIZE;
		nsegments = 1;
	} else {
		/*
		 * A data frame of IEEE80211_MTU_MAX plus the crypto
		 * header and trailer does not fit in MCLBYTES.  The
		 * hardware limit is the number of TBs per TFD, not the
		 * total length, so allow a page in up to
		 * IWL_MAX_SCATTER - 2 cluster-sized segments.
		 */
		maxsize = MJUMPAGESIZE;
		maxsegsz = MCLBYTES;
		nsegments = IWL_MAX_SCATTER - 2;
	}

	error = bus_dma_tag_create(sc->sc_dmat, 1, 0,
	    BUS_SPACE_MAXADDR_32BIT, BUS_SPACE_MAXADDR, NULL, NULL, maxsize,
	    nsegments, maxsegsz, 0, NULL, NULL, &ring->data_dmat);
	if (error != 0) {
		device_printf(sc->sc_dev, "could not create TX buf DMA tag\n");
		goto fail;
	}

	paddr = ring->cmd_dma.paddr;
	for (i = 0; i < IWL_TX_RING_COUNT; i++) {
		struct iwl_tx_data *data = &ring->data[i];

		data->cmd_paddr = paddr;
		paddr += sizeof(struct iwl_device_cmd);

		error = bus_dmamap_create(ring->data_dmat, 0, &data->map);
		if (error != 0) {
			device_printf(sc->sc_dev,
			    "could not create TX buf DMA map\n");
			goto fail;
		}
	}
	return (0);

fail:
	iwl_free_tx_ring(sc, ring);
	return (error);
}

/* Wake up anybody waiting for a command on this ring. */
static void
iwl_tx_ring_wakeup(struct iwl_tx_ring *ring)
{
	int i;

	for (i = 0; i < IWL_TX_RING_COUNT; i++)
		wakeup(&ring->desc[i]);
}

static void
iwl_reset_tx_ring(struct iwl_softc *sc, struct iwl_tx_ring *ring)
{
	int i;

	if (ring->desc == NULL)
		return;
	for (i = 0; i < IWL_TX_RING_COUNT; i++) {
		struct iwl_tx_data *data = &ring->data[i];

		if (data->m != NULL) {
			bus_dmamap_sync(ring->data_dmat, data->map,
			    BUS_DMASYNC_POSTWRITE);
			bus_dmamap_unload(ring->data_dmat, data->map);
			if (data->ni != NULL) {
				ieee80211_tx_complete(data->ni, data->m, 1);
				data->ni = NULL;
			} else
				m_freem(data->m);
			data->m = NULL;
		}
	}
	iwl_tx_ring_wakeup(ring);
	/* Clear TX descriptors. */
	memset(ring->desc, 0, ring->desc_dma.size);
	bus_dmamap_sync(ring->desc_dma.tag, ring->desc_dma.map,
	    BUS_DMASYNC_PREWRITE);
	sc->qfullmsk &= ~(1 << ring->qid);
	sc->qenablemsk &= ~(1 << ring->qid);
	ring->queued = 0;
	ring->cur = 0;
	ring->tail = 0;
}

void
iwl_free_tx_ring(struct iwl_softc *sc, struct iwl_tx_ring *ring)
{
	int i;

	iwl_dma_contig_free(&ring->desc_dma);
	iwl_dma_contig_free(&ring->cmd_dma);

	for (i = 0; i < IWL_TX_RING_COUNT; i++) {
		struct iwl_tx_data *data = &ring->data[i];

		if (data->m != NULL) {
			bus_dmamap_sync(ring->data_dmat, data->map,
			    BUS_DMASYNC_POSTWRITE);
			bus_dmamap_unload(ring->data_dmat, data->map);
			m_freem(data->m);
			data->m = NULL;
		}
		if (data->ni != NULL) {
			ieee80211_free_node(data->ni);
			data->ni = NULL;
		}
		if (data->map != NULL) {
			bus_dmamap_destroy(ring->data_dmat, data->map);
			data->map = NULL;
		}
	}
	if (ring->data_dmat != NULL) {
		bus_dma_tag_destroy(ring->data_dmat);
		ring->data_dmat = NULL;
	}
}

/*
 * Interrupt masking.
 */

void
iwl_enable_rfkill_int(struct iwl_softc *sc)
{
	sc->sc_intmask = IWL_CSR_INT_BIT_RF_KILL;
	IWL_WRITE(sc, IWL_CSR_INT_MASK, sc->sc_intmask);
	IWL_SETBITS(sc, IWL_CSR_GP_CNTRL,
	    IWL_CSR_GP_CNTRL_REG_FLAG_RFKILL_WAKE_L1A_EN);
}

int
iwl_check_rfkill(struct iwl_softc *sc)
{
	uint32_t v;
	int rv;

	/*
	 * "documentation" is not really helpful here:
	 *  27:	HW_RF_KILL_SW
	 *	Indicates state of (platform's) hardware RF-Kill switch
	 *
	 * But apparently when it's off, it's on ...
	 */
	v = IWL_READ(sc, IWL_CSR_GP_CNTRL);
	rv = (v & IWL_CSR_GP_CNTRL_REG_FLAG_HW_RF_KILL_SW) == 0;
	if (rv)
		sc->sc_flags |= IWL_FLAG_RFKILL;
	else
		sc->sc_flags &= ~IWL_FLAG_RFKILL;

	return (rv);
}

static void
iwl_enable_interrupts(struct iwl_softc *sc)
{
	sc->sc_intmask = IWL_CSR_INI_SET_MASK;
	IWL_WRITE(sc, IWL_CSR_INT_MASK, sc->sc_intmask);
}

static void
iwl_enable_fwload_interrupt(struct iwl_softc *sc)
{
	sc->sc_intmask = IWL_CSR_INT_BIT_FH_TX;
	IWL_WRITE(sc, IWL_CSR_INT_MASK, sc->sc_intmask);
}

static void
iwl_restore_interrupts(struct iwl_softc *sc)
{
	IWL_WRITE(sc, IWL_CSR_INT_MASK, sc->sc_intmask);
}

static void
iwl_disable_interrupts(struct iwl_softc *sc)
{
	IWL_WRITE(sc, IWL_CSR_INT_MASK, 0);

	/* acknowledge all interrupts */
	IWL_WRITE(sc, IWL_CSR_INT, ~0);
	IWL_WRITE(sc, IWL_CSR_FH_INT_STATUS, ~0);
}

static void
iwl_ict_reset(struct iwl_softc *sc)
{
	iwl_disable_interrupts(sc);

	memset(sc->ict_dma.vaddr, 0, IWL_ICT_SIZE);
	bus_dmamap_sync(sc->ict_dma.tag, sc->ict_dma.map,
	    BUS_DMASYNC_PREWRITE);
	sc->ict_cur = 0;

	/* Set physical address of ICT (4KB aligned). */
	IWL_WRITE(sc, IWL_CSR_DRAM_INT_TBL_REG,
	    IWL_CSR_DRAM_INT_TBL_ENABLE |
	    IWL_CSR_DRAM_INIT_TBL_WRAP_CHECK |
	    IWL_CSR_DRAM_INIT_TBL_WRITE_POINTER |
	    sc->ict_dma.paddr >> IWL_ICT_PADDR_SHIFT);

	/* Switch to ICT interrupt mode in driver. */
	sc->sc_flags |= IWL_FLAG_USE_ICT;

	IWL_WRITE(sc, IWL_CSR_INT, ~0);
	iwl_enable_interrupts(sc);
}

/*
 * Device power-up / power-down.
 */

#define	IWL_HW_READY_TIMEOUT 50
static int
iwl_set_hw_ready(struct iwl_softc *sc)
{
	int ready;

	IWL_SETBITS(sc, IWL_CSR_HW_IF_CONFIG_REG,
	    IWL_CSR_HW_IF_CONFIG_REG_BIT_NIC_READY);

	ready = iwl_poll_bit(sc, IWL_CSR_HW_IF_CONFIG_REG,
	    IWL_CSR_HW_IF_CONFIG_REG_BIT_NIC_READY,
	    IWL_CSR_HW_IF_CONFIG_REG_BIT_NIC_READY,
	    IWL_HW_READY_TIMEOUT);
	if (ready)
		IWL_SETBITS(sc, IWL_CSR_MBOX_SET_REG,
		    IWL_CSR_MBOX_SET_REG_OS_ALIVE);

	return (ready);
}
#undef IWL_HW_READY_TIMEOUT

int
iwl_prepare_card_hw(struct iwl_softc *sc)
{
	int t = 0;
	int ntries;

	if (iwl_set_hw_ready(sc))
		return (0);

	IWL_SETBITS(sc, IWL_CSR_DBG_LINK_PWR_MGMT_REG,
	    IWL_CSR_RESET_LINK_PWR_MGMT_DISABLED);
	DELAY(1000);

	for (ntries = 0; ntries < 10; ntries++) {
		/* If HW is not ready, prepare the conditions to check again */
		IWL_SETBITS(sc, IWL_CSR_HW_IF_CONFIG_REG,
		    IWL_CSR_HW_IF_CONFIG_REG_PREPARE);

		do {
			if (iwl_set_hw_ready(sc))
				return (0);
			DELAY(200);
			t += 200;
		} while (t < 150000);
		DELAY(25000);
	}

	return (ETIMEDOUT);
}

static void
iwl_apm_config(struct iwl_softc *sc)
{
	uint16_t lctl, cap;
	int pcie_ptr;

	/*
	 * L0S states have been found to be unstable with our devices
	 * and in newer hardware they are not officially supported at
	 * all, so we must always set the L0S_DISABLED bit.
	 */
	/* (The BSD headers call this bit "L0S_ENABLED"; it disables L0s.) */
	IWL_SETBITS(sc, IWL_CSR_GIO_REG, IWL_CSR_GIO_REG_VAL_L0S_ENABLED);

	if (pci_find_cap(sc->sc_dev, PCIY_EXPRESS, &pcie_ptr) != 0)
		return;
	lctl = pci_read_config(sc->sc_dev, pcie_ptr + PCIER_LINK_CTL,
	    sizeof(lctl));
	cap = pci_read_config(sc->sc_dev, pcie_ptr + PCIER_DEVICE_CTL2,
	    sizeof(cap));
	sc->sc_ltr_enabled = (cap & PCIEM_CTL2_LTR_ENABLE) ? 1 : 0;
	IWL_DPRINTF(sc, IWL_DEBUG_RESET, "L1 %sabled - LTR %sabled\n",
	    (lctl & PCIEM_LINK_CTL_ASPMC_L1) ? "En" : "Dis",
	    sc->sc_ltr_enabled ? "En" : "Dis");
}

/*
 * Start up NIC's basic functionality after it has been reset
 * e.g. after platform boot or shutdown.
 * NOTE:  This does not load uCode nor start the embedded processor
 */
static int
iwl_apm_init(struct iwl_softc *sc)
{
	/*
	 * Disable L0s exit timer (platform NMI workaround) is not needed
	 * on 8000+ families.  Do not use L0s on RX:
	 */
	IWL_SETBITS(sc, IWL_CSR_GIO_CHICKEN_BITS,
	    IWL_CSR_GIO_CHICKEN_BITS_REG_BIT_L1A_NO_L0S_RX);

	/* Set FH wait threshold to maximum (HW error during stress W/A) */
	IWL_SETBITS(sc, IWL_CSR_DBG_HPET_MEM_REG, IWL_CSR_DBG_HPET_MEM_REG_VAL);

	/*
	 * Enable HAP INTA (interrupt from management bus) to
	 * wake device's PCI Express link L1a -> L0s
	 */
	IWL_SETBITS(sc, IWL_CSR_HW_IF_CONFIG_REG,
	    IWL_CSR_HW_IF_CONFIG_REG_BIT_HAP_WAKE_L1A);

	iwl_apm_config(sc);

	/*
	 * Set "initialization complete" bit to move adapter from
	 * D0U* --> D0A* (powered-up active) state.
	 */
	IWL_SETBITS(sc, IWL_CSR_GP_CNTRL, IWL_CSR_GP_CNTRL_REG_FLAG_INIT_DONE);

	/*
	 * Wait for clock stabilization; once stabilized, access to
	 * device-internal resources is supported, e.g. iwl_write_prph()
	 * and accesses to uCode SRAM.
	 */
	if (!iwl_poll_bit(sc, IWL_CSR_GP_CNTRL,
	    IWL_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY,
	    IWL_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY, 25000)) {
		device_printf(sc->sc_dev,
		    "timeout waiting for clock stabilization\n");
		return (ETIMEDOUT);
	}

	return (0);
}

static void
iwl_apm_stop(struct iwl_softc *sc)
{
	IWL_SETBITS(sc, IWL_CSR_DBG_LINK_PWR_MGMT_REG,
	    IWL_CSR_RESET_LINK_PWR_MGMT_DISABLED);
	IWL_SETBITS(sc, IWL_CSR_HW_IF_CONFIG_REG,
	    IWL_CSR_HW_IF_CONFIG_REG_PREPARE |
	    IWL_CSR_HW_IF_CONFIG_REG_ENABLE_PME);
	DELAY(1000);
	IWL_CLRBITS(sc, IWL_CSR_DBG_LINK_PWR_MGMT_REG,
	    IWL_CSR_RESET_LINK_PWR_MGMT_DISABLED);
	DELAY(5000);

	/* stop device's busmaster DMA activity */
	IWL_SETBITS(sc, IWL_CSR_RESET, IWL_CSR_RESET_REG_FLAG_STOP_MASTER);

	if (!iwl_poll_bit(sc, IWL_CSR_RESET,
	    IWL_CSR_RESET_REG_FLAG_MASTER_DISABLED,
	    IWL_CSR_RESET_REG_FLAG_MASTER_DISABLED, 100))
		device_printf(sc->sc_dev, "timeout waiting for master\n");

	/*
	 * Clear "initialization complete" bit to move adapter from
	 * D0A* (powered-up Active) --> D0U* (Uninitialized) state.
	 */
	IWL_CLRBITS(sc, IWL_CSR_GP_CNTRL,
	    IWL_CSR_GP_CNTRL_REG_FLAG_INIT_DONE);
}

/* MSI mode (no MSI-X): the multi-queue RX hardware needs to be told. */
static void
iwl_conf_msi_hw(struct iwl_softc *sc)
{
	if (iwl_nic_lock(sc)) {
		iwl_write_prph(sc, IWL_UREG_CHICK, IWL_UREG_CHICK_MSI_ENABLE);
		iwl_nic_unlock(sc);
	}
}

static int
iwl_clear_persistence_bit(struct iwl_softc *sc)
{
	uint32_t hpm, wprot;

	hpm = iwl_read_prph_unlocked(sc, IWL_HPM_DEBUG);
	if (hpm != 0xa5a5a5a0 && (hpm & IWL_HPM_PERSISTENCE_BIT)) {
		wprot = iwl_read_prph_unlocked(sc, IWL_PREG_PRPH_WPROT_9000);
		if (wprot & IWL_PREG_WFPM_ACCESS) {
			device_printf(sc->sc_dev,
			    "cannot clear persistence bit\n");
			return (EPERM);
		}
		iwl_write_prph_unlocked(sc, IWL_HPM_DEBUG,
		    hpm & ~IWL_HPM_PERSISTENCE_BIT);
	}

	return (0);
}

int
iwl_start_hw(struct iwl_softc *sc)
{
	int error;

	if ((error = iwl_prepare_card_hw(sc)) != 0)
		return (error);

	if ((error = iwl_clear_persistence_bit(sc)) != 0)
		return (error);

	/* Reset the entire device */
	IWL_WRITE(sc, IWL_CSR_RESET, IWL_CSR_RESET_REG_FLAG_SW_RESET);
	DELAY(5000);

	if ((error = iwl_apm_init(sc)) != 0)
		return (error);

	iwl_conf_msi_hw(sc);

	iwl_enable_rfkill_int(sc);
	iwl_check_rfkill(sc);

	return (0);
}

static void
iwl_disable_rx_dma(struct iwl_softc *sc)
{
	int ntries;

	if (iwl_nic_lock(sc)) {
		iwl_write_prph(sc, IWL_RFH_RXF_DMA_CFG, 0);
		for (ntries = 0; ntries < 1000; ntries++) {
			if (iwl_read_prph(sc, IWL_RFH_GEN_STATUS) &
			    IWL_RXF_DMA_IDLE)
				break;
			DELAY(10);
		}
		iwl_nic_unlock(sc);
	}
}

void
iwl_stop_device(struct iwl_softc *sc)
{
	int chnl, ntries;
	int qid;

	iwl_disable_interrupts(sc);
	sc->sc_flags &= ~IWL_FLAG_USE_ICT;

	/* Stop all DMA channels. */
	if (iwl_nic_lock(sc)) {
		/* Deactivate TX scheduler. */
		iwl_write_prph(sc, IWL_SCD_TXFACT, 0);

		for (chnl = 0; chnl < IWL_FH_TCSR_CHNL_NUM; chnl++) {
			IWL_WRITE(sc,
			    IWL_FH_TCSR_CHNL_TX_CONFIG_REG(chnl), 0);
			for (ntries = 0; ntries < 200; ntries++) {
				uint32_t r;

				r = IWL_READ(sc, IWL_FH_TSSR_TX_STATUS_REG);
				if (r & IWL_FH_TSSR_TX_STATUS_REG_MSK_CHNL_IDLE(
				    chnl))
					break;
				DELAY(20);
			}
		}
		iwl_nic_unlock(sc);
	}
	iwl_disable_rx_dma(sc);

	iwl_reset_rx_ring(sc, &sc->rxq);

	for (qid = 0; qid < nitems(sc->txq); qid++)
		iwl_reset_tx_ring(sc, &sc->txq[qid]);

	/* Make sure (redundant) we've released our request to stay awake */
	IWL_CLRBITS(sc, IWL_CSR_GP_CNTRL,
	    IWL_CSR_GP_CNTRL_REG_FLAG_MAC_ACCESS_REQ);
	if (sc->sc_nic_locks > 0)
		device_printf(sc->sc_dev,
		    "%d active NIC locks forcefully cleared\n",
		    sc->sc_nic_locks);
	sc->sc_nic_locks = 0;

	/* Stop the device, and put it in low power state */
	iwl_apm_stop(sc);

	/* Reset the on-board processor. */
	IWL_WRITE(sc, IWL_CSR_RESET, IWL_CSR_RESET_REG_FLAG_SW_RESET);
	DELAY(5000);

	/*
	 * Upon stop, the APM issues an interrupt if HW RF kill is set.
	 * Clear the interrupt again.
	 */
	iwl_disable_interrupts(sc);

	/* Even though we stop the HW we still want the RF kill interrupt. */
	iwl_enable_rfkill_int(sc);
	iwl_check_rfkill(sc);

	iwl_prepare_card_hw(sc);
}

static void
iwl_nic_config(struct iwl_softc *sc)
{
	uint8_t radio_cfg_type, radio_cfg_step, radio_cfg_dash;
	uint32_t mask, val, reg_val = 0;

	radio_cfg_type = (sc->sc_fw_phy_config & IWL_FW_PHY_CFG_RADIO_TYPE) >>
	    IWL_FW_PHY_CFG_RADIO_TYPE_POS;
	radio_cfg_step = (sc->sc_fw_phy_config & IWL_FW_PHY_CFG_RADIO_STEP) >>
	    IWL_FW_PHY_CFG_RADIO_STEP_POS;
	radio_cfg_dash = (sc->sc_fw_phy_config & IWL_FW_PHY_CFG_RADIO_DASH) >>
	    IWL_FW_PHY_CFG_RADIO_DASH_POS;

	reg_val |= IWL_CSR_HW_REV_STEP(sc->sc_hw_rev) <<
	    IWL_CSR_HW_IF_CONFIG_REG_POS_MAC_STEP;
	reg_val |= IWL_CSR_HW_REV_DASH(sc->sc_hw_rev) <<
	    IWL_CSR_HW_IF_CONFIG_REG_POS_MAC_DASH;

	/* radio configuration */
	reg_val |= radio_cfg_type << IWL_CSR_HW_IF_CONFIG_REG_POS_PHY_TYPE;
	reg_val |= radio_cfg_step << IWL_CSR_HW_IF_CONFIG_REG_POS_PHY_STEP;
	reg_val |= radio_cfg_dash << IWL_CSR_HW_IF_CONFIG_REG_POS_PHY_DASH;

	mask = IWL_CSR_HW_IF_CONFIG_REG_MSK_MAC_DASH |
	    IWL_CSR_HW_IF_CONFIG_REG_MSK_MAC_STEP |
	    IWL_CSR_HW_IF_CONFIG_REG_MSK_PHY_STEP |
	    IWL_CSR_HW_IF_CONFIG_REG_MSK_PHY_DASH |
	    IWL_CSR_HW_IF_CONFIG_REG_MSK_PHY_TYPE |
	    IWL_CSR_HW_IF_CONFIG_REG_BIT_RADIO_SI |
	    IWL_CSR_HW_IF_CONFIG_REG_BIT_MAC_SI;

	val = IWL_READ(sc, IWL_CSR_HW_IF_CONFIG_REG);
	val &= ~mask;
	val |= reg_val;
	IWL_WRITE(sc, IWL_CSR_HW_IF_CONFIG_REG, val);
}

static int
iwl_nic_rx_init(struct iwl_softc *sc)
{
	int enabled;

	if (!iwl_nic_lock(sc))
		return (EBUSY);

	/* Stop RX DMA. */
	iwl_write_prph(sc, IWL_RFH_RXF_DMA_CFG, 0);
	/* Disable RX used and free queue operation. */
	iwl_write_prph(sc, IWL_RFH_RXF_RXQ_ACTIVE, 0);

	iwl_write_prph64(sc, IWL_RFH_Q0_FRBDCB_BA_LSB,
	    sc->rxq.free_desc_dma.paddr);
	iwl_write_prph64(sc, IWL_RFH_Q0_URBDCB_BA_LSB,
	    sc->rxq.used_desc_dma.paddr);
	iwl_write_prph64(sc, IWL_RFH_Q0_URBD_STTS_WPTR_LSB,
	    sc->rxq.stat_dma.paddr);
	iwl_write_prph(sc, IWL_RFH_Q0_FRBDCB_WIDX, 0);
	iwl_write_prph(sc, IWL_RFH_Q0_FRBDCB_RIDX, 0);
	iwl_write_prph(sc, IWL_RFH_Q0_URBDCB_WIDX, 0);

	/* We configure only queue 0 for now. */
	enabled = ((1 << 0) << 16) | (1 << 0);

	/* Enable RX DMA, 4KB buffer size. */
	iwl_write_prph(sc, IWL_RFH_RXF_DMA_CFG,
	    IWL_RFH_DMA_EN_ENABLE_VAL |
	    IWL_RFH_RXF_DMA_RB_SIZE_4K |
	    IWL_RFH_RXF_DMA_MIN_RB_4_8 |
	    IWL_RFH_RXF_DMA_DROP_TOO_LARGE_MASK |
	    IWL_RFH_RXF_DMA_RBDCB_SIZE_512);

	/* Enable RX DMA snooping. */
	iwl_write_prph(sc, IWL_RFH_GEN_CFG,
	    IWL_RFH_GEN_CFG_RFH_DMA_SNOOP |
	    IWL_RFH_GEN_CFG_SERVICE_DMA_SNOOP |
	    (sc->sc_integrated ? IWL_RFH_GEN_CFG_RB_CHUNK_SIZE_64 :
	    IWL_RFH_GEN_CFG_RB_CHUNK_SIZE_128));

	/* Enable the configured queue(s). */
	iwl_write_prph(sc, IWL_RFH_RXF_RXQ_ACTIVE, enabled);

	iwl_nic_unlock(sc);

	IWL_WRITE_1(sc, IWL_CSR_INT_COALESCING, IWL_HOST_INT_TIMEOUT_DEF);

	IWL_WRITE(sc, IWL_RFH_Q0_FRBDCB_WIDX_TRG, 8);

	return (0);
}

static int
iwl_nic_tx_init(struct iwl_softc *sc)
{
	int qid;

	if (!iwl_nic_lock(sc))
		return (EBUSY);

	/* Deactivate TX scheduler. */
	iwl_write_prph(sc, IWL_SCD_TXFACT, 0);

	/* Set physical address of "keep warm" page (16-byte aligned). */
	IWL_WRITE(sc, IWL_FH_KW_MEM_ADDR_REG, sc->kw_dma.paddr >> 4);

	for (qid = 0; qid < nitems(sc->txq); qid++) {
		struct iwl_tx_ring *txq = &sc->txq[qid];

		/* Set physical address of TX ring (256-byte aligned). */
		IWL_WRITE(sc, IWL_FH_MEM_CBBC_QUEUE(qid),
		    txq->desc_dma.paddr >> 8);
	}

	iwl_set_bits_prph(sc, IWL_SCD_GP_CTRL,
	    IWL_SCD_GP_CTRL_AUTO_ACTIVE_MODE |
	    IWL_SCD_GP_CTRL_ENABLE_31_QUEUES);

	iwl_nic_unlock(sc);

	return (0);
}

static int
iwl_nic_init(struct iwl_softc *sc)
{
	int error;

	if ((error = iwl_apm_init(sc)) != 0)
		return (error);

	iwl_nic_config(sc);

	if ((error = iwl_nic_rx_init(sc)) != 0)
		return (error);

	/*
	 * Ditto for TX, from iwn
	 */
	if ((error = iwl_nic_tx_init(sc)) != 0)
		return (error);

	IWL_SETBITS(sc, IWL_CSR_MAC_SHADOW_REG_CTRL, 0x800fffff);

	return (0);
}

/* Map a TX queue to a FIFO directly, used only for the command queue. */
static int
iwl_enable_ac_txq(struct iwl_softc *sc, int qid, int fifo)
{
	int error;

	KASSERT(sc->sc_nic_locks > 0, ("%s: NIC not locked", __func__));

	IWL_WRITE(sc, IWL_HBUS_TARG_WRPTR, qid << 8 | 0);

	iwl_write_prph(sc, IWL_SCD_QUEUE_STATUS_BITS(qid),
	    (0 << IWL_SCD_QUEUE_STTS_REG_POS_ACTIVE) |
	    (1 << IWL_SCD_QUEUE_STTS_REG_POS_SCD_ACT_EN));

	error = iwl_clear_bits_prph(sc, IWL_SCD_AGGR_SEL, (1 << qid));
	if (error != 0)
		return (error);

	iwl_write_prph(sc, IWL_SCD_QUEUE_RDPTR(qid), 0);

	iwl_write_mem32(sc,
	    sc->sched_base + IWL_SCD_CONTEXT_QUEUE_OFFSET(qid), 0);

	/* Set scheduler window size and frame limit. */
	iwl_write_mem32(sc,
	    sc->sched_base + IWL_SCD_CONTEXT_QUEUE_OFFSET(qid) +
	    sizeof(uint32_t),
	    ((IWL_FRAME_LIMIT << IWL_SCD_QUEUE_CTX_REG2_WIN_SIZE_POS) &
	    IWL_SCD_QUEUE_CTX_REG2_WIN_SIZE_MSK) |
	    ((IWL_FRAME_LIMIT << IWL_SCD_QUEUE_CTX_REG2_FRAME_LIMIT_POS) &
	    IWL_SCD_QUEUE_CTX_REG2_FRAME_LIMIT_MSK));

	iwl_write_prph(sc, IWL_SCD_QUEUE_STATUS_BITS(qid),
	    (1 << IWL_SCD_QUEUE_STTS_REG_POS_ACTIVE) |
	    (fifo << IWL_SCD_QUEUE_STTS_REG_POS_TXF) |
	    (1 << IWL_SCD_QUEUE_STTS_REG_POS_WSL) |
	    IWL_SCD_QUEUE_STTS_REG_MSK);

	if (qid == sc->cmdqid)
		iwl_write_prph(sc, IWL_SCD_EN_CTRL,
		    iwl_read_prph(sc, IWL_SCD_EN_CTRL) | (1 << qid));

	return (0);
}

/* With DQA, data queues are configured by the firmware via SCD_QUEUE_CFG. */
int
iwl_enable_txq(struct iwl_softc *sc, int sta_id, int qid, int fifo,
    int aggregate, uint8_t tid, uint16_t ssn)
{
	struct iwl_tx_ring *ring = &sc->txq[qid];
	struct iwl_scd_txq_cfg_cmd cmd;
	int error, idx;

	idx = ssn & (IWL_TX_RING_COUNT - 1);
	if (!iwl_nic_lock(sc))
		return (EBUSY);
	IWL_WRITE(sc, IWL_HBUS_TARG_WRPTR, qid << 8 | idx);
	iwl_nic_unlock(sc);
	ring->cur = idx;
	ring->tail = idx;

	memset(&cmd, 0, sizeof(cmd));
	cmd.tid = tid;
	cmd.scd_queue = qid;
	cmd.enable = 1;
	cmd.sta_id = sta_id;
	cmd.tx_fifo = fifo;
	cmd.aggregate = aggregate;
	cmd.ssn = htole16(ssn);
	cmd.window = IWL_FRAME_LIMIT;

	error = iwl_send_cmd_pdu(sc, IWL_SCD_QUEUE_CFG, 0, sizeof(cmd), &cmd);
	if (error != 0)
		return (error);

	sc->qenablemsk |= (1 << qid);
	return (0);
}

static int
iwl_post_alive(struct iwl_softc *sc)
{
	int nwords;
	int error, chnl;
	uint32_t base;

	if (!iwl_nic_lock(sc))
		return (EBUSY);

	base = iwl_read_prph(sc, IWL_SCD_SRAM_BASE_ADDR);
	if (sc->sched_base != base) {
		device_printf(sc->sc_dev,
		    "sched addr mismatch: alive: 0x%x prph: 0x%x\n",
		    sc->sched_base, base);
		sc->sched_base = base;
	}

	iwl_ict_reset(sc);

	iwl_nic_unlock(sc);

	/* Clear TX scheduler state in SRAM. */
	nwords = (IWL_SCD_TRANS_TBL_MEM_UPPER_BOUND -
	    IWL_SCD_CONTEXT_MEM_LOWER_BOUND) / sizeof(uint32_t);
	error = iwl_write_mem(sc,
	    sc->sched_base + IWL_SCD_CONTEXT_MEM_LOWER_BOUND, NULL, nwords);
	if (error != 0)
		return (error);

	if (!iwl_nic_lock(sc))
		return (EBUSY);

	/* Set physical address of TX scheduler rings (1KB aligned). */
	iwl_write_prph(sc, IWL_SCD_DRAM_BASE_ADDR, sc->sched_dma.paddr >> 10);

	iwl_write_prph(sc, IWL_SCD_CHAINEXT_EN, 0);

	/* enable command channel */
	error = iwl_enable_ac_txq(sc, sc->cmdqid, IWL_TX_FIFO_CMD);
	if (error != 0) {
		iwl_nic_unlock(sc);
		return (error);
	}

	/* Activate TX scheduler. */
	iwl_write_prph(sc, IWL_SCD_TXFACT, 0xff);

	/* Enable DMA channels. */
	for (chnl = 0; chnl < IWL_FH_TCSR_CHNL_NUM; chnl++) {
		IWL_WRITE(sc, IWL_FH_TCSR_CHNL_TX_CONFIG_REG(chnl),
		    IWL_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CHNL_ENABLE |
		    IWL_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CREDIT_ENABLE);
	}

	IWL_SETBITS(sc, IWL_FH_TX_CHICKEN_BITS_REG,
	    IWL_FH_TX_CHICKEN_BITS_SCD_AUTO_RETRY_EN);

	iwl_nic_unlock(sc);

	return (0);
}

/*
 * Firmware upload through the FH service channel.
 */

static int
iwl_firmware_load_chunk(struct iwl_softc *sc, uint32_t dst_addr,
    const uint8_t *chunk, uint32_t byte_cnt)
{
	struct iwl_dma_info *dma = &sc->fw_dma;
	int error, extended;

	IWL_LOCK_ASSERT(sc);

	/* Copy firmware chunk into pre-allocated DMA-safe memory. */
	memcpy(dma->vaddr, chunk, byte_cnt);
	bus_dmamap_sync(dma->tag, dma->map, BUS_DMASYNC_PREWRITE);

	extended = (dst_addr >= IWL_FW_MEM_EXTENDED_START &&
	    dst_addr <= IWL_FW_MEM_EXTENDED_END);
	if (extended) {
		error = iwl_set_bits_prph(sc, IWL_LMPM_CHICK,
		    IWL_LMPM_CHICK_EXTENDED_ADDR_SPACE);
		if (error != 0)
			return (error);
	}

	sc->sc_fw_chunk_done = 0;

	if (!iwl_nic_lock(sc))
		return (EBUSY);

	IWL_WRITE(sc, IWL_FH_TCSR_CHNL_TX_CONFIG_REG(IWL_FH_SRVC_CHNL),
	    IWL_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CHNL_PAUSE);
	IWL_WRITE(sc, IWL_FH_SRVC_CHNL_SRAM_ADDR_REG(IWL_FH_SRVC_CHNL),
	    dst_addr);
	IWL_WRITE(sc, IWL_FH_TFDIB_CTRL0_REG(IWL_FH_SRVC_CHNL),
	    dma->paddr & IWL_FH_MEM_TFDIB_DRAM_ADDR_LSB_MSK);
	IWL_WRITE(sc, IWL_FH_TFDIB_CTRL1_REG(IWL_FH_SRVC_CHNL),
	    (iwl_get_dma_hi_addr(dma->paddr)
	      << IWL_FH_MEM_TFDIB_REG1_ADDR_BITSHIFT) | byte_cnt);
	IWL_WRITE(sc, IWL_FH_TCSR_CHNL_TX_BUF_STS_REG(IWL_FH_SRVC_CHNL),
	    1 << IWL_FH_TCSR_CHNL_TX_BUF_STS_REG_POS_TB_NUM |
	    1 << IWL_FH_TCSR_CHNL_TX_BUF_STS_REG_POS_TB_IDX |
	    IWL_FH_TCSR_CHNL_TX_BUF_STS_REG_VAL_TFDB_VALID);
	IWL_WRITE(sc, IWL_FH_TCSR_CHNL_TX_CONFIG_REG(IWL_FH_SRVC_CHNL),
	    IWL_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CHNL_ENABLE    |
	    IWL_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CREDIT_DISABLE |
	    IWL_FH_TCSR_TX_CONFIG_REG_VAL_CIRQ_HOST_ENDTFD);

	iwl_nic_unlock(sc);

	/* Wait for this segment to load. */
	error = 0;
	while (!sc->sc_fw_chunk_done) {
		error = msleep(&sc->sc_fw, &sc->sc_mtx, 0, "iwlfw", hz);
		if (error != 0)
			break;
	}

	if (!sc->sc_fw_chunk_done) {
		device_printf(sc->sc_dev,
		    "fw chunk addr 0x%x len %d failed to load\n",
		    dst_addr, byte_cnt);
		if (error == 0)
			error = ETIMEDOUT;
	}

	if (extended) {
		int error2 = iwl_clear_bits_prph(sc, IWL_LMPM_CHICK,
		    IWL_LMPM_CHICK_EXTENDED_ADDR_SPACE);
		if (error == 0)
			error = error2;
	}

	return (error);
}

static int
iwl_firmware_load_sect(struct iwl_softc *sc, uint32_t dst_addr,
    const uint8_t *section, uint32_t byte_cnt)
{
	uint32_t chunk_sz, offset;
	int error = EINVAL;

	chunk_sz = MIN(IWL_FH_MEM_TB_MAX_LENGTH, byte_cnt);

	for (offset = 0; offset < byte_cnt; offset += chunk_sz) {
		uint32_t addr, len;
		const uint8_t *data;

		addr = dst_addr + offset;
		len = MIN(chunk_sz, byte_cnt - offset);
		data = section + offset;

		error = iwl_firmware_load_chunk(sc, addr, data, len);
		if (error != 0)
			break;
	}

	return (error);
}

/*
 * Secure boot upload of one CPU's sections.  After each section the
 * corresponding bit is set in FH_UCODE_LOAD_STATUS so that the boot ROM
 * can verify it; CPU2 uses the upper half-word.
 */
static int
iwl_load_cpu_sections(struct iwl_softc *sc, const struct iwl_fw_img *fws,
    int cpu, int *first_ucode_section)
{
	int shift_param;
	int i, error = 0, sec_num = 0x1;
	uint32_t val;

	if (cpu == 1) {
		shift_param = 0;
		*first_ucode_section = 0;
	} else {
		shift_param = 16;
		(*first_ucode_section)++;
	}

	for (i = *first_ucode_section; i < fws->nsect; i++) {
		const struct iwl_fw_sect *s = &fws->sect[i];

		/*
		 * CPU1_CPU2_SEPARATOR_SECTION delimiter - separate between
		 * CPU1 to CPU2.
		 * PAGING_SEPARATOR_SECTION delimiter - separate between
		 * CPU2 non paged to CPU2 paging sec.
		 */
		if (s->data == NULL ||
		    s->devoff == IWL_CPU1_CPU2_SEPARATOR_SECTION ||
		    s->devoff == IWL_PAGING_SEPARATOR_SECTION)
			break;

		if (s->len > IWL_FWDMASEGSZ)
			error = EFBIG;
		else
			error = iwl_firmware_load_sect(sc, s->devoff, s->data,
			    s->len);
		if (error != 0) {
			device_printf(sc->sc_dev,
			    "could not load firmware chunk %d (error %d)\n",
			    i, error);
			return (error);
		}

		/* Notify the ucode of the loaded section number and status */
		if (!iwl_nic_lock(sc))
			return (EBUSY);
		val = IWL_READ(sc, IWL_FH_UCODE_LOAD_STATUS);
		val = val | (sec_num << shift_param);
		IWL_WRITE(sc, IWL_FH_UCODE_LOAD_STATUS, val);
		sec_num = (sec_num << 1) | 0x1;
		iwl_nic_unlock(sc);
	}

	*first_ucode_section = i;

	if (!iwl_nic_lock(sc))
		return (EBUSY);
	if (cpu == 1)
		IWL_WRITE(sc, IWL_FH_UCODE_LOAD_STATUS, 0xFFFF);
	else
		IWL_WRITE(sc, IWL_FH_UCODE_LOAD_STATUS, 0xFFFFFFFF);
	iwl_nic_unlock(sc);

	return (0);
}

static int
iwl_load_firmware(struct iwl_softc *sc, enum iwl_ucode_type ucode_type)
{
	const struct iwl_fw_img *fws = &sc->sc_fw.img[ucode_type];
	int error, first_ucode_section;

	sc->sc_uc_intr = 0;
	sc->sc_uc_ok = 0;

	/* configure the ucode to be ready to get the secured image */
	/* release CPU reset */
	if (iwl_nic_lock(sc)) {
		iwl_write_prph(sc, IWL_RELEASE_CPU_RESET,
		    IWL_RELEASE_CPU_RESET_BIT);
		iwl_nic_unlock(sc);
	}

	/* load to FW the binary Secured sections of CPU1 */
	error = iwl_load_cpu_sections(sc, fws, 1, &first_ucode_section);
	if (error != 0)
		return (error);

	/* load to FW the binary sections of CPU2 */
	error = iwl_load_cpu_sections(sc, fws, 2, &first_ucode_section);
	if (error != 0)
		return (error);

	iwl_enable_interrupts(sc);

	/* Wait for the ALIVE notification. */
	error = 0;
	while (!sc->sc_uc_intr && (sc->sc_flags & IWL_FLAG_HW_ERR) == 0) {
		error = msleep(&sc->sc_uc_intr, &sc->sc_mtx, 0, "iwluc", hz);
		if (error != 0)
			break;
	}
	if (error != 0 || !sc->sc_uc_ok) {
		uint32_t a = 0x5a5a5a5a, b = 0x5a5a5a5a;

		if (iwl_nic_lock(sc)) {
			a = iwl_read_prph(sc, IWL_SB_CPU_1_STATUS);
			b = iwl_read_prph(sc, IWL_SB_CPU_2_STATUS);
			iwl_nic_unlock(sc);
		}
		device_printf(sc->sc_dev, "could not load firmware "
		    "(error %d, alive %d); SecBoot CPU1 0x%x CPU2 0x%x\n",
		    error, sc->sc_uc_ok, a, b);
		if (error == 0)
			error = EIO;
	}

	return (error);
}

static int
iwl_start_fw(struct iwl_softc *sc, enum iwl_ucode_type ucode_type)
{
	int error;

	IWL_WRITE(sc, IWL_CSR_INT, ~0);

	if ((error = iwl_nic_init(sc)) != 0) {
		device_printf(sc->sc_dev, "unable to init nic\n");
		return (error);
	}

	/* make sure rfkill handshake bits are cleared */
	IWL_WRITE(sc, IWL_CSR_UCODE_DRV_GP1_CLR, IWL_CSR_UCODE_SW_BIT_RFKILL);
	IWL_WRITE(sc, IWL_CSR_UCODE_DRV_GP1_CLR,
	    IWL_CSR_UCODE_DRV_GP1_BIT_CMD_BLOCKED);

	/* clear (again), then enable firmware load interrupt */
	IWL_WRITE(sc, IWL_CSR_INT, ~0);
	iwl_enable_fwload_interrupt(sc);

	/* really make sure rfkill handshake bits are cleared */
	/* maybe we should write a few times more?  just to make sure */
	IWL_WRITE(sc, IWL_CSR_UCODE_DRV_GP1_CLR, IWL_CSR_UCODE_SW_BIT_RFKILL);
	IWL_WRITE(sc, IWL_CSR_UCODE_DRV_GP1_CLR, IWL_CSR_UCODE_SW_BIT_RFKILL);

	return (iwl_load_firmware(sc, ucode_type));
}

int
iwl_load_ucode_wait_alive(struct iwl_softc *sc, enum iwl_ucode_type ucode_type)
{
	const struct iwl_fw_img *fw = &sc->sc_fw.img[ucode_type];
	enum iwl_ucode_type old_type = sc->sc_uc_current;
	int error;

	IWL_LOCK_ASSERT(sc);

	if (fw->nsect == 0) {
		device_printf(sc->sc_dev, "no firmware image of type %d\n",
		    ucode_type);
		return (EINVAL);
	}

	sc->cmdqid = IWL_DQA_CMD_QUEUE;
	sc->sc_uc_current = ucode_type;
	error = iwl_start_fw(sc, ucode_type);
	if (error != 0) {
		sc->sc_uc_current = old_type;
		return (error);
	}

	error = iwl_post_alive(sc);
	if (error != 0)
		return (error);

	/*
	 * Configure and operate fw paging mechanism.
	 * The driver configures the paging flow only once.
	 * The CPU2 paging image is included in the IWL_UCODE_INIT image.
	 */
	if (fw->paging_mem_size) {
		error = iwl_save_fw_paging(sc, fw);
		if (error != 0) {
			device_printf(sc->sc_dev,
			    "failed to save the FW paging image\n");
			return (error);
		}

		error = iwl_send_paging_cmd(sc, fw);
		if (error != 0) {
			device_printf(sc->sc_dev,
			    "failed to send the paging cmd\n");
			iwl_free_fw_paging(sc);
			return (error);
		}
	}

	return (0);
}

/*
 * Host commands.
 */

int
iwl_send_cmd(struct iwl_softc *sc, struct iwl_host_cmd *hcmd)
{
	struct iwl_tx_ring *ring = &sc->txq[sc->cmdqid];
	struct iwl_tfd *desc;
	struct iwl_tx_data *txdata;
	struct iwl_device_cmd *cmd;
	struct mbuf *m;
	bus_dma_segment_t seg;
	bus_addr_t paddr;
	uint32_t addr_lo;
	int error = 0, i, paylen, off, nsegs;
	int idx, code, async, group_id;
	size_t hdrlen, datasz;
	uint8_t *data;
	int generation = sc->sc_generation;

	IWL_LOCK_ASSERT(sc);

	code = hcmd->id;
	async = hcmd->flags & IWL_CMD_ASYNC;
	idx = ring->cur;

	for (i = 0, paylen = 0; i < nitems(hcmd->len); i++)
		paylen += hcmd->len[i];

	hcmd->resp_pkt = NULL;

	/* The firmware has crashed; it will not answer. */
	if (sc->sc_flags & IWL_FLAG_HW_ERR)
		return (ENXIO);

	/*
	 * Async commands (e.g. LQ updates) are also sent from the
	 * interrupt path.  Never let the ring wrap onto a slot the
	 * firmware has not completed yet.
	 */
	if (ring->queued >= IWL_TX_RING_COUNT - 1)
		return (async ? ENOSPC : EBUSY);

	/* If this command waits for a response, allocate response buffer. */
	if (hcmd->flags & IWL_CMD_WANT_RESP) {
		uint8_t *resp_buf;

		KASSERT(!async, ("invalid WANT_RESP|ASYNC"));
		KASSERT(hcmd->resp_pkt_len >= sizeof(struct iwl_rx_packet),
		    ("response buffer too small"));
		KASSERT(hcmd->resp_pkt_len <= IWL_CMD_RESP_MAX,
		    ("response buffer too large"));
		if (sc->sc_cmd_resp_pkt[idx] != NULL)
			return (ENOSPC);
		resp_buf = malloc(hcmd->resp_pkt_len, M_DEVBUF,
		    M_NOWAIT | M_ZERO);
		if (resp_buf == NULL)
			return (ENOMEM);
		sc->sc_cmd_resp_pkt[idx] = (struct iwl_rx_packet *)resp_buf;
		sc->sc_cmd_resp_len[idx] = hcmd->resp_pkt_len;
	} else {
		sc->sc_cmd_resp_pkt[idx] = NULL;
	}

	if (sc->sc_flags & IWL_FLAG_STOPPED &&
	    (hcmd->flags & IWL_CMD_SEND_IN_RFKILL) == 0) {
		error = ENXIO;
		goto out;
	}

	desc = &ring->desc[idx];
	txdata = &ring->data[idx];

	group_id = iwl_cmd_groupid(code);
	if (group_id != 0) {
		hdrlen = sizeof(cmd->hdr_wide);
		datasz = sizeof(cmd->data_wide);
	} else {
		hdrlen = sizeof(cmd->hdr);
		datasz = sizeof(cmd->data);
	}

	if (paylen > datasz) {
		/* Command is too large to fit in pre-allocated space. */
		size_t totlen = hdrlen + paylen;
		if (paylen > IWL_MAX_CMD_PAYLOAD_SIZE) {
			device_printf(sc->sc_dev,
			    "firmware command too long (%zd bytes)\n", totlen);
			error = EINVAL;
			goto out;
		}
		m = m_getjcl(M_NOWAIT, MT_DATA, M_PKTHDR, IWL_RBUF_SIZE);
		if (m == NULL) {
			error = ENOBUFS;
			goto out;
		}
		m->m_len = m->m_pkthdr.len = m->m_ext.ext_size;
		error = bus_dmamap_load_mbuf_sg(ring->data_dmat,
		    txdata->map, m, &seg, &nsegs, BUS_DMA_NOWAIT);
		if (error != 0) {
			device_printf(sc->sc_dev,
			    "could not map command mbuf (error %d)\n", error);
			m_freem(m);
			goto out;
		}
		txdata->m = m; /* mbuf will be freed in iwl_cmd_done() */
		cmd = mtod(m, struct iwl_device_cmd *);
		paddr = seg.ds_addr;
	} else {
		cmd = &ring->cmd[idx];
		paddr = txdata->cmd_paddr;
	}

	if (group_id != 0) {
		cmd->hdr_wide.opcode = iwl_cmd_opcode(code);
		cmd->hdr_wide.group_id = group_id;
		cmd->hdr_wide.qid = ring->qid;
		cmd->hdr_wide.idx = idx;
		cmd->hdr_wide.length = htole16(paylen);
		cmd->hdr_wide.version = iwl_cmd_version(code);
		data = cmd->data_wide;
	} else {
		cmd->hdr.code = code;
		cmd->hdr.flags = 0;
		cmd->hdr.qid = ring->qid;
		cmd->hdr.idx = idx;
		data = cmd->data;
	}

	for (i = 0, off = 0; i < nitems(hcmd->data); i++) {
		if (hcmd->len[i] == 0)
			continue;
		memcpy(data + off, hcmd->data[i], hcmd->len[i]);
		off += hcmd->len[i];
	}
	KASSERT(off == paylen, ("off %d != paylen %d", off, paylen));

	memset(desc, 0, sizeof(*desc));
	addr_lo = htole32((uint32_t)paddr);
	memcpy(&desc->tbs[0].lo, &addr_lo, sizeof(uint32_t));
	desc->tbs[0].hi_n_len = htole16(iwl_get_dma_hi_addr(paddr) |
	    ((hdrlen + paylen) << 4));
	desc->num_tbs = 1;

	if (paylen > datasz) {
		bus_dmamap_sync(ring->data_dmat, txdata->map,
		    BUS_DMASYNC_PREWRITE);
	} else {
		bus_dmamap_sync(ring->cmd_dma.tag, ring->cmd_dma.map,
		    BUS_DMASYNC_PREWRITE);
	}
	bus_dmamap_sync(ring->desc_dma.tag, ring->desc_dma.map,
	    BUS_DMASYNC_PREWRITE);

	IWL_DPRINTF(sc, IWL_DEBUG_CMD, "sending command 0x%x qid %d idx %d "
	    "len %d%s\n", code, ring->qid, idx, paylen,
	    async ? " (async)" : "");

	iwl_update_sched(sc, ring->qid, idx, 0, 0);

	/* Kick command ring. */
	ring->queued++;
	ring->cur = (ring->cur + 1) % IWL_TX_RING_COUNT;
	IWL_WRITE(sc, IWL_HBUS_TARG_WRPTR, ring->qid << 8 | ring->cur);

	if (!async) {
		error = msleep(desc, &sc->sc_mtx, 0, "iwlcmd", hz);
		if (error == 0) {
			/* if hardware is no longer up, return error */
			if (generation != sc->sc_generation) {
				error = ENXIO;
				goto out;
			}

			hcmd->resp_pkt = (void *)sc->sc_cmd_resp_pkt[idx];
			sc->sc_cmd_resp_pkt[idx] = NULL;
		} else if (error == EWOULDBLOCK) {
			if (generation != sc->sc_generation) {
				/* Hardware went away while we slept. */
				error = ENXIO;
			} else {
				device_printf(sc->sc_dev,
				    "command 0x%x (idx %d) timed out\n",
				    code, idx);
				error = ETIMEDOUT;
			}
		}
	}
out:
	if ((hcmd->flags & IWL_CMD_WANT_RESP) && error != 0 &&
	    sc->sc_cmd_resp_pkt[idx] != NULL) {
		free(sc->sc_cmd_resp_pkt[idx], M_DEVBUF);
		sc->sc_cmd_resp_pkt[idx] = NULL;
	}

	return (error);
}

int
iwl_send_cmd_pdu(struct iwl_softc *sc, uint32_t id, uint32_t flags,
    uint16_t len, const void *data)
{
	struct iwl_host_cmd cmd = {
		.id = id,
		.len = { len, },
		.data = { data, },
		.flags = flags,
	};

	return (iwl_send_cmd(sc, &cmd));
}

int
iwl_send_cmd_status(struct iwl_softc *sc, struct iwl_host_cmd *cmd,
    uint32_t *status)
{
	struct iwl_rx_packet *pkt;
	struct iwl_cmd_response *resp;
	int error, resp_len;

	KASSERT((cmd->flags & IWL_CMD_WANT_RESP) == 0, ("invalid command"));
	cmd->flags |= IWL_CMD_WANT_RESP;
	cmd->resp_pkt_len = sizeof(*pkt) + sizeof(*resp);

	error = iwl_send_cmd(sc, cmd);
	if (error != 0)
		return (error);

	pkt = cmd->resp_pkt;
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
	*status = le32toh(resp->status);
out:
	iwl_free_resp(sc, cmd);
	return (error);
}

int
iwl_send_cmd_pdu_status(struct iwl_softc *sc, uint32_t id, uint16_t len,
    const void *data, uint32_t *status)
{
	struct iwl_host_cmd cmd = {
		.id = id,
		.len = { len, },
		.data = { data, },
	};

	return (iwl_send_cmd_status(sc, &cmd, status));
}

void
iwl_free_resp(struct iwl_softc *sc, struct iwl_host_cmd *hcmd)
{
	KASSERT((hcmd->flags & IWL_CMD_WANT_RESP) == IWL_CMD_WANT_RESP,
	    ("hcmd flags %x", hcmd->flags));
	free(hcmd->resp_pkt, M_DEVBUF);
	hcmd->resp_pkt = NULL;
}

/*
 * Complete a host command: free resources of slot idx and wake up the
 * thread sleeping in iwl_send_cmd().
 */
void
iwl_cmd_done(struct iwl_softc *sc, int qid, int idx, int code)
{
	struct iwl_tx_ring *ring = &sc->txq[sc->cmdqid];
	struct iwl_tx_data *data;

	if (qid != sc->cmdqid)
		return;	/* Not a command ack. */

	data = &ring->data[idx];

	if (data->m != NULL) {
		bus_dmamap_sync(ring->data_dmat, data->map,
		    BUS_DMASYNC_POSTWRITE);
		bus_dmamap_unload(ring->data_dmat, data->map);
		m_freem(data->m);
		data->m = NULL;
	}
	wakeup(&ring->desc[idx]);

	if (ring->queued == 0)
		IWL_DPRINTF(sc, IWL_DEBUG_CMD,
		    "unexpected firmware response to command 0x%x\n", code);
	else
		ring->queued--;
}

/*
 * Fill in the scheduler byte count table entry for TFD idx of queue qid.
 */
void
iwl_update_sched(struct iwl_softc *sc, int qid, int idx, uint8_t sta_id,
    uint16_t len)
{
	struct iwl_agn_scd_bc_tbl *scd_bc_tbl;
	uint16_t val;

	scd_bc_tbl = sc->sched_dma.vaddr;

	len += IWL_TX_CRC_SIZE + IWL_TX_DELIMITER_SIZE;
	if (sc->sc_capaflags & IWL_UCODE_TLV_FLAGS_DW_BC_TABLE)
		len = roundup(len, 4) / 4;

	val = htole16(sta_id << 12 | len);

	/* Update TX scheduler. */
	scd_bc_tbl[qid].tfd_offset[idx] = val;
	if (idx < IWL_TFD_QUEUE_SIZE_BC_DUP)
		scd_bc_tbl[qid].tfd_offset[IWL_TFD_QUEUE_SIZE_MAX + idx] = val;

	/*
	 * bus_dma(9): the CPU writes first, then PREWRITE makes them
	 * visible to the device.  The device keeps reading the table,
	 * so there is no POSTWRITE here.
	 */
	bus_dmamap_sync(sc->sched_dma.tag, sc->sched_dma.map,
	    BUS_DMASYNC_PREWRITE);
}

/*
 * Invalidate the scheduler byte count table entry for TFD idx of queue
 * qid once its frame is done, so a stale length is never used again.
 */
static void
iwl_reset_sched(struct iwl_softc *sc, int qid, int idx, uint8_t sta_id)
{
	struct iwl_agn_scd_bc_tbl *scd_bc_tbl;
	uint16_t val;

	scd_bc_tbl = sc->sched_dma.vaddr;

	val = htole16(sta_id << 12 | 1);

	scd_bc_tbl[qid].tfd_offset[idx] = val;
	if (idx < IWL_TFD_QUEUE_SIZE_BC_DUP)
		scd_bc_tbl[qid].tfd_offset[IWL_TFD_QUEUE_SIZE_MAX + idx] = val;

	bus_dmamap_sync(sc->sched_dma.tag, sc->sched_dma.map,
	    BUS_DMASYNC_PREWRITE);
}

/*
 * Free every TX slot from ring->tail up to, but not including, idx and
 * hand its frame back to net80211.  idx comes from the scheduler SSN in
 * a TX response: every frame before it is done, even one whose own
 * response was lost.  This is the only place that advances ring->tail.
 */
void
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

/*
 * Error log dumps.
 */

/*
 * Note: This structure is read from the device with IO accesses,
 * and the reading already does the endian conversion. As it is
 * read with uint32_t-sized accesses, any members with a different size
 * need to be ordered correctly though!
 */
struct iwl_error_event_table {
	uint32_t valid;		/* (nonzero) valid, (0) log is empty */
	uint32_t error_id;		/* type of error */
	uint32_t trm_hw_status0;	/* TRM HW status */
	uint32_t trm_hw_status1;	/* TRM HW status */
	uint32_t blink2;		/* branch link */
	uint32_t ilink1;		/* interrupt link */
	uint32_t ilink2;		/* interrupt link */
	uint32_t data1;		/* error-specific data */
	uint32_t data2;		/* error-specific data */
	uint32_t data3;		/* error-specific data */
	uint32_t bcon_time;		/* beacon timer */
	uint32_t tsf_low;		/* network timestamp function timer */
	uint32_t tsf_hi;		/* network timestamp function timer */
	uint32_t gp1;		/* GP1 timer register */
	uint32_t gp2;		/* GP2 timer register */
	uint32_t fw_rev_type;	/* firmware revision type */
	uint32_t major;		/* uCode version major */
	uint32_t minor;		/* uCode version minor */
	uint32_t hw_ver;		/* HW Silicon version */
	uint32_t brd_ver;		/* HW board version */
	uint32_t log_pc;		/* log program counter */
	uint32_t frame_ptr;		/* frame pointer */
	uint32_t stack_ptr;		/* stack pointer */
	uint32_t hcmd;		/* last host command header */
	uint32_t isr0;		/* isr status register LMPM_NIC_ISR0 */
	uint32_t isr1;		/* isr status register LMPM_NIC_ISR1 */
	uint32_t isr2;		/* isr status register LMPM_NIC_ISR2 */
	uint32_t isr3;		/* isr status register LMPM_NIC_ISR3 */
	uint32_t isr4;		/* isr status register LMPM_NIC_ISR4 */
	uint32_t last_cmd_id;	/* last HCMD id handled by the firmware */
	uint32_t wait_event;		/* wait event() caller address */
	uint32_t l2p_control;	/* L2pControlField */
	uint32_t l2p_duration;	/* L2pDurationField */
	uint32_t l2p_mhvalid;	/* L2pMhValidBits */
	uint32_t l2p_addr_match;	/* L2pAddrMatchStat */
	uint32_t lmpm_pmg_sel;	/* indicate which clocks are turned on */
	uint32_t u_timestamp;	/* indicate when the date and time of the
				 * compilation */
	uint32_t flow_handler;	/* FH read/write pointers, RX credit */
} __packed /* LOG_ERROR_TABLE_API_S_VER_3 */;

/*
 * UMAC error struct - relevant starting from family 8000 chip.
 */
struct iwl_umac_error_event_table {
	uint32_t valid;		/* (nonzero) valid, (0) log is empty */
	uint32_t error_id;	/* type of error */
	uint32_t blink1;	/* branch link */
	uint32_t blink2;	/* branch link */
	uint32_t ilink1;	/* interrupt link */
	uint32_t ilink2;	/* interrupt link */
	uint32_t data1;		/* error-specific data */
	uint32_t data2;		/* error-specific data */
	uint32_t data3;		/* error-specific data */
	uint32_t umac_major;
	uint32_t umac_minor;
	uint32_t frame_pointer;	/* core register 27*/
	uint32_t stack_pointer;	/* core register 28 */
	uint32_t cmd_header;	/* latest host cmd sent to UMAC */
	uint32_t nic_isr_pref;	/* ISR status register */
} __packed;

static void
iwl_nic_umac_error(struct iwl_softc *sc)
{
	struct iwl_umac_error_event_table table;
	uint32_t base;

	base = sc->sc_uc_umac_error_event_table;
	if (base < 0x800000) {
		device_printf(sc->sc_dev,
		    "invalid UMAC error log pointer 0x%08x\n", base);
		return;
	}
	if (iwl_read_mem(sc, base, &table, sizeof(table) / sizeof(uint32_t))) {
		device_printf(sc->sc_dev, "reading UMAC errlog failed\n");
		return;
	}

	device_printf(sc->sc_dev, "UMAC error 0x%08x branch 0x%08x/0x%08x "
	    "ilink 0x%08x/0x%08x data 0x%08x 0x%08x 0x%08x ver %u.%u "
	    "last cmd 0x%08x\n", table.error_id, table.blink1, table.blink2,
	    table.ilink1, table.ilink2, table.data1, table.data2, table.data3,
	    table.umac_major, table.umac_minor, table.cmd_header);
}

/*
 * Dump the firmware's error log, which helps a lot when debugging
 * firmware crashes ("SYSASSERT"s).
 */
void
iwl_nic_error(struct iwl_softc *sc)
{
	struct iwl_error_event_table table;
	uint32_t base;

	device_printf(sc->sc_dev, "dumping device error log\n");
	base = sc->sc_uc_error_event_table;
	if (base < 0x400000) {
		device_printf(sc->sc_dev,
		    "invalid error log pointer 0x%08x\n", base);
		return;
	}

	if (iwl_read_mem(sc, base, &table, sizeof(table) / sizeof(uint32_t))) {
		device_printf(sc->sc_dev, "reading errlog failed\n");
		return;
	}

	if (!table.valid) {
		device_printf(sc->sc_dev, "errlog not found, skipping\n");
		return;
	}

	device_printf(sc->sc_dev, "LMAC error 0x%08x trm 0x%08x/0x%08x "
	    "branch 0x%08x ilink 0x%08x/0x%08x data 0x%08x 0x%08x 0x%08x "
	    "tsf 0x%08x%08x fw %u.%u hw 0x%08x hcmd 0x%08x last cmd 0x%08x\n",
	    table.error_id, table.trm_hw_status0, table.trm_hw_status1,
	    table.blink2, table.ilink1, table.ilink2, table.data1,
	    table.data2, table.data3, table.tsf_hi, table.tsf_low,
	    table.major, table.minor, table.hw_ver, table.hcmd,
	    table.last_cmd_id);

	if (sc->sc_uc_umac_error_event_table)
		iwl_nic_umac_error(sc);
}

/*
 * Interrupt handling.
 */

/*
 * Process all closed receive buffers.  Received 802.11 frames are queued
 * on 'ml' and handed to net80211 by the caller once the driver lock has
 * been dropped.
 */
static void
iwl_notif_intr_ml(struct iwl_softc *sc, struct mbufq *ml)
{
	struct iwl_rx_ring *ring = &sc->rxq;
	uint16_t hw;
	int count = IWL_RX_MQ_RING_COUNT;

	bus_dmamap_sync(ring->stat_dma.tag, ring->stat_dma.map,
	    BUS_DMASYNC_POSTREAD);

	hw = le16toh(ring->stat->closed_rb_num) & 0xfff;
	hw &= (count - 1);
	while (ring->cur != hw) {
		struct iwl_rx_data *data = &ring->data[ring->cur];

		iwl_rx_pkt(sc, data, ml);
		ring->cur = (ring->cur + 1) % count;
		if (sc->sc_flags & IWL_FLAG_HW_ERR)
			break;
	}

	/*
	 * Tell the firmware what we have processed.
	 * Seems like the hardware gets upset unless we align the write by 8??
	 */
	hw = (hw == 0) ? count - 1 : hw - 1;
	IWL_WRITE(sc, IWL_RFH_Q0_FRBDCB_WIDX_TRG, hw & ~7);
}

static void
iwl_deliver(struct iwl_softc *sc, struct mbufq *ml)
{
	struct ieee80211com *ic = &sc->sc_ic;
	struct ieee80211_node *ni;
	struct mbuf *m;

	while ((m = mbufq_dequeue(ml)) != NULL) {
		ni = ieee80211_find_rxnode(ic,
		    mtod(m, struct ieee80211_frame_min *));
		if (ni != NULL) {
			(void)ieee80211_input_mimo(ni, m);
			ieee80211_free_node(ni);
		} else
			(void)ieee80211_input_mimo_all(ic, m);
	}
}

static void
iwl_notif_intr(struct iwl_softc *sc)
{
	struct mbufq ml;

	mbufq_init(&ml, IWL_RX_DELIVER_MAX);
	iwl_notif_intr_ml(sc, &ml);
	if (mbufq_len(&ml) != 0) {
		IWL_UNLOCK(sc);
		iwl_deliver(sc, &ml);
		IWL_LOCK(sc);
	}
}

void
iwl_intr(void *arg)
{
	struct iwl_softc *sc = arg;
	uint32_t r1, r2;
	int isperiodic = 0;

	IWL_LOCK(sc);
	IWL_WRITE(sc, IWL_CSR_INT_MASK, 0);

	if (sc->sc_flags & IWL_FLAG_USE_ICT) {
		uint32_t *ict = sc->ict_dma.vaddr;
		uint32_t tmp;

		bus_dmamap_sync(sc->ict_dma.tag, sc->ict_dma.map,
		    BUS_DMASYNC_POSTREAD);
		tmp = le32toh(ict[sc->ict_cur]);
		if (tmp == 0)
			goto out_ena;

		/*
		 * ok, there was something.  keep plowing until we have all.
		 */
		r1 = r2 = 0;
		while (tmp) {
			r1 |= tmp;
			ict[sc->ict_cur] = 0;
			sc->ict_cur = (sc->ict_cur + 1) % IWL_ICT_COUNT;
			tmp = le32toh(ict[sc->ict_cur]);
		}
		bus_dmamap_sync(sc->ict_dma.tag, sc->ict_dma.map,
		    BUS_DMASYNC_PREWRITE);

		/* this is where the fun begins.  don't ask */
		if (r1 == 0xffffffff)
			r1 = 0;

		/* i am not expected to understand this */
		if (r1 & 0xc0000)
			r1 |= 0x8000;
		r1 = (0xff & r1) | ((0xff00 & r1) << 16);
	} else {
		r1 = IWL_READ(sc, IWL_CSR_INT);
		/* "hardware gone" (where, fishing?) */
		if (r1 == 0xffffffff || (r1 & 0xfffffff0) == 0xa5a5a5a0)
			goto out;
		r2 = IWL_READ(sc, IWL_CSR_FH_INT_STATUS);
	}
	if (r1 == 0 && r2 == 0)
		goto out_ena;

	IWL_WRITE(sc, IWL_CSR_INT, r1 | ~sc->sc_intmask);

	/* ignored */
	r1 &= ~(IWL_CSR_INT_BIT_ALIVE | IWL_CSR_INT_BIT_SCD);

	if (r1 & IWL_CSR_INT_BIT_RF_KILL) {
		taskqueue_enqueue(sc->sc_tq, &sc->sc_rftoggle_task);
	}

	if (r1 & IWL_CSR_INT_BIT_SW_ERR) {
		device_printf(sc->sc_dev, "fatal firmware error\n");
		iwl_nic_error(sc);
		sc->sc_flags |= IWL_FLAG_HW_ERR;
		/*
		 * Wake up any sleeping command so it can bail out now
		 * instead of waiting for its timeout.
		 */
		sc->sc_generation++;
		iwl_tx_ring_wakeup(&sc->txq[sc->cmdqid]);
		wakeup(&sc->sc_uc_intr);
		taskqueue_enqueue(sc->sc_tq, &sc->sc_restart_task);
		goto out;
	}

	if (r1 & IWL_CSR_INT_BIT_HW_ERR) {
		device_printf(sc->sc_dev, "hardware error, stopping device\n");
		sc->sc_flags |= IWL_FLAG_HW_ERR;
		sc->sc_generation++;
		iwl_tx_ring_wakeup(&sc->txq[sc->cmdqid]);
		wakeup(&sc->sc_uc_intr);
		taskqueue_enqueue(sc->sc_tq, &sc->sc_restart_task);
		goto out;
	}

	/* firmware chunk loaded */
	if (r1 & IWL_CSR_INT_BIT_FH_TX) {
		IWL_WRITE(sc, IWL_CSR_FH_INT_STATUS, IWL_CSR_FH_INT_TX_MASK);
		sc->sc_fw_chunk_done = 1;
		wakeup(&sc->sc_fw);
	}

	if (r1 & IWL_CSR_INT_BIT_RX_PERIODIC) {
		IWL_WRITE(sc, IWL_CSR_INT, IWL_CSR_INT_BIT_RX_PERIODIC);
		if ((r1 & (IWL_CSR_INT_BIT_FH_RX | IWL_CSR_INT_BIT_SW_RX)) == 0)
			IWL_WRITE_1(sc,
			    IWL_CSR_INT_PERIODIC_REG, IWL_CSR_INT_PERIODIC_DIS);
		isperiodic = 1;
	}

	if ((r1 & (IWL_CSR_INT_BIT_FH_RX | IWL_CSR_INT_BIT_SW_RX)) ||
	    isperiodic) {
		IWL_WRITE(sc, IWL_CSR_FH_INT_STATUS, IWL_CSR_FH_INT_RX_MASK);

		iwl_notif_intr(sc);

		/* enable periodic interrupt, see above */
		if (r1 & (IWL_CSR_INT_BIT_FH_RX | IWL_CSR_INT_BIT_SW_RX) &&
		    !isperiodic)
			IWL_WRITE_1(sc, IWL_CSR_INT_PERIODIC_REG,
			    IWL_CSR_INT_PERIODIC_ENA);
	}

out_ena:
	iwl_restore_interrupts(sc);
out:
	IWL_UNLOCK(sc);
}
