#!/bin/sh

# Entune 2.0 stock-unit backup script, run by entune-menu from a USB drive.
#
# Output layout and dump steps follow Android-Auto-on-Entune-13.5CY/tools/
# start.sh:
#   /fs/U0/<Platform code>_<serial>/
#     ident.txt, ls.log, df.log, path.log, mounts.log, syspag.log,
#     sloginfo.log, net_usb.log, ramfs.cpio, qspi_nor.dump, sd0.dump,
#     pidin_runtime.log, done, slot_backup.log,
#     slots/prog1/{secondary.ifs,info.txt}, slots/prog2/{secondary.ifs,info.txt},
#     logs/maintenance.log
#
# Differences from start.sh:
#   - SSH/Android Auto are not started; the menu has its own Run action.
#   - The unsafe "pidin fds" probe is never run (it can trip the hardware
#     watchdog).  All other pidin runtime views are collected.
#   - Shutdown/unmount is left to the menu so the user can see the result
#     and choose Shutdown Unit or return to the menu.
#
# Usage: backup.sh [usb-root] [status-file]
# Status file lines (atomic rename):
#   RUNNING|<0..100>|<stage>|<output-dir>
#   DONE|<100>|BACKUP COMPLETE|<output-dir>
#   SKIP|<100>|BACKUP ALREADY EXISTS|<output-dir>
#   FAIL|<0..99>|<reason>|<output-dir>

LC_ALL=C
LANG=C
export LC_ALL LANG

ROOT=${1:-/fs/U0}
STATUS=${2:-/tmp/entune-backup.status}

status() {
	echo "$1" > "$STATUS.tmp" 2>/dev/null && mv -f "$STATUS.tmp" "$STATUS" 2>/dev/null
}

# The stock Panasonic crash handler hard-resets the unit if a tool crashes.
slay -f dumper 2>/dev/null

if test ! -d "$ROOT" ;then
	echo "Backup root $ROOT not found"
	echo "FAIL|0|USB ROOT NOT FOUND|$ROOT" > "$STATUS" 2>/dev/null
	exit 1
fi

# ---------------------------------------------------------------------------
# Locate the per-unit NVRAM (SPID) directory.
#   /fs/sd0/p3/sys/srid  is the normal mount
#   /fs/backup           is a symlink to the same place
# ---------------------------------------------------------------------------
SRID=""
for d in /fs/sd0/p3/sys/srid /fs/backup ; do
	if test -e "$d/SPID_0120" ;then
		SRID="$d"
		break
	fi
done
[ -z "$SRID" ] && SRID=/fs/sd0/p3/sys/srid

SPID_MAIN="$SRID/SPID_0120"
SPID_SER="$SRID/SPID_0092"

# Keep only characters that are safe in a directory name.
safe_name() {
	echo "$1" | awk '{
		o = ""; n = length($0)
		for (i = 1; i <= n; i++) {
			c = substr($0, i, 1)
			if (c ~ /[A-Za-z0-9._-]/) o = o c
		}
		print o
	}'
}

# Trim a short binary field down to its printable prefix (first line only).
clean_text() {
	awk 'BEGIN { for (i = 32; i < 127; i++) P[sprintf("%c", i)] = 1 }
	{
		o = ""; n = length($0)
		for (i = 1; i <= n; i++) {
			c = substr($0, i, 1)
			if (c in P) o = o c
			else break
		}
		print o
		exit
	}'
}

# Read a single NUL-terminated/padded ASCII field at a 0-based byte offset.
#   $1 = file, $2 = 0-based byte offset, $3 = max byte length
spid_field() {
	[ -r "$1" ] || return 1
	dd if="$1" bs=1 skip="$2" count="$3" 2>/dev/null | clean_text
}

