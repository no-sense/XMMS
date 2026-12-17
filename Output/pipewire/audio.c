/*  XMMS - PipeWire output plugin
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA 02111-1307, USA.
 */

/*
 * XMMS pushes audio (write_audio() from the decoder thread), PipeWire
 * pulls it (the process callback).  A ring buffer sits in between.
 *
 * Locking: everything runs under the pw_thread_loop lock.  The stream
 * callbacks, including process, are called from the loop thread with the
 * lock held (the stream is not created with PW_STREAM_FLAG_RT_PROCESS),
 * so the ring buffer counters need no further locking.
 */

#include "pipewire.h"
#include "libxmms/xconvert.h"

#include <errno.h>
#include <math.h>
#include <string.h>

#include <spa/param/audio/format-utils.h>
#include <spa/param/props.h>

/* How long write() waits for room before giving up on a dead stream */
#define WRITE_TIMEOUT_SEC   2
/* How long open waits for the stream to connect */
#define CONNECT_TIMEOUT_SEC 5
/* Drain at the end of a song: give up after the delay plus this */
#define DRAIN_EXTRA_USEC    (3 * G_USEC_PER_SEC)
/* Requested PipeWire latency (graph quantum) */
#define NODE_LATENCY_MS     40

static struct pw_thread_loop* loop;
static struct pw_stream*      stream;
static enum pw_stream_state   stream_state = PW_STREAM_STATE_UNCONNECTED;

/*
 * The format XMMS opened the output with, and the format of the stream.
 * They differ when the active effect plugin changes the format.
 */
static AFormat input_fmt, stream_fmt;
static gint    input_rate, input_nch, stream_rate, stream_nch;
static gint    bps;                         /* bytes per second of the input format */
static gint    stream_bps;                  /* bytes per second of the stream */
static gint    frame_size;                  /* bytes per frame of the stream */

/* Ring buffer in the stream format; read/write are running byte counts */
static guchar*  ring;
static gsize    ring_size;
static guint64  ring_read, ring_write;

static guint64  written;                    /* input bytes since open/flush */
static gint     time_offset;                /* ms, set by flush() */
static gboolean paused;
static gboolean draining, drained;
static gint64   drain_deadline;

/* Volume in percent, -1 while unknown */
static gint volume_left = -1, volume_right = -1;
/*
 * Our volume has been set but PipeWire hasn't confirmed it yet.  The
 * session manager may restore a saved stream volume just after the
 * stream appears; until our value is confirmed it is applied again (a
 * few times), after that changes made elsewhere are followed.
 */
static gboolean volume_pending;
static gint     volume_retries;
#define VOLUME_RETRIES 5

static gboolean stream_ok(void)
{
    return stream != NULL &&
           stream_state != PW_STREAM_STATE_ERROR &&
           stream_state != PW_STREAM_STATE_UNCONNECTED;
}

static gboolean start_loop(void)
{
    static gboolean initialized;

    if (loop)
    {
        return TRUE;
    }

    if (!initialized)
    {
        pw_init(NULL, NULL);
        initialized = TRUE;
    }

    if ((loop = pw_thread_loop_new("xmms-pipewire", NULL)) == NULL)
    {
        g_warning("PipeWire: can't create the thread loop");
        return FALSE;
    }

    if (pw_thread_loop_start(loop) < 0)
    {
        g_warning("PipeWire: can't start the thread loop");
        pw_thread_loop_destroy(loop);
        loop = NULL;
        return FALSE;
    }

    return TRUE;
}

/* SPA sample format for an XMMS format; bytes per sample in *bytes */
static enum spa_audio_format spa_format(AFormat fmt, gint* bytes)
{
    *bytes = xmms_format_bytes(fmt);

