#!/vendor/bin/sh
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

# Mixer state for card 0 (sm7225 q6 card, two CS35L41LV on one TDM link).
#
#   audio-mixer-init.sh            watcher: apply the setup at boot and again
#                                  whenever the card is created again (after
#                                  an ADSP restart, which resets the mixer and
#                                  unloads the amplifier firmware); if the
#                                  card does not come back after an ADSP
#                                  restart, rebuild the codec path (recover)
#   audio-mixer-init.sh speaker    play on the loudspeaker (earpiece muted)
#   audio-mixer-init.sh earpiece   play on the earpiece (speaker muted)
#   audio-mixer-init.sh mic        record from the main (bottom) microphone
#   audio-mixer-init.sh headset    record from the headset microphone
#   audio-mixer-init.sh ultrasound codec side of the ultrasound proximity
#                                  engine, on or off as
#                                  vendor.audio.primary.ultrasound
#   audio-mixer-init.sh setup      apply the whole setup once (debugging)
#
# Both amplifiers receive the same data; the selected device is published by
# the audio HAL in vendor.audio.primary.out_device. Wired headphones have
# their own path (MultiMedia2 -> RX codec DMA -> WCD9375 HPH), set up once.
# Both microphones share MultiMedia3 (TX codec DMA, decimator 0); the HAL
# publishes the selected one in vendor.audio.primary.in_device.
# Codec gains as the stock mixer paths (digital 0 dB, HPH 20), mics higher.
#
# Ultrasound proximity (us-proximity runs the engine and its streams): the
# engine listens on the top microphone (AMIC3 through ADC2, decimator 5, TX
# codec DMA 4) and plays its tone into the earpiece amplifier's second input
# (TDM slot 2). ADC2 is also the headset microphone's ADC: with a headset
# microphone selected the engine gets no microphone, as stock suspends it.
#
# Both amplifiers run the Cirrus speaker protection firmware with the stock
# tuning, the delta of their use case (applied by the kernel) and this
# phone's factory calibration. Loudspeaker: 16.5 dB amplifier gain as the
# tuning; earpiece: 0.5 dB as the stock handset path. Without the firmware
# the loudspeaker runs unprotected at 6.5 dB and the earpiece stays muted.

ROUTE="TERT_TDM_RX_0 Audio Mixer MultiMedia1"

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

# Amp digital volume (0.125 dB steps, 817 = 0 dB) for the active output.
# During a call it carries the call volume: the DSP has no volume calibration
# registered and rejects VSS volume steps. The HAL publishes the volume as
# 0-100 (index / max index); map it linearly in dB down to -30 dB.
out_volume() {
    v=817
    case "$(getprop vendor.audio.primary.call)" in
    earpiece|speaker|headset)
        pct=$(getprop vendor.audio.primary.call_volume)
        case "$pct" in
        ''|*[!0-9]*) ;;
        *)
            [ "$pct" -gt 100 ] && pct=100
            v=$((817 - (100 - pct) * 12 / 5))
            ;;
        esac
        ;;
    esac
    echo $v
}

# Headset path (RX macro digital gain, 1 dB steps, 84 = 0 dB): the call
# volume on the same curve during a headset call, 0 dB otherwise.
hph_volume() {
    v=84
    if [ "$(getprop vendor.audio.primary.call)" = headset ]; then
        pct=$(getprop vendor.audio.primary.call_volume)
        case "$pct" in
        ''|*[!0-9]*) ;;
        *)
            [ "$pct" -gt 100 ] && pct=100
            v=$((84 - (100 - pct) * 3 / 10))
            ;;
        esac
    fi
    tinymix -D 0 "RX_RX0 Digital Volume" $v
    tinymix -D 0 "RX_RX1 Digital Volume" $v
}

