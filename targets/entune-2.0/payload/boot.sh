#!/bin/sh

# Start Network and SSH
for f in /fs/sd0/p6/openentune/ssh/start_ssh.sh /map/ssh/start_ssh.sh ; do
	if test -f "$f" ;then
		sh "$f" &
		break
	fi
done

# Start the OpenEntune platform daemon (launches Android Auto / future apps)
for f in /fs/sd0/p6/openentune/openentuned /map/openentuned ; do
	if test -f "$f" ;then
		"$f" >> /map/openentuned.log 2>&1 &
		break
	fi
done
