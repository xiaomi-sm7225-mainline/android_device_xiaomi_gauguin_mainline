#!/vendor/bin/sh
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

# BRINGUP: persist the kernel log of every boot on /data (pstore does not
# survive resets on this device). kmsg.0 = this boot, kmsg.1 = previous, ...
# Synced every 2 s, so a hang loses at most the last ~2 s.
D=/data/vendor/kmsg
MAX=$((64 * 1024 * 1024))
mkdir -p $D
# Keep 10 boots: a crash night must survive a few test reboots.
for i in 8 7 6 5 4 3 2 1 0; do
    [ -f $D/kmsg.$i ] && mv -f $D/kmsg.$i $D/kmsg.$((i + 1))
done
dmesg -w > $D/kmsg.0 2>&1 &
pid=$!
while kill -0 $pid 2>/dev/null; do
    sleep 2
    sync
    if [ "$(stat -c %s $D/kmsg.0)" -gt $MAX ]; then
        kill $pid
        echo "kmsg-logger: size limit reached" >> $D/kmsg.0
        sync
    fi
done
