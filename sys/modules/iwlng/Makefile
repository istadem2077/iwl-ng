# Out-of-tree build:	cd sys/modules/iwlng && make && make install
# In a FreeBSD source tree copy sys/dev/iwlng and sys/modules/iwlng over.

.PATH:	${.CURDIR}/../../dev/iwlng

KMOD=	if_iwlng
SRCS=	if_iwlng.c iwlng_pcie.c iwlng_fw.c iwlng_mvm.c
SRCS+=	device_if.h bus_if.h pci_if.h opt_wlan.h

CFLAGS+=	-I${.CURDIR}/../..

.include <bsd.kmod.mk>