    switch (fmt)
    {
    case FMT_U8:
        return SPA_AUDIO_FORMAT_U8;
    case FMT_S8:
        return SPA_AUDIO_FORMAT_S8;
    case FMT_U16_LE:
        return SPA_AUDIO_FORMAT_U16_LE;
    case FMT_U16_BE:
        return SPA_AUDIO_FORMAT_U16_BE;
    case FMT_U16_NE:
        return SPA_AUDIO_FORMAT_U16;
    case FMT_S16_LE:
        return SPA_AUDIO_FORMAT_S16_LE;
    case FMT_S16_BE:
        return SPA_AUDIO_FORMAT_S16_BE;
    case FMT_S16_NE:
        return SPA_AUDIO_FORMAT_S16;
    case FMT_S32_LE:
        return SPA_AUDIO_FORMAT_S32_LE;
    case FMT_S32_BE:
        return SPA_AUDIO_FORMAT_S32_BE;
    case FMT_S32_NE:
        return SPA_AUDIO_FORMAT_S32;
    }

    return SPA_AUDIO_FORMAT_UNKNOWN;
}

/*
 * Channel positions for nch channels.  XMMS has no layout information, so
 * use the default WAV (WAVEFORMATEXTENSIBLE) / FLAC layouts, the order the
 * input plugins deliver (same as the PulseAudio plugin).
 * More than 8 channels become aux channels.
 */
static void setup_positions(struct spa_audio_info_raw* info, int nch)
{
#define FL  SPA_AUDIO_CHANNEL_FL
#define FR  SPA_AUDIO_CHANNEL_FR
#define FC  SPA_AUDIO_CHANNEL_FC
#define LFE SPA_AUDIO_CHANNEL_LFE
#define RL  SPA_AUDIO_CHANNEL_RL
#define RR  SPA_AUDIO_CHANNEL_RR
#define RC  SPA_AUDIO_CHANNEL_RC
#define SL  SPA_AUDIO_CHANNEL_SL
#define SR  SPA_AUDIO_CHANNEL_SR
    static const uint32_t layout[9][8] =
    {
        {0                     },
        {SPA_AUDIO_CHANNEL_MONO},
        {FL, FR                },
        {FL, FR, FC            },
        {FL, FR, RL, RR        },
        {FL, FR, FC, RL, RR    },
        {FL, FR, FC, LFE, RL, RR},          /* 5.1 */
        {FL, FR, FC, LFE, RC, SL, SR},      /* 6.1 */
        {FL, FR, FC, LFE, RL, RR, SL, SR},  /* 7.1 */
    };
#undef FL
#undef FR
#undef FC
#undef LFE
#undef RL
#undef RR
#undef RC
#undef SL
#undef SR
    int i;

    for (i = 0; i < nch; i++)
    {
        info->position[i] = nch <= 8 ? layout[nch][i] : SPA_AUDIO_CHANNEL_AUX0 + (uint32_t) i;
    }
}

/* PipeWire channel volumes are linear; sliders use a cubic scale */
static float percent_to_volume(int percent)
{
    float v = percent / 100.0f;

    return v * v * v;
}

static int volume_to_percent(float v)
{
    return CLAMP((int) lrintf(cbrtf(MAX(v, 0.0f)) * 100.0f), 0, 100);
}

/* The channel volumes for volume_left/right */
static void fill_volumes(float* values)
{
    float l = percent_to_volume(volume_left), r = percent_to_volume(volume_right);
    int   i;

    for (i = 0; i < stream_nch; i++)
    {
        values[i] = stream_nch == 2 ? (i == 0 ? l : r) : MAX(l, r);
    }
}

/* Apply volume_left/right to the stream; stays pending until confirmed.  Lock held */
static void apply_volume(void)
{
    float values[SPA_AUDIO_MAX_CHANNELS];

    fill_volumes(values);
    volume_pending = TRUE;
    pw_stream_set_control(stream, SPA_PROP_channelVolumes, stream_nch, values, 0);
}

/* ---------------------------------------------------------------- */
/* Stream callbacks (loop thread, lock held)                          */

static void on_state_changed(void* data, enum pw_stream_state old,
                             enum pw_stream_state state, const char* error)
{
    (void) data;
    (void) old;