select_output() {
    v=$(out_volume)
    if [ "$1" = earpiece ] && [ "$(getprop vendor.audio.init.rcv_protected)" = 1 ]; then
        tinymix -D 0 "SPK Digital PCM Volume" 0
        tinymix -D 0 "RCV Digital PCM Volume" $v
    else
        tinymix -D 0 "RCV Digital PCM Volume" 0
        tinymix -D 0 "SPK Digital PCM Volume" $v
    fi
}

# Ultrasound microphone: $1 = on (top microphone, stock gains) or off
ultrasound_mic() {
    if [ "$1" = on ]; then
        tinymix -D 0 "ADC2 MUX" INP3
        tinymix -D 0 "ADC2 Volume" 6
        tinymix -D 0 "ADC2_MIXER Switch" 1
        tinymix -D 0 "ADC2 Switch" 1
        tinymix -D 0 "TX SMIC MUX5" ADC2
        tinymix -D 0 "TX DEC5 MUX" SWR_MIC
        tinymix -D 0 "TX_DEC5 Volume" 84
        tinymix -D 0 "TX_AIF2_CAP Mixer DEC5" 1
    else
        tinymix -D 0 "TX_AIF2_CAP Mixer DEC5" 0
        tinymix -D 0 "TX SMIC MUX5" ZERO
    fi
}

# Earpiece amplifier input for the ultrasound tone (only with its firmware)
ultrasound_output() {
    if [ "$(getprop vendor.audio.primary.ultrasound)" = 1 ] &&
       [ "$(getprop vendor.audio.init.rcv_protected)" = 1 ]; then
        tinymix -D 0 "RCV DSP RX2 Source" ASPRX2
    else
        tinymix -D 0 "RCV DSP RX2 Source" Zero
    fi
}

# $1 = mic (AMIC1, bottom) or headset (AMIC2); ADC2 carries the headset
# microphone or, without it, the ultrasound microphone
select_input() {
    if [ "$1" = headset ]; then
        ultrasound_mic off
        tinymix -D 0 "ADC1 Switch" 0
        tinymix -D 0 "ADC1_MIXER Switch" 0
        tinymix -D 0 "ADC2 MUX" INP2
        tinymix -D 0 "ADC2 Volume" 14
        tinymix -D 0 "TX SMIC MUX0" ADC2
        tinymix -D 0 "ADC2_MIXER Switch" 1
        tinymix -D 0 "ADC2 Switch" 1
    else
        tinymix -D 0 "TX SMIC MUX0" ADC0
        tinymix -D 0 "ADC1_MIXER Switch" 1
        tinymix -D 0 "ADC1 Switch" 1
        if [ "$(getprop vendor.audio.primary.ultrasound)" = 1 ]; then
            ultrasound_mic on
        else
            ultrasound_mic off
            tinymix -D 0 "ADC2 Switch" 0
            tinymix -D 0 "ADC2_MIXER Switch" 0
            tinymix -D 0 "ADC2 MUX" INP2
            tinymix -D 0 "ADC2 Volume" 14
        fi
    fi
}

codec_setup() {
    # Headphones (class-H, as the stock default)
    tinymix -D 0 "RX_CODEC_DMA_RX_0 Audio Mixer MultiMedia2" 1
    tinymix -D 0 "RX_MACRO RX0 MUX" AIF1_PB
    tinymix -D 0 "RX_MACRO RX1 MUX" AIF1_PB
    tinymix -D 0 "RX INT0_1 MIX1 INP0" RX0
    tinymix -D 0 "RX INT1_1 MIX1 INP0" RX1
    tinymix -D 0 "RX INT0 DEM MUX" CLSH_DSM_OUT
    tinymix -D 0 "RX INT1 DEM MUX" CLSH_DSM_OUT
    tinymix -D 0 "RX_RX0 Digital Volume" 84
    tinymix -D 0 "RX_RX1 Digital Volume" 84
    tinymix -D 0 "HPHL Volume" 20
    tinymix -D 0 "HPHR Volume" 20
    tinymix -D 0 "RX HPH Mode" CLS_H_NORMAL
    tinymix -D 0 "HPHL_RDAC Switch" 1
    tinymix -D 0 "HPHR_RDAC Switch" 1
    tinymix -D 0 "HPHL Switch" 1
    tinymix -D 0 "HPHR Switch" 1
    # Microphones
    tinymix -D 0 "MultiMedia3 Mixer TX_CODEC_DMA_TX_3" 1
    tinymix -D 0 "TX_AIF1_CAP Mixer DEC0" 1
    tinymix -D 0 "TX DEC0 MUX" SWR_MIC
    tinymix -D 0 "TX_DEC0 Volume" 84
    # Analog mic gain ~1.25 dB/step: 6 (stock, which adds gain in the ADSP
    # calibration) was quiet for speech; 14 is clear and leaves headroom.
    tinymix -D 0 "ADC1 Volume" 14
    select_input "$(getprop vendor.audio.primary.in_device)"
}

