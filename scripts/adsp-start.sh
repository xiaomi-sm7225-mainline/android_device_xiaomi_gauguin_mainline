#!/vendor/bin/sh
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

# Boot the ADSP once /vendor/firmware is available (see init.gauguin.rc).
for r in /sys/class/remoteproc/*; do
    if [ "$(cat "$r/name")" = adsp ] && [ "$(cat "$r/state")" = offline ]; then
        echo start > "$r/state"
    fi
done

# Wake-up sensors (pick-up, significant motion, ...) reach the HAL as QRTR
# packets from the ADSP: let them wake the system from s2idle. The ADSP holds
# back non-wakeup sensor data while the system sleeps. The device appears once
# the ADSP has booted; after an ADSP restart it comes back disabled.
W=/sys/devices/platform/soc@0/3000000.remoteproc/remoteproc/remoteproc0/3000000.remoteproc:glink-edge/3000000.remoteproc:glink-edge.IPCRTR.-1.-1/power/wakeup
i=0
while [ ! -e $W ] && [ $i -lt 60 ]; do sleep 0.5; i=$((i+1)); done
echo enabled > $W