    stream_state = state;

    if (state == PW_STREAM_STATE_ERROR)
    {
        g_warning("PipeWire: stream error: %s", error ? error : "unknown");
    }

    if ((state == PW_STREAM_STATE_PAUSED || state == PW_STREAM_STATE_STREAMING) &&
        volume_pending && volume_left >= 0)
    {
        apply_volume();
    }

    pw_thread_loop_signal(loop, false);
}

static void on_control_info(void* data, uint32_t id, const struct pw_stream_control* control)
{
    (void) data;

    if (id != SPA_PROP_channelVolumes || control->n_values == 0)
    {
        return;
    }

    if (volume_pending && volume_left >= 0)
    {
        float    want[SPA_AUDIO_MAX_CHANNELS];
        gboolean same = control->n_values == (uint32_t) stream_nch;
        uint32_t i;

        fill_volumes(want);

        for (i = 0; same && i < control->n_values; i++)
        {
            same = fabsf(control->values[i] - want[i]) < 0.001f;
        }

        if (same)
        {
            volume_pending = FALSE;
        }
        else if (volume_retries-- > 0)
        {
            /* Not ours (yet): e.g. a restored stream volume */
            pw_stream_set_control(stream, SPA_PROP_channelVolumes, stream_nch, want, 0);
        }
        else
        {
            /* Something keeps setting it; follow it from now on */
            volume_pending = FALSE;
        }

        return;
    }

    /* Follow volume changes made elsewhere (pavucontrol, wpctl, ...) */
    volume_left  = volume_to_percent(control->values[0]);
    volume_right = control->n_values > 1 ?
                   volume_to_percent(control->values[1]) : volume_left;
}

static void on_process(void* data)
{
    struct pw_buffer* b;
    struct spa_data*  d;
    guint64           avail, n, max;
    gsize             pos, first;

    (void) data;

    if ((b = pw_stream_dequeue_buffer(stream)) == NULL)
    {
        return;
    }

    d   = &b->buffer->datas[0];
    max = d->data ? d->maxsize - d->maxsize % frame_size : 0;

    if (b->requested)
    {
        max = MIN(max, b->requested * frame_size);
    }

    /*
     * Whole frames from the ring buffer.  When it runs dry, a shorter (or
     * empty) buffer is queued; PipeWire plays silence for the rest.
     */
    avail = ring_write - ring_read;
    n     = MIN(avail, max);
    n    -= n % frame_size;

    if (n > 0)
    {
        pos   = ring_read % ring_size;
        first = MIN(n, ring_size - pos);
        memcpy(d->data, ring + pos, first);
        memcpy((guchar*) d->data + first, ring, n - first);
        ring_read += n;
    }

    d->chunk->offset = 0;
    d->chunk->stride = frame_size;
    d->chunk->size   = n;
    pw_stream_queue_buffer(stream, b);

    /* Room in the ring buffer for a waiting write() */
    pw_thread_loop_signal(loop, false);
}

static void on_drained(void* data)
{
    (void) data;

    drained = TRUE;
    pw_thread_loop_signal(loop, false);
}

static const struct pw_stream_events stream_events =
{
    PW_VERSION_STREAM_EVENTS,
    .state_changed = on_state_changed,
    .control_info  = on_control_info,
    .process       = on_process,
    .drained       = on_drained,
};

/* ---------------------------------------------------------------- */

static void destroy_stream(void)
{
    if (stream)
    {
        pw_stream_destroy(stream);
        stream = NULL;
    }

    stream_state = PW_STREAM_STATE_UNCONNECTED;
}

/*
 * Create and connect a stream in the given XMMS format, with an empty
 * ring buffer.  Lock held; any existing stream is destroyed first.
 */
