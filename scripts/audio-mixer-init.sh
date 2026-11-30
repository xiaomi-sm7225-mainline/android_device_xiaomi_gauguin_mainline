#!/vendor/bin/sh
# Mixer state for card 0 (sm7225 q6 card, two CS35L41LV on one I2S link).
#
#   audio-mixer-init.sh            watcher: apply the setup at boot and again
#                                  whenever the card is created again (after
#                                  an ADSP restart, which resets the mixer and
#                                  unloads the amplifier firmware)
#   audio-mixer-init.sh speaker    play on the loudspeaker (earpiece muted)
#   audio-mixer-init.sh earpiece   play on the earpiece (speaker muted)
#   audio-mixer-init.sh setup      apply the whole setup once (debugging)
#
# Both amplifiers receive the same data; the selected device is published by
# the audio HAL in vendor.audio.primary.out_device.
#
# Both amplifiers run the Cirrus speaker protection firmware with the stock
# tuning, the delta of their use case (applied by the kernel) and this
# phone's factory calibration. Loudspeaker: 16.5 dB amplifier gain as the
# tuning; earpiece: 0.5 dB as the stock handset path. Without the firmware
# the loudspeaker runs unprotected at 6.5 dB and the earpiece stays muted.

ROUTE="TERT_MI2S_RX Audio Mixer MultiMedia1"

# value as 4 big-endian bytes
be32() { echo "$(( ($1 >> 24) & 255 )) $(( ($1 >> 16) & 255 )) $(( ($1 >> 8) & 255 )) $(( $1 & 255 ))"; }

# $1 = control prefix (SPK/RCV), $2 = cal_r; returns 1 if the firmware is missing
protect() {
    local A=$1 P="$1 DSP1 Protection" cal=$2 i=0
    tinymix -D 0 "$A DSP1 Preload Switch" 1
    while ! tinymix -D 0 "$P cd CAL_R" >/dev/null 2>&1 && [ $i -lt 20 ]; do sleep 0.5; i=$((i+1)); done
    tinymix -D 0 "$P cd CAL_R" >/dev/null 2>&1 || return 1
    # Same validity window and default as the stock HAL
    if [ -z "$cal" ] || [ "$cal" -lt 7693 ] || [ "$cal" -gt 11888 ]; then
        log -t audio-mixer-init "$A: invalid cal_r '$cal', using default 8393"
        cal=8393
    fi
    tinymix -D 0 "$P cd CAL_R" $(be32 $cal)
    tinymix -D 0 "$P cd CAL_STATUS" 0 0 0 1
    tinymix -D 0 "$P cd CAL_CHECKSUM" $(be32 $((cal + 1)))
    tinymix -D 0 "$P 400a4 LE_FULL_US_BYPASS" 0 0 0 1
    tinymix -D 0 "$A DSP RX2 Source" Zero
    tinymix -D 0 "$A PCM Source" DSP
    log -t audio-mixer-init "$A: protection enabled, cal_r $cal"
    return 0
}

select_output() {
    if [ "$1" = earpiece ] && [ -f /dev/.audio-rcv-protected ]; then
        tinymix -D 0 "SPK Digital PCM Volume" 0
        tinymix -D 0 "RCV Digital PCM Volume" 817
    else
        tinymix -D 0 "RCV Digital PCM Volume" 0
        tinymix -D 0 "SPK Digital PCM Volume" 817
    fi
}

setup() {
    tinymix -D 0 "$ROUTE" 1
    tinymix -D 0 "RCV Digital PCM Volume" 0
    tinymix -D 0 "SPK Digital PCM Volume" 817
    tinymix -D 0 "SPK PCM Source" ASP
    tinymix -D 0 "SPK Analog PCM Volume" 6
    tinymix -D 0 "RCV Analog PCM Volume" 0
    rm -f /dev/.audio-rcv-protected

    SPK_CAL_R= RCV_CAL_R=
    [ -f /vendor/etc/cs35l41_cal.conf ] && . /vendor/etc/cs35l41_cal.conf
    if protect SPK "$SPK_CAL_R"; then
        tinymix -D 0 "SPK Analog PCM Volume" 16
    else
        log -t audio-mixer-init "SPK: protection firmware not loaded, unprotected at 6.5 dB"
    fi
    if protect RCV "$RCV_CAL_R"; then
        touch /dev/.audio-rcv-protected
    else
        log -t audio-mixer-init "RCV: protection firmware not loaded, earpiece stays muted"
    fi
    select_output "$(getprop vendor.audio.primary.out_device)"
}

case "$1" in
setup)
    setup
    exit 0
    ;;
speaker|earpiece)
    tinymix -D 0 "$ROUTE" >/dev/null 2>&1 && select_output "$1"
    exit 0
    ;;
esac

route_on() { tinymix -D 0 "$ROUTE" 2>/dev/null | grep -q ": On"; }

while true; do
    if [ -e /dev/snd/controlC0 ] && tinymix -D 0 "$ROUTE" >/dev/null 2>&1 && ! route_on; then
        sleep 1
        log -t audio-mixer-init "sound card (re)appeared, applying mixer setup"
        setup >/dev/null 2>&1
    fi
    sleep 2
done
