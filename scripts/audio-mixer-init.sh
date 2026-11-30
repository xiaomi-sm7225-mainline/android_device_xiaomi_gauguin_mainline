#!/vendor/bin/sh
# Mixer state for card 0 (sm7225 q6 card, two CS35L41LV). The card appears
# once the ADSP is up, and is created again after an ADSP restart, which
# resets the mixer and unloads the amplifier firmware. Apply the setup at
# boot and again whenever the speaker route is found reset.
#
# Speaker: Cirrus speaker protection firmware (stock tuning, designed for
# 16.5 dB amplifier gain) with this phone's factory calibration; the music
# EQ delta is applied by the kernel. Without the firmware the speaker runs
# unprotected, so the gain is kept at 6.5 dB.
# Earpiece: muted until call audio is routed.

ROUTE="TERT_MI2S_RX Audio Mixer MultiMedia1"
P="SPK DSP1 Protection"

# cal_r as 4 big-endian bytes
be32() { echo "$(( ($1 >> 24) & 255 )) $(( ($1 >> 16) & 255 )) $(( ($1 >> 8) & 255 )) $(( $1 & 255 ))"; }

setup() {
    tinymix -D 0 "$ROUTE" 1
    tinymix -D 0 "RCV Digital PCM Volume" 0
    tinymix -D 0 "SPK Digital PCM Volume" 817
    tinymix -D 0 "SPK PCM Source" ASP
    tinymix -D 0 "SPK Analog PCM Volume" 6

    tinymix -D 0 "SPK DSP1 Preload Switch" 1
    i=0
    while ! tinymix -D 0 "$P cd CAL_R" >/dev/null 2>&1 && [ $i -lt 20 ]; do sleep 0.5; i=$((i+1)); done
    if ! tinymix -D 0 "$P cd CAL_R" >/dev/null 2>&1; then
        log -t audio-mixer-init "speaker protection firmware not loaded, staying unprotected at 6.5 dB"
        return
    fi

    SPK_CAL_R=
    [ -f /vendor/etc/cs35l41_cal.conf ] && . /vendor/etc/cs35l41_cal.conf
    # Same validity window and default as the stock HAL
    if [ -z "$SPK_CAL_R" ] || [ "$SPK_CAL_R" -lt 7693 ] || [ "$SPK_CAL_R" -gt 11888 ]; then
        log -t audio-mixer-init "invalid speaker cal_r '$SPK_CAL_R', using default 8393"
        SPK_CAL_R=8393
    fi
    tinymix -D 0 "$P cd CAL_R" $(be32 $SPK_CAL_R)
    tinymix -D 0 "$P cd CAL_STATUS" 0 0 0 1
    tinymix -D 0 "$P cd CAL_CHECKSUM" $(be32 $((SPK_CAL_R + 1)))
    tinymix -D 0 "$P 400a4 LE_FULL_US_BYPASS" 0 0 0 1
    tinymix -D 0 "SPK DSP RX2 Source" Zero
    tinymix -D 0 "SPK PCM Source" DSP
    tinymix -D 0 "SPK Analog PCM Volume" 16
    log -t audio-mixer-init "speaker protection enabled, cal_r $SPK_CAL_R"
}

route_on() { tinymix -D 0 "$ROUTE" 2>/dev/null | grep -q ": On"; }

while true; do
    if [ -e /dev/snd/controlC0 ] && tinymix -D 0 "$ROUTE" >/dev/null 2>&1 && ! route_on; then
        sleep 1
        log -t audio-mixer-init "sound card (re)appeared, applying mixer setup"
        setup >/dev/null 2>&1
    fi
    sleep 2
done
