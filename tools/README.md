# Tools

Curated host- and target-side utilities for OpenEntune.  The one-off
reverse-engineering probes used during bring-up are intentionally not carried
here; only the transfer tools and the touch diagnostic are maintained.

| File | Runs on | Purpose |
| :--- | :--- | :--- |
| `uart_exec.py` | Host | Run commands or push files over the UART console. |
| `b64recv.c` | Target | Receive a compressed Base64 file from `uart_exec.py`. |
| `b64send.c` | Target | Emit a compressed Base64 file to the UART console. |
| `b64pull.py` | Host | Pull a file from the target using `b64send`. |
| `entune_encode.py` | Host | Encode/decode Entune `.ti` files (bitwise NOT). |
| `touch_diag.c` | Target | Panel touch/button diagnostic with touch takeover/restore. |
| `entune-bootslot.c` | Target | Inspect or change the persistent `/prog1`/`/prog2` boot slot. |

Prebuilt target binaries are written to `$OPENENTUNE_BUILD/tools/` by
`scripts/build-tools.sh`.

---

## 1. UART command execution and file transfer

`uart_exec.py` talks to the head unit through the `uart-pi` host's tmux
serial pane on `/dev/ser3` at `115200 8N1`.  Edit the `PI`, `LOG`, and serial
device details at the top of the script if your serial bridge differs.

### Run a shell command

```bash
tools/uart_exec.py "pidin ar | grep aa-app" --timeout 5
tools/uart_exec.py --tail 80
```

* A unique `echo` sentinel detects command completion even when console logs
  are interleaved.
* Pass `--no-sentinel` for commands that stop the shell or reboot the unit.
* Keep output small and avoid blocking commands (`top`, `sloginfo -w`,
  `pidin fds`, `cat /dev/...`).

### Push a file to the target

```bash
tools/uart_exec.py --timeout 60 \
    "/map/b64recv /map/aa-app.new 755" < build/aa-app/aa-app.stripped
```

`uart_exec.py` compresses piped stdin with zlib when that is smaller, wraps
it in an `B64Z` header, Base64-encodes it in 76-column lines, and sends it
after the target-side `b64recv` prints `READY:`.  Effective throughput is
about 8 KB/s; size `--timeout` as `compressed_kb / 6 + 10`.

On the target, replace a running binary with a temporary name followed by
`mv`; FAT32 and busy executables will not tolerate an in-place overwrite.
`b64recv` validates Base64, Adler-32, and uncompressed length, removes the
destination on error, and prints the uncompressed CRC-32 on success.

### Pull a file from the target

```bash
tools/uart_exec.py --timeout 30 \
    "/map/b64recv /map/b64send 755" < build/tools/b64send
tools/b64pull.py /map/aa.log ./aa.log --timeout 60
```

`b64send` compresses with zlib and prints `B64Z` framed Base64 followed by
`B64END`; `b64pull.py` runs it through `uart_exec.py` and reverses the
framing locally.

---

## 2. Entune `.ti` encoding

`entune_encode.py` implements the transformation performed by the target's
`decode` utility: every byte is inverted (`~byte`).  Encoding and decoding
are the same operation.

```bash
python3 tools/entune_encode.py GenericTool.sh HfofshbSnnk.ti
```

The stock `start.sh` runs `decode /fs/U0/HfofshbSnnk.ti /tmp/GenericTool.sh`
when a `.ti` file is present on a USB stick.  This is independent of the
persistent `/fs/sd0/p6/custom/` boot hook.

---

## 3. Touch diagnostic (`touch_diag`)

`touch_diag` is a fullscreen overlay diagnostic for the 13.5CY 800x480
panel.  It subscribes to the ACUA Switch Manager touch broadcast (`0x210` on
group `0x80000040`) and key broadcast (`0x211` on group `0x80000041`)
through `libacua.so`.  It draws a crosshair, a fading trail, and a status
overlay above the stock UI, and can temporarily take touch away from the
stock UI and restore it on exit.

### Build

```bash
source scripts/env.sh
scripts/gen-screen-stub.sh "$OPENENTUNE_LIBSCREEN"   # once
scripts/build-tools.sh
```

Output: `$OPENENTUNE_BUILD/tools/touch_diag`.

### Run

```bash
./touch_diag 120 0x7f02        # 2 minutes, takeover enabled (default)
./touch_diag 120 -N            # overlay only; stock UI keeps touch
./touch_diag 120 -n            # headless text dump, no Screen window
./touch_diag --restore         # restore listeners from /tmp/touch_regs.bak
./touch_diag --regtest         # verify snapshot/unregister/restore path
```

Exit is automatic after the timeout, after `Ctrl-C`/`SIGTERM`, or (with
`--keys`) after a double-press of `HOME` or `APPS` within 500 ms.
`openentuned` launches `touch_diag` with `-k`: the daemon owns the persistent
key listener and stops `touch_diag` on double `HOME`/`APPS`, while the overlay
shows touch events only.

### Options