static gboolean create_stream(AFormat fmt, int rate, int nch)
{
    struct spa_audio_info_raw info;
    struct pw_properties*     props;
    const struct spa_pod*     params[1];
    guint8                    pod_buffer[1024];
    struct spa_pod_builder    b = SPA_POD_BUILDER_INIT(pod_buffer, sizeof(pod_buffer));
    gint                      bytes, quantum, i;
    gsize                     size;

    destroy_stream();

    spa_zero(info);
    info.format   = spa_format(fmt, &bytes);
    info.rate     = rate;
    info.channels = nch;

    if (info.format == SPA_AUDIO_FORMAT_UNKNOWN || rate <= 0 ||
        nch < 1 || nch > (int) SPA_AUDIO_MAX_CHANNELS)
    {
        g_warning("PipeWire: unsupported format (format %d, %d Hz, %d channels)",
                  fmt, rate, nch);
        return FALSE;
    }

    setup_positions(&info, nch);

    quantum = MAX(rate * NODE_LATENCY_MS / 1000, 64);
    props   = pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio",
                                PW_KEY_MEDIA_CATEGORY, "Playback",
                                PW_KEY_MEDIA_ROLE, "Music",
                                PW_KEY_APP_NAME, "XMMS",
                                PW_KEY_APP_ICON_NAME, "xmms",
                                PW_KEY_NODE_NAME, "xmms",
                                NULL);
    pw_properties_setf(props, PW_KEY_NODE_LATENCY, "%d/%d", quantum, rate);

    if (pipewire_cfg.target && *pipewire_cfg.target)
    {
#ifdef PW_KEY_TARGET_OBJECT
        pw_properties_set(props, PW_KEY_TARGET_OBJECT, pipewire_cfg.target);
#else
        pw_properties_set(props, PW_KEY_NODE_TARGET, pipewire_cfg.target);
#endif
    }

    /* pw_stream_new_simple() takes ownership of props */
    stream = pw_stream_new_simple(pw_thread_loop_get_loop(loop), "XMMS", props,
                                  &stream_events, NULL);

    if (stream == NULL)
    {
        g_warning("PipeWire: can't create a stream");
        return FALSE;
    }

    stream_state = PW_STREAM_STATE_CONNECTING;
    params[0]    = spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &info);

    if (pw_stream_connect(stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
                          PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS,
                          params, 1) < 0)
    {
        g_warning("PipeWire: can't connect the stream");
        destroy_stream();
        return FALSE;
    }

    /* Wait until it is connected (or failed) */
    for (i = 0; i < CONNECT_TIMEOUT_SEC && stream_state == PW_STREAM_STATE_CONNECTING; i++)
    {
        pw_thread_loop_timed_wait(loop, 1);
    }

    if (stream_state != PW_STREAM_STATE_PAUSED &&
        stream_state != PW_STREAM_STATE_STREAMING)
    {
        g_warning("PipeWire: the stream didn't connect");
        destroy_stream();
        return FALSE;
    }

    stream_fmt  = fmt;
    stream_rate = rate;
    stream_nch  = nch;
    frame_size  = nch * bytes;
    stream_bps  = rate * frame_size;

    /* At least a few graph cycles, whole frames */
    size  = (gsize) ((gint64) stream_bps * pipewire_cfg.buffer_time / 1000);
    size  = MAX(size, (gsize) quantum * frame_size * 4);
    size -= size % frame_size;

    if (size != ring_size)
    {
        g_free(ring);
        ring      = g_malloc(size);
        ring_size = size;
    }

    ring_read = ring_write = 0;
    draining  = drained = FALSE;

    if (volume_left >= 0)
    {
        volume_retries = VOLUME_RETRIES;
        apply_volume();
    }

    if (paused)
    {
        pw_stream_set_active(stream, false);
    }

    return TRUE;
}

/*
 * The format the active effect plugin produces from the input format,
 * or the input format if no effect is active.
 */
static EffectPlugin* effect_format(AFormat* fmt, int* rate, int* nch)
{
    EffectPlugin* ep;

    *fmt  = input_fmt;
    *rate = input_rate;
    *nch  = input_nch;

    if (!effects_enabled() || (ep = get_current_effect_plugin()) == NULL || !ep->mod_samples)
    {
        return NULL;
    }

    if (ep->query_format)
    {
        ep->query_format(fmt, rate, nch);
    }

    return ep;
}