# ---------------------------------------------------------------------------
# Minimal cpio "newc" archive writer.  Extract on a PC with:
#   cpio -idmv < <name>.cpio      or      bsdtar -xf <name>.cpio
# ---------------------------------------------------------------------------
cpio_add() {
	# $1 = archive, $2 = source file, $3 = name inside the archive
	_arch="$1"; _src="$2"; _name="$3"
	_size=$(wc -c < "$_src")
	_namesize=$(( ${#_name} + 1 ))
	awk -v ino="$CPIO_INO" -v mode=33188 -v size="$_size" -v name="$_name" -v namesize="$_namesize" '
		BEGIN {
			printf "070701%08x%08x%08x%08x%08x%08x%08x%08x%08x%08x%08x%08x%08x", \
				ino, mode, 0, 0, 1, 0, size, 0, 0, 0, 0, namesize, 0
			printf "%s%c", name, 0
			pad = (4 - ((110 + namesize) % 4)) % 4
			for (i = 0; i < pad; i++) printf "%c", 0
		}' >> "$_arch"
	cat "$_src" >> "$_arch"
	_pad=$(( (4 - (_size % 4)) % 4 ))
	if [ "$_pad" -gt 0 ]; then
		awk -v n="$_pad" 'BEGIN { for (i = 0; i < n; i++) printf "%c", 0 }' >> "$_arch"
	fi
	CPIO_INO=$((CPIO_INO + 1))
}

cpio_trailer() {
	awk 'BEGIN {
		printf "070701%08x%08x%08x%08x%08x%08x%08x%08x%08x%08x%08x%08x%08x", \
			0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 11, 0
		printf "TRAILER!!!%c", 0
		pad = (4 - ((110 + 11) % 4)) % 4
		for (i = 0; i < pad; i++) printf "%c", 0
	}' >> "$1"
}

# ---------------------------------------------------------------------------
# Read the unit identity (24-byte SPID header + 0-based field offsets).
# ---------------------------------------------------------------------------
status "RUNNING|2|READING UNIT IDENTITY|$ROOT"

DIST=$(spid_field "$SPID_MAIN" 24 11)
PART=$(spid_field "$SPID_MAIN" 45 11)
MODEL=$(spid_field "$SPID_MAIN" 60 11)
VEHICLE=$(spid_field "$SPID_MAIN" 97 15)
PLATFORM=$(spid_field "$SPID_MAIN" 193 13)
SERIAL=$(spid_field "$SPID_SER" 24 16)

case "$DIST" in
	BAD|"") DIST="UNKNOWN" ;;
esac
[ -z "$PLATFORM" ] && PLATFORM="UNKNOWN"
[ -z "$SERIAL" ] && SERIAL="UNKNOWN"

PLATFORM_SAFE=$(safe_name "$PLATFORM")
SERIAL_SAFE=$(safe_name "$SERIAL")
[ -z "$PLATFORM_SAFE" ] && PLATFORM_SAFE=UNKNOWN
[ -z "$SERIAL_SAFE" ] && SERIAL_SAFE=UNKNOWN

OUT="$ROOT/${PLATFORM_SAFE}_${SERIAL_SAFE}"

# ---------------------------------------------------------------------------
# Do not dump twice into the same folder.
# ---------------------------------------------------------------------------
if test -s "$OUT/done" ;then
	echo "Previously dumped to $OUT, aborting"
	status "SKIP|100|BACKUP ALREADY EXISTS|$OUT"
	exit 0
fi

if mkdir -p "$OUT" ;then
	: > "$OUT/.write_test" 2>/dev/null || {
		echo "Output folder is not writable: $OUT"
		status "FAIL|0|USB WRITE FAILED|$OUT"
		exit 1
	}
	rm -f "$OUT/.write_test"
else
	echo "Cannot create output folder: $OUT"
	status "FAIL|0|CANNOT CREATE OUTPUT FOLDER|$OUT"
	exit 1
fi

FAILED=0
SECONDS=0
BAKSECONDS=0
status "RUNNING|5|WRITING IDENTIFICATION|$OUT"
echo $SECONDS seconds since start...

# -------------------------------------------------------------------
# Write the unit identification file.
# -------------------------------------------------------------------
{
	echo "Toyota AVN unit identification"
	echo "======================================"
	echo "Generated by entune-menu (HfofshbSnnk.ti)"
	echo "Output folder: $OUT"
	echo ""
	echo "Identity (from $SRID)"
	echo "--------------------------------------"
	echo "Distribution/variant code : $DIST"
	echo "Toyota part number        : $PART"
	echo "Manufacturer model        : $MODEL"
	echo "Platform code             : $PLATFORM"
	echo "Vehicle/region            : $VEHICLE"
	echo "Unit serial number        : $SERIAL"
	echo ""
	echo "Firmware versions"
	echo "-----------------"
	if test -e /fs/sd0/13cymain_version.dat ;then
		echo "13cymain_version.dat      : $(awk '{print $4}' /fs/sd0/13cymain_version.dat | clean_text)"
	fi
	if test -e /fs/sd0/j5_version.dat ;then
		echo "j5_version.dat            : $(cat /fs/sd0/j5_version.dat | clean_text)"
	fi
	if test -e /fs/sd0/usrconf/USRCONF ;then
		echo "NAV_APL_VERSION (USRCONF) : $(awk '/NAV_APL_VERSION/ {print $2; exit}' /fs/sd0/usrconf/USRCONF | clean_text)"
	fi
	echo "OS (uname)                : $(uname -a)"
	echo ""
} > "$OUT/ident.txt" 2>&1

status "RUNNING|8|COLLECTING LOGS|$OUT"

echo Getting ls...
ls -laR / > "$OUT/ls.log" 2>&1

echo Getting df...
df -k > "$OUT/df.log" 2>&1

echo Getting PATH...
echo $PATH > "$OUT/path.log" 2>&1

echo Getting mounts...
mount > "$OUT/mounts.log" 2>&1

echo Getting syspag...
pidin syspag > "$OUT/syspag.log" 2>&1

echo Getting sloginfo...
sloginfo > "$OUT/sloginfo.log" 2>&1

# USB, network interfaces, routing table, and io-pkt sysctl state
echo Getting USB and network state...
{
	echo "=== usb -vvv ==="
	usb -vvv
	echo "=== ifconfig -a ==="
	ifconfig -a
	echo "=== route -n show ==="
	route -n show
	echo "=== sysctl -a ==="
	sysctl -a
} > "$OUT/net_usb.log" 2>&1

# Pack volatile RAM filesystems (/proc/boot, /dev/shmem, /var, /fs/tmpfs, /dev/hd0)
status "RUNNING|12|ARCHIVING RAM FILESYSTEMS|$OUT"
BAKSECONDS=$SECONDS
SECONDS=0
echo Archiving volatile RAM filesystems...
RAM_ARCHIVE="$OUT/ramfs.cpio"
: > "$RAM_ARCHIVE"
CPIO_INO=1
for vdir in /proc/boot /dev/shmem /var /fs/tmpfs /dev/hd0 ; do
	[ -d "$vdir" ] || continue
	for vf in "$vdir"/* "$vdir"/.* "$vdir"/*/* "$vdir"/*/*/* "$vdir"/*/*/*/* ; do
		[ -f "$vf" ] && [ ! -L "$vf" ] && [ -r "$vf" ] || continue
		cpio_add "$RAM_ARCHIVE" "$vf" "ramfs${vf}"
	done
done
cpio_trailer "$RAM_ARCHIVE"
echo Archiving volatile RAM filesystems took $SECONDS seconds... > "$OUT/ramfs.log" 2>&1
echo Archiving volatile RAM filesystems took $SECONDS seconds...

# Detect the Jacinto 5 / DM814x-DM816x target.  Its flash/boot layout is not
# the DRA74x QSPI map, so skip the DRA74x /dev/mem QSPI dump and use the
# boot-record-free slot image copier.
UNAME_A=$(uname -a 2>&1)
IS_J5=0
case "$UNAME_A" in
	*DM814*|*DM816*) IS_J5=1 ;;
esac
if test -e /fs/sd0/j5_version.dat ;then
	IS_J5=1
fi

# Dump QSPI NOR flash (DRA74x only)
if test "$IS_J5" = "1" ;then
	status "RUNNING|22|SKIPPING QSPI NOR FLASH|$OUT"
else
	status "RUNNING|22|DUMPING QSPI NOR FLASH|$OUT"
fi
BAKSECONDS=$((BAKSECONDS + SECONDS))
SECONDS=0
if test "$IS_J5" = "1" ;then
	echo "QSPI NOR dump skipped on Jacinto 5 (DRA74x memory map does not apply)" > "$OUT/qspi_nor.dump.log" 2>&1
	echo "QSPI NOR dump skipped on Jacinto 5" >> "$OUT/ident.txt" 2>&1
	echo "Skipping QSPI NOR dump on Jacinto 5..."
else
	echo Dumping QSPI NOR flash...
	dd if=/dev/mem of="$OUT/qspi_nor.dump" bs=4096 skip=376832 count=8192 > "$OUT/qspi_nor.dump.log" 2>&1
	RC=$?
	echo Dumping QSPI NOR flash took $SECONDS seconds... >> "$OUT/qspi_nor.dump.log" 2>&1
	echo Dumping QSPI NOR flash took $SECONDS seconds...
	if test "$RC" != "0" ;then
		echo "WARNING: QSPI NOR dump failed (status $RC)" >> "$OUT/qspi_nor.dump.log" 2>&1
		FAILED=1
	fi

	# Append the NOR boot record (if this unit still has one).
	NOR="$OUT/qspi_nor.dump"
	if test -s "$NOR" ;then
		NOR_VER=$(dd if="$NOR" bs=1 skip=$((0x380078)) count=10 2>/dev/null | clean_text)
		NOR_PART=$(dd if="$NOR" bs=1 skip=$((0x380094)) count=5 2>/dev/null | clean_text)
		NOR_MODEL=$(dd if="$NOR" bs=1 skip=$((0x3800F0)) count=15 2>/dev/null | clean_text)
		{
			echo "NOR boot record (QSPI dump offset 0x380078)"
			echo "---------------------------------------------"
			if test -n "$NOR_VER" ;then
				echo "Version                   : $NOR_VER"
				echo "Part number               : $NOR_PART"
				echo "Model/ID                  : $NOR_MODEL"
			else
				echo "Not present (record area is zeroed on this unit)"
			fi
			echo ""
		} >> "$OUT/ident.txt" 2>&1
	fi
fi

# Save both boot-slot images (and manifests) through the shared helper.
# On Jacinto 5 use backup-image: copy /progX/secondary.ifs and write its
# manifest without opening the DRA74x boot-record/QSPI APIs.
status "RUNNING|28|BACKING UP BOOT SLOTS|$OUT"
BAKSECONDS=$((BAKSECONDS + SECONDS))
SECONDS=0
echo Backing up boot slots...
if test -x "$ROOT/entune-bootslot" ;then
	if test "$IS_J5" = "1" ;then SLOT_CMD=backup-image; else SLOT_CMD=backup; fi
	echo "=== prog1 ===" > "$OUT/slot_backup.log"
	"$ROOT/entune-bootslot" "$SLOT_CMD" prog1 "$ROOT" >> "$OUT/slot_backup.log" 2>&1
	RC1=$?
	echo "=== prog2 ===" >> "$OUT/slot_backup.log"
	"$ROOT/entune-bootslot" "$SLOT_CMD" prog2 "$ROOT" >> "$OUT/slot_backup.log" 2>&1
	RC2=$?
	if test "$RC1" != "0" -o "$RC2" != "0" ;then
		echo "WARNING: boot-slot backup failed (status $RC1/$RC2)" >> "$OUT/ident.txt" 2>&1
		FAILED=1
	fi
else
	echo "WARNING: entune-bootslot not found; boot-slot images not saved" >> "$OUT/ident.txt" 2>&1
fi
echo Backing up boot slots took $SECONDS seconds... >> "$OUT/slot_backup.log" 2>&1
echo Backing up boot slots took $SECONDS seconds...

# Dumping eMMC
status "RUNNING|32|DUMPING EMMC - ABOUT 15 MINUTES|$OUT"
BAKSECONDS=$((BAKSECONDS + SECONDS))
SECONDS=0
echo Dumping eMMC...
# Use the whole-device /dev/sd0 row (the partition row above it has a mount).
EMMC_TOTAL_KB=$(awk '$1 == "/dev/sd0" && $2 ~ /^[0-9]+$/ { v=$2 } END { if (v != "") print v }' "$OUT/df.log" 2>/dev/null)
[ -z "$EMMC_TOTAL_KB" ] && EMMC_TOTAL_KB=0
EMMC_DONE="${STATUS}.emmc.done"
EMMC_RC="${STATUS}.emmc.rc"
rm -f "$EMMC_DONE" "$EMMC_RC"
(
	dd if=/dev/sd0 of="$OUT/sd0.dump" bs=65536 > "$OUT/sd0.dump.log" 2>&1
	echo $? > "$EMMC_RC"
	: > "$EMMC_DONE"
) &
EMMC_PID=$!
EMMC_PCT=32
while test ! -f "$EMMC_DONE" ;do
	sleep 1
	test -f "$EMMC_DONE" && break
	if test "$EMMC_TOTAL_KB" -gt 0 ;then
		CUR_BYTES=$(ls -l "$OUT/sd0.dump" 2>/dev/null | awk '{ print $5; exit }')
		[ -z "$CUR_BYTES" ] && CUR_BYTES=0
		PCT=$(awk -v cur="$CUR_BYTES" -v total="$EMMC_TOTAL_KB" 'BEGIN {
			if (total <= 0 || cur < 0) { print 32; exit }
			p = 32 + int((cur / 1024) * 62 / total)
			if (p < 32) p = 32
			if (p > 93) p = 93
			print p
		}')
		if test "$PCT" != "$EMMC_PCT" ;then
			EMMC_PCT=$PCT
			status "RUNNING|$PCT|DUMPING EMMC - ABOUT 15 MINUTES|$OUT"
		fi
	fi
done
wait "$EMMC_PID" 2>/dev/null
if test -f "$EMMC_RC" ;then
	RC=$(cat "$EMMC_RC")
else
	RC=1
fi
rm -f "$EMMC_DONE" "$EMMC_RC"
echo Dumping eMMC took $SECONDS seconds... >> "$OUT/sd0.dump.log" 2>&1
echo Dumping eMMC took $SECONDS seconds...
if test "$RC" != "0" ;then
	echo "WARNING: eMMC dump failed (status $RC)" >> "$OUT/sd0.dump.log" 2>&1
	echo "WARNING: eMMC dump failed (status $RC)" >> "$OUT/ident.txt" 2>&1
	FAILED=1
fi

# ---------------------------------------------------------------------------
# Always kill the Panasonic dumphandler before running anything that might
# crash. /fs/sd0/dumper watches /proc/dumper, writes a core, then calls
# _sys_UpManage -> #### HARD RESET !! ####.
# ---------------------------------------------------------------------------
slay -f dumper 2>/dev/null

# Safe procnto-only runtime state.
# NOTE: "pidin fds" is intentionally omitted; probing custom automotive
# resource-manager descriptors can trip the hardware watchdog.
status "RUNNING|94|COLLECTING RUNTIME STATE|$OUT"
echo Getting runtime pidin state...
{
	echo "=== pidin info ==="
	pidin info
	echo "=== pidin arg ==="
	pidin arg
	echo "=== pidin env ==="
	pidin env
	echo "=== pidin irqs ==="
	pidin irqs
	echo "=== pidin mem ==="
	pidin mem
	echo "=== pidin pmem ==="
	pidin pmem
	echo "=== pidin backtrace ==="
	pidin backtrace
	echo "=== pidin channels ==="
	pidin channels
	echo "=== pidin extsched ==="
	pidin extsched
	echo "=== pidin fam ==="
	pidin fam
	echo "=== pidin flags ==="
	pidin flags
	echo "=== pidin map ==="
	pidin map
	echo "=== pidin net ==="
	pidin net
	echo "=== pidin rc ==="
	pidin rc
	echo "=== pidin regs ==="
	pidin regs
	echo "=== pidin rmasks ==="
	pidin rmasks
	echo "=== pidin sched ==="
	pidin sched
	echo "=== pidin sig ==="
	pidin sig
	echo "=== pidin sess ==="
	pidin sess
	echo "=== pidin threads ==="
	pidin threads
	echo "=== pidin timers ==="
	pidin timers
	echo "=== pidin times ==="
	pidin times
	echo "=== pidin ttimes ==="
	pidin ttimes
	echo "=== pidin user ==="
	pidin user
	echo "=== pidin syspage=system_private ==="
	pidin syspage=system_private
	echo "=== pidin syspage=qtime ==="
	pidin syspage=qtime
	echo "=== pidin syspage=callout ==="
	pidin syspage=callout
	echo "=== pidin syspage=cpuinfo ==="
	pidin syspage=cpuinfo
	echo "=== pidin syspage=cacheattr ==="
	pidin syspage=cacheattr
	echo "=== pidin syspage=asinfo ==="
	pidin syspage=asinfo
	echo "=== pidin syspage=hwinfo ==="
	pidin syspage=hwinfo
	echo "=== pidin syspage=typed_strings ==="
	pidin syspage=typed_strings
	echo "=== pidin syspage=strings ==="
	pidin syspage=strings
	echo "=== pidin syspage=intrinfo ==="
	pidin syspage=intrinfo
	echo "=== pidin syspage=smp ==="
	pidin syspage=smp
} > "$OUT/pidin_runtime.log" 2>&1

if test "$FAILED" != "0" ;then
	echo "Backup incomplete; no done marker written"
	status "FAIL|99|BACKUP INCOMPLETE - CHECK LOG|$OUT"
	exit 1
fi

status "RUNNING|99|FINALIZING|$OUT"

# Mark done
SECONDS=$((BAKSECONDS + SECONDS))
echo "Dump completed after $SECONDS seconds (start-relative)"
echo $SECONDS > "$OUT/done"
{
	echo "Dump completed after $SECONDS seconds (start-relative)"
} >> "$OUT/ident.txt" 2>&1

cd ~
echo Total time was $SECONDS seconds...
status "DONE|100|BACKUP COMPLETE|$OUT"
exit 0
