/*
 * voicehold: run the DSP voice path of a call.
 *
 * The q6voice front end carries no data: the DSP connects the modem and the
 * AFE ports itself, and the PCM position never moves. Opening both
 * directions starts the voice session; preparing them starts the AFE ports
 * behind it (the front end has no buffer, writes fail with EINVAL), and
 * closing them stops it. voicehold switches on the given mixer controls
 * (the routes to and from the voice front end), holds both streams until
 * it is killed or the time is up, then closes them and switches the
 * controls off again.
 *
 *   voicehold [-D card] [-d device] [-m control]... [seconds]
 *
 * Started by init for a call (vendor.audio.primary.call, published by the
 * audio HAL); also usable by hand.
 */
#define LOG_TAG "voicehold"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <log/log.h>
#include <tinyalsa/asoundlib.h>

#define MAX_CONTROLS 8

static volatile sig_atomic_t stop;
static void on_signal(int sig) { (void)sig; stop = 1; }

static void set_controls(unsigned card, char **names, int n, int value)
{
    struct mixer *mixer = mixer_open(card);

    if (!mixer) {
        ALOGE("cannot open the mixer of card %u", card);
        return;
    }
    for (int i = 0; i < n; i++) {
        struct mixer_ctl *ctl = mixer_get_ctl_by_name(mixer, names[i]);

        if (!ctl || mixer_ctl_set_value(ctl, 0, value))
            ALOGE("cannot set \"%s\" to %d", names[i], value);
    }
    mixer_close(mixer);
}

int main(int argc, char **argv)
{
    unsigned card = 0, device = 3;
    char *controls[MAX_CONTROLS];
    int ncontrols = 0, seconds = -1, opt, ret = 0;

    while ((opt = getopt(argc, argv, "D:d:m:")) != -1) {
        if (opt == 'D') {
            card = atoi(optarg);
        } else if (opt == 'd') {
            device = atoi(optarg);
        } else if (opt == 'm' && ncontrols < MAX_CONTROLS) {
            controls[ncontrols++] = optarg;
        } else {
            fprintf(stderr, "usage: %s [-D card] [-d device] [-m control]... [seconds]\n",
                    argv[0]);
            return 2;
        }
    }
    if (optind < argc)
        seconds = atoi(argv[optind]);

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    struct pcm_config cfg = {
        .channels = 1,
        .rate = 8000,
        .format = PCM_FORMAT_S16_LE,
        .period_size = 1024,
        .period_count = 2,
    };
    struct pcm *rx = NULL, *tx = NULL;

    set_controls(card, controls, ncontrols, 1);

    rx = pcm_open(card, device, PCM_OUT, &cfg);
    if (!rx || !pcm_is_ready(rx)) {
        ALOGE("open playback: %s", rx ? pcm_get_error(rx) : "no memory");
        ret = 1;
        goto out;
    }
    tx = pcm_open(card, device, PCM_IN, &cfg);
    if (!tx || !pcm_is_ready(tx)) {
        ALOGE("open capture: %s", tx ? pcm_get_error(tx) : "no memory");
        ret = 1;
        goto out;
    }
    if (pcm_prepare(rx))
        ALOGE("prepare playback: %s", pcm_get_error(rx));
    if (pcm_prepare(tx))
        ALOGE("prepare capture: %s", pcm_get_error(tx));

    ALOGI("voice path held on card %u device %u", card, device);
    fprintf(stderr, "voice path held on card %u device %u\n", card, device);
    for (int i = 0; !stop && (seconds < 0 || i < seconds); i++)
        sleep(1);

out:
    if (tx)
        pcm_close(tx);
    if (rx)
        pcm_close(rx);
    set_controls(card, controls, ncontrols, 0);
    ALOGI("voice path released");
    fprintf(stderr, "released\n");
    return ret;
}
