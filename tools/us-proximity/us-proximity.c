/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * us-proximity: run the ADSP's ultrasound proximity engine.
 *
 * The engine (kernel driver q6afe-ultrasound, "Ultrasound ..." controls) runs
 * inside the TX codec DMA 4 port. It plays its tone through the earpiece
 * amplifier's second TDM port and listens on the top microphone; both ports
 * only run while a stream uses them. This holds those streams (MultiMedia4
 * playback of silence into TERT_TDM_RX_1, MultiMedia5 capture from
 * TX_CODEC_DMA_TX_4, data discarded) and sets the engine up in the order of
 * the stock audio HAL:
 *
 *   calibration, Enable, Mode 810, Debug Mode 1, Log Level 7,
 *   Custom Setting 1, Rx Port on, ramp down + Suspend, capture stream,
 *   playback stream, Suspend off
 *
 * and stops it in the reverse order. The engine's results go to the sensor
 * library on /dev/elliptic0; the codec side (microphone path, earpiece
 * input slot) belongs to audio-mixer-init.sh.
 *
 * init starts it when vendor.audio.primary.ultrasound becomes 1 (set by
 * libnotifyaudiohal for the sensor library) and it stops by itself when the
 * property is no longer 1: init stops services with SIGKILL, which would
 * leave the engine running. A run holds a lock on this binary until it has
 * stopped the engine, so the next run waits for it.
 *
 *   us-proximity [-D card] [seconds]
 */
#define LOG_TAG "us-proximity"

#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <log/log.h>
#include <sys/file.h>
#include <sys/system_properties.h>
#include <tinyalsa/asoundlib.h>

#define STATE_PROPERTY "vendor.audio.primary.ultrasound"
#define CAL_FILE "/vendor/etc/us_cal.conf"
#define CAL_SIZE 64
#define MODE_PROXIMITY 810

#define FE_PLAYBACK "MultiMedia4"
#define FE_CAPTURE "MultiMedia5"
#define ROUTE_PLAYBACK "TERT_TDM_RX_1 Audio Mixer MultiMedia4"
#define ROUTE_CAPTURE "MultiMedia5 Mixer TX_CODEC_DMA_TX_4"
/*
 * BRINGUP: TX codec DMA 4 alone delivers no data (the first read fails);
 * with TX codec DMA 3 (main microphone, the link that also carries the
 * WCD9375 and SoundWire DAIs) running too, it does. Cause not found yet.
 */
#define ROUTE_CAPTURE_TX3 "MultiMedia5 Mixer TX_CODEC_DMA_TX_3"

static volatile sig_atomic_t stop;
static void on_signal(int sig) { (void)sig; stop = 1; }

static int property_on(void)
{
    char value[PROP_VALUE_MAX] = "";

    __system_property_get(STATE_PROPERTY, value);
    return !strcmp(value, "1");
}

static void set_value(struct mixer *mixer, const char *name, int value)
{
    struct mixer_ctl *ctl = mixer_get_ctl_by_name(mixer, name);

    if (!ctl || mixer_ctl_set_value(ctl, 0, value))
        ALOGE("cannot set \"%s\" to %d", name, value);
}

static void set_enum(struct mixer *mixer, const char *name, const char *value)
{
    struct mixer_ctl *ctl = mixer_get_ctl_by_name(mixer, name);

    if (!ctl || mixer_ctl_set_enum_by_string(ctl, value))
        ALOGE("cannot set \"%s\" to %s", name, value);
}