int pipewire_open(AFormat fmt, int rate, int nch)
{
    AFormat  efmt;
    int      erate, ench, bytes;
    gboolean ok;

    if (spa_format(fmt, &bytes) == SPA_AUDIO_FORMAT_UNKNOWN || rate <= 0 || nch < 1)
    {
        return 0;
    }

    if (!start_loop())
    {
        return 0;
    }

    input_fmt  = fmt;
    input_rate = rate;
    input_nch  = nch;
    /* The playback time is based on the data XMMS writes */
    bps        = rate * nch * bytes;

    effect_format(&efmt, &erate, &ench);

    pw_thread_loop_lock(loop);
    paused      = FALSE;
    ok          = create_stream(efmt, erate, ench);
    written     = 0;
    time_offset = 0;
    pw_thread_loop_unlock(loop);

    return ok ? 1 : 0;
}

void pipewire_close(void)
{
    if (!loop)
    {
        return;
    }

    pw_thread_loop_lock(loop);
    destroy_stream();
    g_free(ring);
    ring      = NULL;
    ring_size = 0;
    ring_read = ring_write = 0;
    pw_thread_loop_unlock(loop);
}

/*
 * XMMS has no cleanup call for output plugins and unloads them with
 * dlclose() when it quits.  Stop the PipeWire thread before the code it
 * runs is unmapped.
 */
static void __attribute__((destructor)) pipewire_unload(void)
{
    if (!loop)
    {
        return;
    }

    pipewire_close();
    pw_thread_loop_stop(loop);
    pw_thread_loop_destroy(loop);
    loop = NULL;
    pw_deinit();
}

void pipewire_write(void* ptr, int length)
{
    EffectPlugin* ep;
    AFormat       efmt;
    int           erate, ench;
    gint          total = length;
    const guchar* data;

    if (!loop || length <= 0)
    {
        return;
    }

    /*
     * Effect plugins are applied by the output plugin.  An effect that
     * changes the format needs a new stream.
     */
    ep = effect_format(&efmt, &erate, &ench);

    if (efmt != stream_fmt || erate != stream_rate || ench != stream_nch)
    {
        pw_thread_loop_lock(loop);

        if (volume_left >= 0)
        {
            volume_pending = TRUE;
        }

        if (!create_stream(efmt, erate, ench))
        {
            g_warning("PipeWire: failed to change to the effect plugin's format");
        }

        pw_thread_loop_unlock(loop);
    }

    if (ep)
    {
        length = ep->mod_samples(&ptr, length, input_fmt, input_rate, input_nch);
    }

    data = ptr;

    pw_thread_loop_lock(loop);

    while (length > 0 && stream_ok() && ring)
    {
        guint64 space = ring_size - (ring_write - ring_read);
        gsize   n, pos, first;

        if (space == 0)
        {
            /* XMMS checks buffer_free() first, so this is rare */
            if (pw_thread_loop_timed_wait(loop, WRITE_TIMEOUT_SEC) != 0 &&
                ring_size - (ring_write - ring_read) == 0)
            {
                g_warning("PipeWire: the stream doesn't take data; dropping audio");
                break;
            }

            continue;
        }

        n     = MIN((gsize) length, space);
        pos   = ring_write % ring_size;
        first = MIN(n, ring_size - pos);
        memcpy(ring + pos, data, first);
        memcpy(ring, data + first, n - first);
        ring_write += n;
        data       += n;
        length     -= n;
    }

    /* Count all bytes received, so the timing matches what XMMS wrote */
    written += total;
    draining = drained = FALSE;
    pw_thread_loop_unlock(loop);
}

void pipewire_flush(int time)
{
    if (!loop)
    {
        return;
    }

    pw_thread_loop_lock(loop);

    if (stream_ok())
    {
        pw_stream_flush(stream, false);
    }

    ring_read   = ring_write = 0;
    written     = 0;
    time_offset = time;
    draining    = drained = FALSE;
    pw_thread_loop_unlock(loop);
}

