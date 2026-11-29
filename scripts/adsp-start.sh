#!/vendor/bin/sh
# Boot the ADSP once /vendor/firmware is available (see init.gauguin.rc).
for r in /sys/class/remoteproc/*; do
    if [ "$(cat "$r/name")" = adsp ] && [ "$(cat "$r/state")" = offline ]; then
        echo start > "$r/state"
    fi
done
