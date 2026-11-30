#!/vendor/bin/sh
# BRINGUP: early-boot kernel log on /metadata (mounted in the first stage,
# long before /data). Covers the first 60 s of each boot with a 0.5 s sync,
# capped at 1.5 MiB per boot, last two boots kept (early.0 = this boot).
# /metadata is small and needed by Android: never let this grow further.
D=/metadata/kmsg
MAX=$((1536 * 1024))
mkdir -p $D
[ -f $D/early.0 ] && mv -f $D/early.0 $D/early.1
dmesg -w > $D/early.0 2>&1 &
pid=$!
n=0
while [ $n -lt 120 ] && kill -0 $pid 2>/dev/null; do
    sleep 0.5
    sync
    [ "$(stat -c %s $D/early.0)" -gt $MAX ] && break
    n=$((n + 1))
done
kill $pid 2>/dev/null
sync