void pipewire_pause(short p)
{
    if (!loop)
    {
        return;
    }

    pw_thread_loop_lock(loop);

    if (stream_ok())
    {
        pw_stream_set_active(stream, !p);
    }

    paused = p;
    pw_thread_loop_unlock(loop);
}

int pipewire_free(void)
{
    guint64 n = 0;

    if (!loop)
    {
        return 0;
    }

    pw_thread_loop_lock(loop);

    if (stream_ok() && ring)
    {
        n = ring_size - (ring_write - ring_read);

        /*
         * XMMS asks in bytes of its own format; an effect plugin may
         * have changed the stream format.
         */
        if (stream_bps != bps && stream_bps > 0)
        {
            n = n * bps / stream_bps;
        }
    }

    pw_thread_loop_unlock(loop);

    return (int) MIN(n, (guint64) G_MAXINT);
}

/* Delay of the stream (graph and device) in ms.  Lock held */
static gint stream_delay_ms(void)
{
    struct pw_time t;
    gint64         ms = 0;

    if (!stream_ok() || pw_stream_get_time_n(stream, &t, sizeof(t)) < 0)
    {
        return 0;
    }

    if (t.rate.denom > 0)
    {
        ms += t.delay * 1000 * t.rate.num / t.rate.denom;
    }

    if (stream_bps > 0)
    {
        ms += (gint64) t.queued * 1000 / stream_bps;
    }

    if (stream_rate > 0)
    {
        ms += (gint64) t.buffered * 1000 / stream_rate;
    }

    return (gint) MAX(ms, 0);
}

int pipewire_playing(void)
{
    gboolean playing = FALSE;

    if (!loop)
    {
        return FALSE;
    }

    pw_thread_loop_lock(loop);

    if (!stream_ok() || written == 0)
    {
        playing = FALSE;
    }
    else if (ring_write != ring_read || paused)
    {
        /* Data left to play; while paused, don't let the input move on */
        playing = TRUE;
    }
    else if (!draining)
    {
        /* Everything is with PipeWire: wait until it has been played */
        pw_stream_flush(stream, true);
        draining       = TRUE;
        drained        = FALSE;
        drain_deadline = g_get_monotonic_time() +
                         (gint64) stream_delay_ms() * 1000 + DRAIN_EXTRA_USEC;
        playing        = TRUE;
    }
    else
    {
        /* A drain that never ends must not hang XMMS */
        playing = !drained && g_get_monotonic_time() < drain_deadline;
    }

    pw_thread_loop_unlock(loop);

    return playing;
}

static int written_ms(void)
{
    if (bps <= 0)
    {
        return time_offset;
    }

    return time_offset + (int) (written * 1000 / bps);
}

int pipewire_get_written_time(void)
{
    int t;

    if (!loop)
    {
        return 0;
    }

    pw_thread_loop_lock(loop);
    t = written_ms();
    pw_thread_loop_unlock(loop);
    return t;
}

int pipewire_get_output_time(void)
{
    int t;

    if (!loop)
    {
        return 0;
    }

    pw_thread_loop_lock(loop);
    t = written_ms();

    if (stream_ok() && stream_bps > 0 && !drained)
    {
        /* Minus what is still in the ring buffer and in PipeWire */
        t -= (int) ((ring_write - ring_read) * 1000 / stream_bps);
        t -= stream_delay_ms();
    }

    if (t < time_offset)
    {
        t = time_offset;
    }

    pw_thread_loop_unlock(loop);

    return t;
}

/* ---------------------------------------------------------------- */
/* Volume                                                             */

void pipewire_get_volume(int* l, int* r)
{
    if (volume_left < 0)
    {
        return;                 /* unknown, leave the caller's values alone */
    }

    *l = volume_left;
    *r = volume_right;
}