| Option | Effect |
| :--- | :--- |
| `-t`, `--takeover` | Snapshot `vehicle.exe`'s touch listener table to `/tmp/touch_regs.bak`, unregister other `0x80000040` subscribers, then register this one. Restores on exit. Default. |
| `-N`, `--no-takeover` | Leave native listeners alone; overlay only. |
| `-r`, `--restore` | Put back missing touch listeners from the snapshot and exit. Safe after a crash or `SIGKILL`. |
| `-T`, `--regtest` | Snapshot, unregister, restore, and diff against the snapshot. |
| `--only <pno>` | With `--regtest`, restrict unregister to one node. |
| `-v`, `--verbose` | Print every PRESS/MOVE/RELEASE and KEY line. |
| `-q`, `--quiet` | Suppress per-message lines. |
| `-k`, `--no-keys` | Do not listen for physical buttons. Default. |
| `-K`, `--keys` | Listen for physical buttons on group `0x80000041`. Bench only: the entry cannot be removed, and its undrained queue after exit can overflow on later key presses. Reboot before further key use. |
| `-n`, `--no-screen` | Headless; no window, buffers, or rendering. |
| `-b`, `--block` | Blocking receive plus a 250 ms tick instead of polling. Lowest idle CPU. |
| `--poll <us>` | Poll interval in microseconds, default 5000. |
| `-h`, `--help` | Full help text. |

### NCUA rules and cautions

* Do **not** open `/dev/i2c4`; `vehicle.exe` exclusively owns the mXT540E
  digitizer.  ACUA broadcast is the supported path.
* Do **not** retry `Sw_Manager_registerListener_Touch()` in a loop: `-5`
  means the 30-entry listener table is full.  Report it and stop; never
  restart `vehicle.exe`.
* Key listeners (group `0x80000041`) cannot be unregistered because
  `vehicle.exe`'s unregister path only handles group `0x80000040`.  If a
  transient tool exits with a key entry still registered, ACUA continues
  queuing key messages to that dead pno; after ~35 messages the MM21 queue
  overflows and hard-resets the head unit.  That is why key listening is
  disabled by default and `openentuned` launches `touch_diag` with `-k`.
* Touch interception is fan-out, not consumption: registering a listener
  does not stop the stock UI.  `--takeover` works by temporarily
  unregistering the other subscribers and restoring them afterwards.
* Use node `0x7f02` for `touch_diag`; `aa-app` uses `0x7f03` for touch.  A
  node used for keys must not be reused for touch (`0x7f03` has been observed
  to fault inside `_sys_RcvMsg` when poisoned by stale entries).
* Do **not** attempt to read knob rotation or steering-wheel buttons; those
  are not published on ACUA.

### Physical button map

`touch_diag` decodes the nine physical controls on group `0x80000041`:

| Bit | Control |
| ---: | :--- |
| 8 | SEEK up |
| 9 | PHONE |
| 10 | AUDIO |
| 11 | EJECT |
| 22 | POWER/VOL knob press |
| 23 | TRACK down |
| 31 | TUNE knob press |
| 35 | HOME |
| 36 | APPS |

Knob rotation is not observable on the ACUA broadcast.

---

## 4. Boot slot selector (`entune-bootslot`)

`entune-bootslot` changes the Entune 2.0 boot slot through the stock
backup-data interface instead of poking OCM/loadjudge or flashing QSPI
directly.  It uses libacua's `Backup_DataRd`/`Backup_DataWt` with logical ID
100 (`SHRN`), updates `FROM_SYS_UPTBL_MNG` (offset `4`), clears
`FROM_SYS_ERR_RESET_CNT` (offset `0x31c`), sets `FROM_SYS_ROLLBACK_FLAG`
(offset `0x31d`), then calls `_sys_AsyncFWt()` and waits until the stock
flash manager has committed the QSPI record.

### Build and deploy

```bash
source scripts/env.sh
scripts/build-tools.sh
# target binaries:
#   build/tools/entune-bootslot
#   build/tools/entune-bootslot.stripped
```

Deploy to the shared eMMC path so it is available on both slots (including
stock `/prog2`, which has no SSH):

```bash
cat build/tools/entune-bootslot.stripped | \
    ssh root@10.1.1.47 'cat > /fs/sd0/p6/custom/entune-bootslot && chmod 755 /fs/sd0/p6/custom/entune-bootslot'
```

### Usage

```bash
entune-bootslot status            # current slot + persistent record fields
entune-bootslot current           # prints prog1 or prog2
entune-bootslot next              # persistent next-boot slot
entune-bootslot prog1             # set next boot to /prog1 (0xaa)
entune-bootslot prog2             # set next boot to /prog2 (0x55)
entune-bootslot set <prog1|prog2> # explicit form
entune-bootslot toggle            # flip persistent next-boot slot
```

`status` prints `current`, `next`, boot `counter`, `rollback`,
`install_status`, and `pending_switch`.  The set commands are idempotent: if
the record is already queued for the requested slot with counter `0` and
rollback flag `1`, they return without another flash write.  On success the
command prints `next=<slot>` and exits `0`; runtime or flash-commit errors
exit `1`; usage errors exit `2`.

The write path uses the stock `peripheral.exe` flash manager.  OpenEntune
stops `peripheral.exe` when starting wired CarPlay and does not respawn it in
that boot (respawning after termination hits stock init-reset paths), so run
boot-slot changes before connecting an iPhone for CarPlay, or reboot with the
iPhone disconnected.  `status` remains usable after a CarPlay session.

The utility returns only after the QSPI backup blocks are valid again and
their contents have changed, so it is safe to initiate a clean reboot after
the command returns.  On `/prog1` use `/proc/boot/shutdown` over SSH/UART;
on stock `/prog2` run the utility from the UART console:

```bash
/fs/sd0/p6/custom/entune-bootslot prog1
```

Wait at least ~45 seconds after a `/prog1` boot before shutting down so the
boot hook's stock startup delay and SSH/OpenEntuned launch are not
interrupted.  Do not edit QSPI NOR directly; let the stock flash manager
perform the update through the backup API.