/* Factory calibration: CAL_SIZE byte values, extracted at build time */
static void set_calibration(struct mixer *mixer)
{
    unsigned char cal[CAL_SIZE];
    struct mixer_ctl *ctl;
    FILE *f = fopen(CAL_FILE, "re");
    int n = 0;
    unsigned v;

    if (!f) {
        ALOGW("no %s, engine runs uncalibrated", CAL_FILE);
        return;
    }
    while (n < CAL_SIZE && fscanf(f, "%u", &v) == 1 && v <= 255)
        cal[n++] = v;
    fclose(f);
    if (n != CAL_SIZE) {
        ALOGE("%s: %d of %d values, engine runs uncalibrated", CAL_FILE, n, CAL_SIZE);
        return;
    }
    ctl = mixer_get_ctl_by_name(mixer, "Ultrasound Calibration Data");
    if (!ctl || mixer_ctl_set_array(ctl, cal, sizeof(cal)))
        ALOGE("cannot set the calibration");
}

/* PCM device of a front end, from /proc/asound/pcm ("00-04: MultiMedia4 ...") */
static int find_device(unsigned card, const char *name)
{
    char line[256];
    unsigned c, d;
    FILE *f = fopen("/proc/asound/pcm", "re");
    int ret = -1;

    if (!f)
        return -1;
    while (fgets(line, sizeof(line), f)) {
        char id[64];

        if (sscanf(line, "%u-%u: %63s", &c, &d, id) == 3 && c == card && !strcmp(id, name)) {
            ret = d;
            break;
        }
    }
    fclose(f);
    return ret;
}

static const struct pcm_config pcm_cfg = {
    .channels = 2,
    .rate = 48000,
    .format = PCM_FORMAT_S16_LE,
    .period_size = 1024,
    .period_count = 4,
};

static void *capture_loop(void *arg)
{
    struct pcm *pcm = arg;
    unsigned size = pcm_frames_to_bytes(pcm, pcm_get_buffer_size(pcm) / pcm_cfg.period_count);
    void *buf = malloc(size);
    unsigned errors = 0;

    while (buf && !stop) {
        if (pcm_read(pcm, buf, size)) {
            if (!(errors++ % 100))
                ALOGW("capture: %s (%u errors)", pcm_get_error(pcm), errors);
            usleep(20000);
        }
    }
    free(buf);
    return NULL;
}

static void *playback_loop(void *arg)
{
    struct pcm *pcm = arg;
    unsigned size = pcm_frames_to_bytes(pcm, pcm_get_buffer_size(pcm) / pcm_cfg.period_count);
    void *buf = calloc(1, size);
    unsigned errors = 0;

    while (buf && !stop) {
        if (pcm_write(pcm, buf, size)) {
            if (!(errors++ % 100))
                ALOGW("playback: %s (%u errors)", pcm_get_error(pcm), errors);
            usleep(20000);
        }
    }
    free(buf);
    return NULL;
}

static struct pcm *open_stream(unsigned card, const char *fe, unsigned flags)
{
    int dev = find_device(card, fe);
    struct pcm_config cfg = pcm_cfg;
    struct pcm *pcm;

    if (flags & PCM_IN)
        cfg.channels = 1;
    if (dev < 0) {
        ALOGE("no front end %s on card %u", fe, card);
        return NULL;
    }
    pcm = pcm_open(card, dev, flags, &cfg);
    if (!pcm || !pcm_is_ready(pcm)) {
        ALOGE("open %s: %s", fe, pcm ? pcm_get_error(pcm) : "no memory");
        if (pcm)
            pcm_close(pcm);
        return NULL;
    }
    if (pcm_prepare(pcm)) {
        ALOGE("prepare %s: %s", fe, pcm_get_error(pcm));
        pcm_close(pcm);
        return NULL;
    }
    return pcm;
}

static void ramp_down(struct mixer *mixer)
{
    set_enum(mixer, "Ultrasound RampDown", "On");
    usleep(10000);
}

