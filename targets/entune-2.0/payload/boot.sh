#!/bin/sh

# Ensure the QNX random source is seeded before openentuned/cp-app use it.
if [ ! -e /dev/urandom ] && [ -x /fs/sd0/random ]; then
	i=0
	/fs/sd0/random -p -t
	while [ ! -e /dev/urandom ] && [ "$i" -lt 50 ]; do
		sleep 0.1
		i=$((i + 1))
	done
fi
if [ -e /dev/urandom ]; then
	i=0
	while [ "$i" -lt 50 ]; do
		if dd if=/dev/urandom of=/dev/null bs=1 count=1 2>/dev/null; then
			break
		fi
		sleep 0.1
		i=$((i + 1))
	done
fi

# Start Network and SSH
for f in /fs/sd0/p6/openentune/ssh/start_ssh.sh /map/ssh/start_ssh.sh ; do
	if test -f "$f" ;then
		sh "$f" &
		break
	fi
done

# Start the OpenEntune platform daemon (launches Android Auto / future apps).
# Logging defaults to stdout/stderr; set OPENENTUNE_LOG_FILE to write a file.
for f in /fs/sd0/p6/openentune/openentuned /map/openentuned ; do
	if test -f "$f" ;then
		"$f" &
		break
	fi
done
