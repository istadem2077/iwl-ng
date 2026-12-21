#!/bin/sh
# Compile-check the iwlng sources against a FreeBSD kernel source tree from a
# non-FreeBSD host (e.g. Linux with clang).  This only verifies that the code
# compiles cleanly with kernel flags; it does not link a module.
#
#   SYSDIR=/path/to/freebsd-src/sys tools/kcheck.sh
#
# On FreeBSD itself just use: cd sys/modules/iwlng && make
set -e
: "${SYSDIR:?set SYSDIR to a FreeBSD sys/ directory}"
TOP=$(cd "$(dirname "$0")/.." && pwd)
OBJ=${OBJ:-$TOP/obj-kcheck}
mkdir -p "$OBJ/machine"
# machine/ -> amd64 headers
for f in "$SYSDIR"/amd64/include/*.h; do ln -sf "$f" "$OBJ/machine/"; done
ln -sfn "$SYSDIR/x86/include" "$OBJ/x86"
# kobj interface headers
for m in kern/device_if.m kern/bus_if.m dev/pci/pci_if.m; do
	( cd "$OBJ" && awk -f "$SYSDIR/tools/makeobjops.awk" "$SYSDIR/$m" -h )
done
: > "$OBJ/opt_wlan.h"; : > "$OBJ/opt_inet.h"; : > "$OBJ/opt_inet6.h"
echo '#define IWLNG_DEBUG 1' > "$OBJ/opt_iwlng.h"
CFLAGS="-target x86_64-unknown-freebsd15.0 -O2 -pipe -fno-strict-aliasing \
 -D_KERNEL -DKLD_MODULE -nostdinc -I$OBJ -I$TOP/sys -I$SYSDIR \
 -I$SYSDIR/contrib/ck/include -include $SYSDIR/sys/param.h \
 -fno-common -ffreestanding -fwrapv -fstack-protector -mno-red-zone \
 -mno-mmx -mno-sse -msoft-float -fno-asynchronous-unwind-tables -mcmodel=kernel \
 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare \
 -Wno-missing-field-initializers -Wredundant-decls -Wnested-externs \
 -Wstrict-prototypes -Wmissing-prototypes -Wpointer-arith -Wcast-qual \
 -Wundef -Wno-pointer-sign -Wmissing-include-dirs -Wno-unknown-pragmas \
 -Wno-error=tautological-compare -Wno-cast-qual -Wno-ignored-qualifiers -D__printf__=__freebsd_kprintf__ -Werror"
for s in "$TOP"/sys/dev/iwlng/*.c; do
	echo "CC $(basename "$s")"
	clang $CFLAGS -c "$s" -o "$OBJ/$(basename "$s" .c).o"
done
echo "OK"