int main(int argc, char **argv)
{
    unsigned card = 0;
    int seconds = -1, opt, ret = 0;
    struct mixer *mixer;
    struct pcm *tx = NULL, *rx = NULL;
    pthread_t tx_thread, rx_thread;
    int tx_running = 0, rx_running = 0;

    while ((opt = getopt(argc, argv, "D:")) != -1) {
        if (opt == 'D') {
            card = atoi(optarg);
        } else {
            fprintf(stderr, "usage: %s [-D card] [seconds]\n", argv[0]);
            return 2;
        }
    }
    if (optind < argc)
        seconds = atoi(argv[optind]);

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    /* Wait for an earlier run to stop the engine; kept until exit */
    int lock = open("/proc/self/exe", O_RDONLY | O_CLOEXEC);

    if (lock < 0 || flock(lock, LOCK_EX))
        ALOGW("cannot lock, not waiting for an earlier run");
    if (stop || (seconds < 0 && !property_on())) {
        ALOGI("sensor was deactivated before the engine was free");
        return 0;
    }

    mixer = mixer_open(card);
    if (!mixer) {
        ALOGE("cannot open the mixer of card %u", card);
        return 1;
    }

    set_value(mixer, ROUTE_CAPTURE, 1);
    set_value(mixer, ROUTE_CAPTURE_TX3, 1);
    set_value(mixer, ROUTE_PLAYBACK, 1);

    set_calibration(mixer);
    set_enum(mixer, "Ultrasound Enable", "On");
    set_value(mixer, "Ultrasound Mode", MODE_PROXIMITY);
    set_value(mixer, "Ultrasound Debug Mode", 1);
    set_value(mixer, "Ultrasound Log Level", 7);
    set_value(mixer, "Ultrasound Custom Setting 1", 1);
    set_enum(mixer, "Ultrasound Rx Port", "On");
    ramp_down(mixer);
    set_value(mixer, "Ultrasound Suspend", 1);

    tx = open_stream(card, FE_CAPTURE, PCM_IN);
    rx = open_stream(card, FE_PLAYBACK, PCM_OUT);
    if (!tx || !rx) {
        ret = 1;
        goto out;
    }
    tx_running = !pthread_create(&tx_thread, NULL, capture_loop, tx);
    rx_running = !pthread_create(&rx_thread, NULL, playback_loop, rx);
    if (!tx_running || !rx_running) {
        ALOGE("cannot start the stream threads");
        ret = 1;
        goto out;
    }

    set_value(mixer, "Ultrasound Suspend", 0);
    ALOGI("engine running");

    /* 200 ms steps: stop soon after the sensor is deactivated */
    for (int i = 0; !stop && (seconds < 0 ? property_on() : i < seconds * 5); i++)
        usleep(200000);
    if (stop)
        ret = 1;    /* killed: do not start over */

out:
    ramp_down(mixer);
    set_enum(mixer, "Ultrasound Rx Port", "Off");
    stop = 1;
    if (tx_running)
        pthread_join(tx_thread, NULL);
    if (tx)
        pcm_close(tx);
    set_enum(mixer, "Ultrasound Enable", "Off");
    set_value(mixer, "Ultrasound Mode", 0);
    set_value(mixer, "Ultrasound Debug Mode", 0);
    set_value(mixer, "Ultrasound Log Level", 0);
    set_value(mixer, "Ultrasound Custom Setting 1", 0);
    if (rx_running)
        pthread_join(rx_thread, NULL);
    if (rx)
        pcm_close(rx);
    set_value(mixer, "Ultrasound Suspend", 0);
    set_value(mixer, ROUTE_PLAYBACK, 0);
    set_value(mixer, ROUTE_CAPTURE_TX3, 0);
    set_value(mixer, ROUTE_CAPTURE, 0);
    mixer_close(mixer);
    ALOGI("engine stopped");

    /*
     * init ignores a start while this still runs: if the sensor was
     * activated again meanwhile, start over (the lock is closed on exec).
     */
    if (!ret && seconds < 0 && property_on()) {
        ALOGI("sensor activated again");
        execv("/proc/self/exe", argv);
        ALOGE("cannot start again");
    }
    return ret;
}