void pipewire_set_volume(int l, int r)
{
    volume_left  = CLAMP(l, 0, 100);
    volume_right = CLAMP(r, 0, 100);

    if (!loop)
    {
        volume_pending = TRUE;
        return;
    }

    pw_thread_loop_lock(loop);
    volume_pending = TRUE;
    volume_retries = VOLUME_RETRIES;

    if (stream_ok() &&
        (stream_state == PW_STREAM_STATE_PAUSED || stream_state == PW_STREAM_STATE_STREAMING))
    {
        apply_volume();
    }

    pw_thread_loop_unlock(loop);
}

/* ---------------------------------------------------------------- */
/* Sink list for the configuration dialog                            */

struct sink_list
{
    GList*   names, * descriptions;
    int      seq;
    gboolean done;
};

static void registry_global(void* data, uint32_t id, uint32_t permissions,
                            const char* type, uint32_t version, const struct spa_dict* props)
{
    struct sink_list* list = data;
    const char*       cls, * name, * desc;

    (void) id;
    (void) permissions;
    (void) version;

    if (props == NULL || strcmp(type, PW_TYPE_INTERFACE_Node) != 0)
    {
        return;
    }

    cls  = spa_dict_lookup(props, PW_KEY_MEDIA_CLASS);
    name = spa_dict_lookup(props, PW_KEY_NODE_NAME);
    desc = spa_dict_lookup(props, PW_KEY_NODE_DESCRIPTION);

    if (cls == NULL || strcmp(cls, "Audio/Sink") != 0 || name == NULL)
    {
        return;
    }

    list->names        = g_list_append(list->names, g_strdup(name));
    list->descriptions = g_list_append(list->descriptions, g_strdup(desc ? desc : name));
}

static const struct pw_registry_events registry_events =
{
    PW_VERSION_REGISTRY_EVENTS,
    .global = registry_global,
};

static void core_done(void* data, uint32_t id, int seq)
{
    struct sink_list* list = data;

    if (id == PW_ID_CORE && seq == list->seq)
    {
        list->done = TRUE;
        pw_thread_loop_signal(loop, false);
    }
}

static const struct pw_core_events core_events =
{
    PW_VERSION_CORE_EVENTS,
    .done = core_done,
};

/*
 * Return the node names of PipeWire's audio sinks (and their descriptions
 * in *descriptions).  Both lists and their strings must be freed.
 */
GList* pipewire_get_sinks(GList** descriptions)
{
    struct sink_list    list = {NULL, NULL, 0, FALSE};
    struct pw_context*  context;
    struct pw_core*     core;
    struct pw_registry* registry;
    struct spa_hook     registry_listener, core_listener;

    *descriptions = NULL;

    if (!start_loop())
    {
        return NULL;
    }

    pw_thread_loop_lock(loop);

    if ((context = pw_context_new(pw_thread_loop_get_loop(loop), NULL, 0)) == NULL)
    {
        pw_thread_loop_unlock(loop);
        return NULL;
    }

    if ((core = pw_context_connect(context, NULL, 0)) == NULL)
    {
        pw_context_destroy(context);
        pw_thread_loop_unlock(loop);
        return NULL;
    }

    registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0);
    spa_zero(registry_listener);
    pw_registry_add_listener(registry, &registry_listener, &registry_events, &list);
    spa_zero(core_listener);
    pw_core_add_listener(core, &core_listener, &core_events, &list);

    /* All globals have been announced when the sync comes back */
    list.seq = pw_core_sync(core, PW_ID_CORE, 0);

    while (!list.done)
    {
        if (pw_thread_loop_timed_wait(loop, 3) != 0 && !list.done)
        {
            break;
        }
    }

    spa_hook_remove(&core_listener);
    spa_hook_remove(&registry_listener);
    pw_proxy_destroy((struct pw_proxy*) registry);
    pw_core_disconnect(core);
    pw_context_destroy(context);
    pw_thread_loop_unlock(loop);

    *descriptions = list.descriptions;
    return list.names;
}