setup() {
    codec_setup
    tinymix -D 0 "$ROUTE" 1
    tinymix -D 0 "RCV Digital PCM Volume" 0
    tinymix -D 0 "SPK Digital PCM Volume" 817
    tinymix -D 0 "SPK PCM Source" ASP
    tinymix -D 0 "SPK Analog PCM Volume" 6
    tinymix -D 0 "RCV Analog PCM Volume" 0
    setprop vendor.audio.init.rcv_protected 0

    SPK_CAL_R= RCV_CAL_R=
    [ -f /vendor/etc/cs35l41_cal.conf ] && . /vendor/etc/cs35l41_cal.conf
    if protect SPK "$SPK_CAL_R"; then
        tinymix -D 0 "SPK Analog PCM Volume" 16
    else
        log -t audio-mixer-init "SPK: protection firmware not loaded, unprotected at 6.5 dB"
    fi
    if protect RCV "$RCV_CAL_R"; then
        setprop vendor.audio.init.rcv_protected 1
    else
        log -t audio-mixer-init "RCV: protection firmware not loaded, earpiece stays muted"
    fi
    ultrasound_output
    select_output "$(getprop vendor.audio.primary.out_device)"
}

# Route and volume changes run as separate oneshot services; serialize the
# mixer changes by locking the script itself, so that one run never switches
# the amps from a stale output device read before another one finished.
# mksh opens fd 9 close-on-exec, hence the redirect for flock. The watchdog
# loop below runs forever and must only hold the lock around a setup.
lock() { exec 9< "$0" && flock 9 9<&9; }
unlock() { exec 9<&-; }

# init ignores a start of a oneshot service that is still running, so a
# property change during a run would be lost (seen: the last of quick call
# volume presses). Apply until the properties stay the same over a run.
state() {
    echo "$(getprop vendor.audio.primary.out_device) $(getprop vendor.audio.primary.in_device)" \
         "$(getprop vendor.audio.primary.call) $(getprop vendor.audio.primary.call_volume)" \
         "$(getprop vendor.audio.primary.ultrasound)"
}
# $1 = what to do with the current properties, $2 = fallback device
apply_settled() {
    local i=0 s d
    while [ $i -lt 10 ]; do
        s=$(state)
        case "$1" in
        output)
            d=$(getprop vendor.audio.primary.out_device)
            case "$d" in speaker|earpiece) ;; *) d=$2 ;; esac
            select_output "$d"
            ;;
        volume)
            select_output "$(getprop vendor.audio.primary.out_device)" && hph_volume
            ;;
        input)
            d=$(getprop vendor.audio.primary.in_device)
            case "$d" in mic|headset) ;; *) d=$2 ;; esac
            select_input "$d"
            ;;
        ultrasound)
            ultrasound_output
            select_input "$(getprop vendor.audio.primary.in_device)"
            ;;
        esac
        [ "$(state)" = "$s" ] && return 0
        i=$((i+1))
    done
}

case "$1" in
setup)
    lock
    setup
    exit 0
    ;;
