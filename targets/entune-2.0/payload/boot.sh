#!/bin/sh

# Start Network and SSH
for f in /fs/sd0/p6/custom/ssh/start_ssh.sh /map/ssh/start_ssh.sh ; do
	if test -f "$f" ;then
		sh "$f" &
		break
	fi
done

# Start Android Auto
for f in /fs/sd0/p6/custom/aa-app /map/aa-app ; do
	if test -f "$f" ;then
		"$f" &
		break
	fi
done
