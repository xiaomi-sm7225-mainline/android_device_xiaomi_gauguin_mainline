#!/vendor/bin/sh
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

# BRINGUP: early-boot kernel log on /metadata (mounted in the first stage,
# long before /data). Covers the first 60 s of each boot, written synchronously,
# capped at 1.5 MiB per boot, last two boots kept (early.0 = this boot).
# /metadata is small and needed by Android: never let this grow further.
D=/metadata/kmsg
MAX=$((1536 * 1024))
mkdir -p $D
[ -f $D/early.0 ] && mv -f $D/early.0 $D/early.1
# One O_DSYNC write per record (kmsglog), so the last lines before a sudden
# reset are on disk; 60 s, MAX bytes.
exec /vendor/bin/kmsglog $D/early.0 60 $MAX