speaker|earpiece)
    lock
    tinymix -D 0 "$ROUTE" >/dev/null 2>&1 && apply_settled output "$1"
    exit 0
    ;;
volume)
    lock
    tinymix -D 0 "$ROUTE" >/dev/null 2>&1 && apply_settled volume
    exit 0
    ;;
mic|headset)
    lock
    tinymix -D 0 "$ROUTE" >/dev/null 2>&1 && apply_settled input "$1"
    exit 0
    ;;
ultrasound)
    lock
    tinymix -D 0 "$ROUTE" >/dev/null 2>&1 && apply_settled ultrasound
    exit 0
    ;;
esac

route_on() { tinymix -D 0 "$ROUTE" 2>/dev/null | grep -q ": On"; }

# After an ADSP restart the LPASS macros and the LPI pin controller keep the
# DSP clocks of before the restart, so the SoundWire controllers and the
# WCD9375 cannot come back and the card stays missing. Rebuild that path once
# the ADSP is running again: unbind the VA macro (the RX/TX macros and the
# SoundWire controllers follow through device links), the WCD9375 (powered
# off, reset on probe) and the LPI pin controller, probe them again (the pin
# controller first) and rebind the card. Only with the macros idle: tearing down an
# active LPASS path has reset the SoC.
P=/sys/bus/platform
bound() { [ -e $P/devices/$1/driver ]; }
rpm_idle() { [ "$(cat $P/devices/$1/power/runtime_status 2>/dev/null)" != active ]; }
recover() {
    local i=0
    while ! { rpm_idle 3370000.codec && rpm_idle 3200000.codec && rpm_idle 3220000.codec; } && [ $i -lt 20 ]; do
        sleep 0.5; i=$((i+1))
    done
    log -t audio-mixer-init "card missing after ADSP restart, rebuilding the codec path"
    bound 3370000.codec && echo 3370000.codec > $P/drivers/va_macro/unbind
    bound audio-codec && echo audio-codec > $P/drivers/wcd937x_codec/unbind
    bound 33c0000.pinctrl && echo 33c0000.pinctrl > $P/drivers/qcom-sm6350-lpass-lpi-pinctrl/unbind
    for d in 33c0000.pinctrl 3370000.codec 3200000.codec 3220000.codec; do echo $d > $P/drivers_probe; done
    i=0
    while ! { bound 3210000.soundwire && bound 3230000.soundwire; } && [ $i -lt 20 ]; do
        sleep 0.5; i=$((i+1))
    done
    echo audio-codec > $P/drivers/wcd937x_codec/bind
    sleep 2
    bound sound && echo sound > $P/drivers/snd-sm8250/unbind
    echo sound > $P/drivers/snd-sm8250/bind
    sleep 2
    if [ -e /dev/snd/controlC0 ]; then
        log -t audio-mixer-init "codec path rebuilt, card is back"
    else
        log -t audio-mixer-init "codec path rebuild failed"
    fi
}

ADSP=/sys/class/remoteproc/remoteproc0
seen_card=0 missing=0 attempts=0

while true; do
    if [ -e /dev/snd/controlC0 ]; then
        seen_card=1 missing=0 attempts=0
    elif [ $seen_card = 1 ] && [ "$(cat $ADSP/state 2>/dev/null)" = running ]; then
        # card gone with the ADSP up again: give the normal path 5 s
        missing=$((missing + 1))
        if [ $missing -ge 3 ] && [ $attempts -lt 3 ]; then
            attempts=$((attempts + 1))
            recover
            missing=0
        fi
    fi
    if [ -e /dev/snd/controlC0 ] && tinymix -D 0 "$ROUTE" >/dev/null 2>&1 && ! route_on; then
        sleep 1
        log -t audio-mixer-init "sound card (re)appeared, applying mixer setup"
        lock
        setup >/dev/null 2>&1
        unlock
    fi
    sleep 2
done
