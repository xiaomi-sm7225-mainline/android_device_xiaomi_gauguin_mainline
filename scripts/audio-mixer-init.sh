#!/vendor/bin/sh
# Initial mixer state for card 0 (sm7225 q6 card, two CS35L41). The card only
# appears once the ADSP is up, so wait for it.
#
# The amplifiers run without the Cirrus speaker-protection firmware: keep the
# speaker amp gain low (6 = 6.5 dB of 0.5..20.5 dB) until it is in place.
# Android's volume only scales the PCM data below this.
i=0
while [ ! -e /dev/snd/controlC0 ] && [ $i -lt 60 ]; do sleep 1; i=$((i+1)); done
[ -e /dev/snd/controlC0 ] || exit 1
sleep 1
tinymix -D 0 "TERT_MI2S_RX Audio Mixer MultiMedia1" 1
tinymix -D 0 "SPK Analog PCM Volume" 6
tinymix -D 0 "SPK Digital PCM Volume" 817
# Earpiece amp gets the same I2S data: mute it until call audio is routed.
tinymix -D 0 "RCV Digital PCM Volume" 0
