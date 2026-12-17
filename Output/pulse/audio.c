/*  XMMS - PulseAudio output plugin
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
 * The plugin uses the asynchronous PulseAudio API with a threaded
 * main loop.  XMMS calls the output functions from the decoder thread
 * (and the GUI thread for volume and configuration), so every call
 * into libpulse is made with the main loop lock held.  The callbacks
 * run in the main loop thread with the lock already held.
 *
 * One context is kept while the configured server stays the same; a
 * new stream is created for every song.  A changed server or sink takes
 * effect with the next stream.
 */

#include "pulse.h"
#include "libxmms/xconvert.h"

#include <string.h>

static pa_threaded_mainloop* mainloop;
static pa_context*           context;
static gchar*                context_server;    /* server of context; NULL = default */
static pa_stream*            stream;

/* Format conversion for sample formats PulseAudio doesn't have */
enum
{
    CONVERT_NONE,
    CONVERT_S8_TO_U8,           /* flip the sign bit of every byte */
    CONVERT_U16LE_TO_S16LE,     /* flip the sign bit of the high byte */
    CONVERT_U16BE_TO_S16BE
};
static int     convert;
static guchar* convert_buffer;
static gsize   convert_buffer_size;

static gint    bps;                     /* bytes per second of the input format */
static gint    frame_size;              /* bytes per frame of the stream */

/*
 * The format XMMS opened the output with, and the format of the
 * PulseAudio stream.  They differ when the active effect plugin
 * changes the format (see pulse_write()).
 */
static AFormat input_fmt, stream_fmt;
static gint    input_rate, input_nch, stream_rate, stream_nch;
static gint    stream_bps;              /* bytes per second of the stream */
/*
 * Largest frame we can create: setup_format() produces 8, 16 and 32 bit
 * samples, and PulseAudio allows at most PA_CHANNELS_MAX channels.
 */
#define MAX_FRAME_SIZE (PA_CHANNELS_MAX * 4)

/*
 * Rates above PA_RATE_MAX are resampled down to PA_RATE_MAX here (any
 * channel count); PulseAudio converts everything else itself.
 * pa_rate is the rate of the PulseAudio stream, stream_rate the rate of
 * the data we get.  conv_fmt is the format of the data after
 * convert_data().
 */
static gint                         pa_rate;
static AFormat                      conv_fmt;
static gboolean                     resample;
static gint                         resample_nch;
static struct xmms_convert_buffers* resample_bufs;

/* PulseAudio only accepts whole frames; a partial frame waits here */
static guchar   partial[MAX_FRAME_SIZE];
static gint     partial_len;
static guint64  written;                /* bytes written since open/flush */
static gint     time_offset;            /* ms, set by flush() */
static gboolean paused;
static gboolean started;                /* the server has started playing */
static gboolean underflow;              /* the server ran out of data */
static gboolean free_called;            /* buffer_free() called since last write */
static gboolean operation_success;

/* Volume in percent.  -1 while unknown */
static gint     volume_left = -1, volume_right = -1;
/* TRUE if the user changed the volume while no stream existed */
static gboolean volume_pending;

/* ---------------------------------------------------------------- */
/* Helpers, all called with the main loop lock held                  */

static gboolean context_ok(void)
{
    return context && PA_CONTEXT_IS_GOOD(pa_context_get_state(context));
}

static gboolean stream_ok(void)
{
    return stream && context_ok() &&
           PA_STREAM_IS_GOOD(pa_stream_get_state(stream));
}

static void success_cb(pa_stream* s, int success, void* data)
{
    (void) s;
    (void) data;
    operation_success = success;
    pa_threaded_mainloop_signal(mainloop, 0);
}

/* Wait for an operation to finish; returns its success */
static gboolean wait_operation(pa_operation* o)
{
    if (!o)
    {
        return FALSE;
    }

    operation_success = FALSE;

    while (pa_operation_get_state(o) == PA_OPERATION_RUNNING)
    {
        if (!context_ok())
        {
            pa_operation_cancel(o);
            break;
        }

        pa_threaded_mainloop_wait(mainloop);
    }

    pa_operation_unref(o);
    return operation_success;
}

static void report_error(const gchar* what)
{
    g_warning("PulseAudio: %s: %s", what,
              context ? pa_strerror(pa_context_errno(context)) : "no context");
}

/* ---------------------------------------------------------------- */
/* Context                                                            */

static void context_state_cb(pa_context* c, void* data)
{
    (void) c;
    (void) data;
    pa_threaded_mainloop_signal(mainloop, 0);
}

/* Round both ways so that setting a volume reads back the same value */
static gint volume_to_percent(pa_volume_t v)
{
    return (gint) (((guint64) v * 100 + PA_VOLUME_NORM / 2) / PA_VOLUME_NORM);
}

static pa_volume_t percent_to_volume(gint percent)
{
    return (pa_volume_t) (((guint64) CLAMP(percent, 0, 100) * PA_VOLUME_NORM + 50) / 100);
}

static void sink_input_info_cb(pa_context* c, const pa_sink_input_info* i, int eol, void* data)
{
    (void) c;
    (void) data;

    if (eol || !i || !stream || i->index != pa_stream_get_index(stream))
    {
        return;
    }

    if (i->volume.channels >= 2)
    {
        volume_left  = volume_to_percent(i->volume.values[0]);
        volume_right = volume_to_percent(i->volume.values[1]);
    }
    else
    {
        volume_left = volume_right = volume_to_percent(pa_cvolume_max(&i->volume));
    }
}

/* Keep the cached volume in sync with changes made elsewhere, e.g. pavucontrol */
static void subscribe_cb(pa_context* c, pa_subscription_event_type_t t, uint32_t idx, void* data)
{
    (void) data;
    pa_operation* o;

    if ((t & PA_SUBSCRIPTION_EVENT_FACILITY_MASK) != PA_SUBSCRIPTION_EVENT_SINK_INPUT ||
        (t & PA_SUBSCRIPTION_EVENT_TYPE_MASK) != PA_SUBSCRIPTION_EVENT_CHANGE ||
        !stream || idx != pa_stream_get_index(stream))
    {
        return;
    }

    if ((o = pa_context_get_sink_input_info(c, idx, sink_input_info_cb, NULL)) != NULL)
    {
        pa_operation_unref(o);
    }
}

/* NULL for NULL or "": the default server or sink */
static const gchar* nonempty_or_null(const gchar* name)
{
    return name && *name ? name : NULL;
}

static void disconnect_context(void)
{
    if (context)
    {
        pa_context_disconnect(context);
        pa_context_unref(context);
        context = NULL;
    }

    g_free(context_server);
    context_server = NULL;
}

/*
 * Connect to the configured server if not connected to it.  While a
 * stream is playing a working connection is kept even if the server was
 * changed: the change takes effect with the next stream.  Called with
 * the lock held.
 */
static gboolean connect_context(void)
{
    pa_proplist*  props;
    pa_operation* o;

    if (context && pa_context_get_state(context) == PA_CONTEXT_READY &&
        (stream || !g_strcmp0(context_server, nonempty_or_null(pulse_cfg.server))))
    {
        return TRUE;
    }

    /* A previous connection may have died (e.g. the server restarted) */
    disconnect_context();

    props = pa_proplist_new();
    pa_proplist_sets(props, PA_PROP_APPLICATION_NAME, "XMMS");
    pa_proplist_sets(props, PA_PROP_APPLICATION_ICON_NAME, "xmms");
    pa_proplist_sets(props, PA_PROP_APPLICATION_VERSION, VERSION);
    context = pa_context_new_with_proplist(pa_threaded_mainloop_get_api(mainloop),
                                           "XMMS", props);
    pa_proplist_free(props);

    if (!context)
    {
        g_warning("PulseAudio: Failed to create context");
        return FALSE;
    }

    pa_context_set_state_callback(context, context_state_cb, NULL);

    if (pa_context_connect(context, nonempty_or_null(pulse_cfg.server),
                           PA_CONTEXT_NOFLAGS, NULL) < 0)
    {
        report_error("Failed to connect to server");
        disconnect_context();
        return FALSE;
    }

    for (;;)
    {
        pa_context_state_t state = pa_context_get_state(context);

        if (state == PA_CONTEXT_READY)
        {
            break;
        }

        if (!PA_CONTEXT_IS_GOOD(state))
        {
            report_error("Failed to connect to server");
            disconnect_context();
            return FALSE;
        }

        pa_threaded_mainloop_wait(mainloop);
    }

    context_server = g_strdup(nonempty_or_null(pulse_cfg.server));
    pa_context_set_subscribe_callback(context, subscribe_cb, NULL);
    o              = pa_context_subscribe(context, PA_SUBSCRIPTION_MASK_SINK_INPUT, NULL, NULL);

    if (o)
    {
        pa_operation_unref(o);
    }

    return TRUE;
}

/* Start the main loop on first use.  Called without the lock */
static gboolean start_mainloop(void)
{
    if (mainloop)
    {
        return TRUE;
    }

    if ((mainloop = pa_threaded_mainloop_new()) == NULL)
    {
        g_warning("PulseAudio: Failed to create main loop");
        return FALSE;
    }

    if (pa_threaded_mainloop_start(mainloop) < 0)
    {
        g_warning("PulseAudio: Failed to start main loop");
        pa_threaded_mainloop_free(mainloop);
        mainloop = NULL;
        return FALSE;
    }

    return TRUE;
}

/* ---------------------------------------------------------------- */
/* Stream                                                             */

static void stream_state_cb(pa_stream* s, void* data)
{
    (void) s;
    (void) data;
    pa_threaded_mainloop_signal(mainloop, 0);
}

static void stream_request_cb(pa_stream* s, size_t nbytes, void* data)
{
    (void) s;
    (void) nbytes;
    (void) data;
    pa_threaded_mainloop_signal(mainloop, 0);
}

static void stream_started_cb(pa_stream* s, void* data)
{
    (void) s;
    (void) data;
    started = TRUE;
}

static void stream_underflow_cb(pa_stream* s, void* data)
{
    (void) s;
    (void) data;
    /*
     * The server has played everything we gave it.  At the end of
     * a song this is how pulse_playing() knows that the output has
     * drained.
     */
    underflow = TRUE;
    pa_threaded_mainloop_signal(mainloop, 0);
}

static void stream_latency_cb(pa_stream* s, void* data)
{
    (void) s;
    (void) data;
    pa_threaded_mainloop_signal(mainloop, 0);
}

static void destroy_stream(void)
{
    if (stream)
    {
        pa_stream_disconnect(stream);
        pa_stream_unref(stream);
        stream = NULL;
    }
}

static void fill_cvolume(pa_cvolume* cv, int channels, int l, int r)
{
    pa_volume_t vl = percent_to_volume(l);
    pa_volume_t vr = percent_to_volume(r);

    if (channels == 2)
    {
        pa_cvolume_init(cv);
        cv->channels  = 2;
        cv->values[0] = vl;
        cv->values[1] = vr;
    }
    else
    {
        pa_cvolume_set(cv, channels, MAX(vl, vr));
    }
}

/*
 * Channel map for nch channels.  XMMS has no channel layout information,
 * so use the default WAV (WAVEFORMATEXTENSIBLE) / FLAC layouts, which is
 * the order the input plugins deliver.  Without a map PulseAudio
 * only knows layouts for 1-6 channels and refuses 7.1.
 * PA_CHANNEL_MAP_WAVEEX is not used for 7 and 8 channels: without a
 * channel mask it maps them to FLC/FRC instead of the usual side
 * channels.  More than 8 channels get the remaining WAVEEX positions
 * and then aux channels.
 */
static void setup_channel_map(pa_channel_map* map, int nch)
{
#define FL  PA_CHANNEL_POSITION_FRONT_LEFT
#define FR  PA_CHANNEL_POSITION_FRONT_RIGHT
#define FC  PA_CHANNEL_POSITION_FRONT_CENTER
#define LFE PA_CHANNEL_POSITION_LFE
#define BL  PA_CHANNEL_POSITION_REAR_LEFT
#define BR  PA_CHANNEL_POSITION_REAR_RIGHT
#define BC  PA_CHANNEL_POSITION_REAR_CENTER
#define SL  PA_CHANNEL_POSITION_SIDE_LEFT
#define SR  PA_CHANNEL_POSITION_SIDE_RIGHT
    static const pa_channel_position_t layout[9][8] =
    {
        {0                       },
        {PA_CHANNEL_POSITION_MONO},
        {FL, FR                  },
        {FL, FR, FC              },
        {FL, FR, BL, BR          },
        {FL, FR, FC, BL, BR      },
        {FL, FR, FC, LFE, BL, BR },             /* 5.1 */
        {FL, FR, FC, LFE, BC, SL, SR},          /* 6.1 */
        {FL, FR, FC, LFE, BL, BR, SL, SR},      /* 7.1 */
    };
#undef FL
#undef FR
#undef FC
#undef LFE
#undef BL
#undef BR
#undef BC
#undef SL
#undef SR
    int i;

    if (nch >= 1 && nch <= 8)
    {
        pa_channel_map_init(map);
        map->channels = nch;

        for (i = 0; i < nch; i++)
        {
            map->map[i] = layout[nch][i];
        }
    }
    else
    {
        pa_channel_map_init_extend(map, nch, PA_CHANNEL_MAP_WAVEEX);
    }
}

/*
 * Set up the sample spec and conversion for an XMMS sample format.
 * Returns the number of bytes per sample, or 0 if unsupported.
 */
static int setup_format(AFormat fmt, int rate, int nch, pa_sample_spec* ss)
{
    int bytes_per_sample = 2;

    convert = CONVERT_NONE;

    switch (fmt)
    {
    case FMT_U8:
        ss->format       = PA_SAMPLE_U8;
        bytes_per_sample = 1;
        break;
    case FMT_S8:
        ss->format       = PA_SAMPLE_U8;
        bytes_per_sample = 1;
        convert          = CONVERT_S8_TO_U8;
        break;
    case FMT_S16_LE:
        ss->format = PA_SAMPLE_S16LE;
        break;
    case FMT_S16_BE:
        ss->format = PA_SAMPLE_S16BE;
        break;
    case FMT_S16_NE:
        ss->format = PA_SAMPLE_S16NE;
        break;
    case FMT_U16_LE:
        ss->format = PA_SAMPLE_S16LE;
        convert    = CONVERT_U16LE_TO_S16LE;
        break;
    case FMT_U16_BE:
        ss->format = PA_SAMPLE_S16BE;
        convert    = CONVERT_U16BE_TO_S16BE;
        break;
    case FMT_U16_NE:
#if G_BYTE_ORDER == G_BIG_ENDIAN
        ss->format = PA_SAMPLE_S16BE;
        convert    = CONVERT_U16BE_TO_S16BE;
#else
        ss->format = PA_SAMPLE_S16LE;
        convert    = CONVERT_U16LE_TO_S16LE;
#endif
        break;
    case FMT_S32_LE:
        ss->format       = PA_SAMPLE_S32LE;
        bytes_per_sample = 4;
        break;
    case FMT_S32_BE:
        ss->format       = PA_SAMPLE_S32BE;
        bytes_per_sample = 4;
        break;
    case FMT_S32_NE:
        ss->format       = PA_SAMPLE_S32NE;
        bytes_per_sample = 4;
        break;
    default:
        g_warning("PulseAudio: Unsupported sample format %d", fmt);
        return 0;
    }

    /* Higher rates are resampled down by pulse_write() */
    ss->rate     = rate > (int) PA_RATE_MAX ? PA_RATE_MAX : (uint32_t) rate;
    ss->channels = nch;

    if (!pa_sample_spec_valid(ss))
    {
        g_warning("PulseAudio: Invalid sample format (%d Hz, %d channels)", rate, nch);
        return 0;
    }

    return bytes_per_sample;
}

/*
 * Create and connect a stream in the given XMMS format.  Called with
 * the main loop lock held; any existing stream is destroyed first.
 */
/*
 * Create the stream and connect it to sink (NULL = the default sink).
 * On failure stream is NULL and the context's error is set.  Called with
 * the lock held.
 */
static gboolean open_stream(const pa_sample_spec* ss, const pa_channel_map* map,
                            const pa_buffer_attr* attr, const gchar* sink, const pa_cvolume* cv)
{
    pa_proplist* props;

    props  = pa_proplist_new();
    pa_proplist_sets(props, PA_PROP_MEDIA_ROLE, "music");
    stream = pa_stream_new_with_proplist(context, "Playback", ss, map, props);
    pa_proplist_free(props);

    if (!stream)
    {
        return FALSE;
    }

    pa_stream_set_state_callback(stream, stream_state_cb, NULL);
    pa_stream_set_write_callback(stream, stream_request_cb, NULL);
    pa_stream_set_started_callback(stream, stream_started_cb, NULL);
    pa_stream_set_underflow_callback(stream, stream_underflow_cb, NULL);
    pa_stream_set_latency_update_callback(stream, stream_latency_cb, NULL);

    if (pa_stream_connect_playback(stream, sink, attr,
                                   PA_STREAM_INTERPOLATE_TIMING |
                                   PA_STREAM_AUTO_TIMING_UPDATE |
                                   PA_STREAM_ADJUST_LATENCY,
                                   cv, NULL) < 0)
    {
        destroy_stream();
        return FALSE;
    }

    for (;;)
    {
        pa_stream_state_t state = pa_stream_get_state(stream);

        if (state == PA_STREAM_READY)
        {
            return TRUE;
        }

        if (!PA_STREAM_IS_GOOD(state))
        {
            destroy_stream();
            return FALSE;
        }

        pa_threaded_mainloop_wait(mainloop);
    }
}

static void server_info_cb(pa_context* c, const pa_server_info* i, void* data)
{
    (void) c;
    gchar** name = data;

    *name = g_strdup(i && i->default_sink_name ? i->default_sink_name : "");
    pa_threaded_mainloop_signal(mainloop, 0);
}

/* The server's default sink, or NULL.  Called with the lock held */
static gchar* server_default_sink(void)
{
    gchar*        name = NULL;
    pa_operation* o    = pa_context_get_server_info(context, server_info_cb, &name);

    if (!o)
    {
        return NULL;
    }

    while (!name && context_ok())
    {
        pa_threaded_mainloop_wait(mainloop);
    }

    /* 'name' is on the stack; make sure the callback can't run later */
    if (!name)
    {
        pa_operation_cancel(o);
    }

    pa_operation_unref(o);

    if (name && !*name)
    {
        g_free(name);
        name = NULL;
    }

    return name;
}

static gboolean create_stream(AFormat fmt, int rate, int nch)
{
    pa_sample_spec ss;
    pa_channel_map map;
    pa_buffer_attr attr;
    pa_cvolume     cv;
    const gchar*   sink;
    int            bytes_per_sample;

    destroy_stream();

    if ((bytes_per_sample = setup_format(fmt, rate, nch, &ss)) == 0)
    {
        return FALSE;
    }

    /* Can't happen with the formats above, but partial[] depends on it */
    if (nch * bytes_per_sample > (int) sizeof(partial))
    {
        g_warning("PulseAudio: Unsupported frame size (%d channels, %d bytes per sample)",
                  nch, bytes_per_sample);
        return FALSE;
    }

    if (!connect_context())
    {
        return FALSE;
    }

    setup_channel_map(&map, nch);

    attr.maxlength = (uint32_t) -1;
    attr.tlength   = pa_usec_to_bytes((pa_usec_t) pulse_cfg.buffer_time * PA_USEC_PER_MSEC, &ss);
    attr.prebuf    = (uint32_t) -1;
    attr.minreq    = (uint32_t) -1;
    attr.fragsize  = (uint32_t) -1;

    if (volume_pending)
    {
        fill_cvolume(&cv, nch, volume_left, volume_right);
    }

    sink = nonempty_or_null(pulse_cfg.sink);

    if (!open_stream(&ss, &map, &attr, sink, volume_pending ? &cv : NULL))
    {
        gchar* def = NULL;

        /*
         * "Default" sink: libpulse asks for the client's default sink
         * (default-sink in client.conf, or $PULSE_SINK) by name.  On a
         * server that doesn't have it the stream fails; use that server's
         * own default sink instead.
         */
        if (!sink && pa_context_errno(context) == PA_ERR_NOENTITY &&
            (def = server_default_sink()) != NULL)
        {
            g_message("PulseAudio: the client's default sink isn't on this server; "
                      "using the server's default sink %s", def);
            open_stream(&ss, &map, &attr, def, volume_pending ? &cv : NULL);
            g_free(def);
        }

        if (!stream)
        {
            report_error("Failed to connect stream");
            return FALSE;
        }
    }

    volume_pending = FALSE;
    /* Fetch the volume the server restored for this stream */
    {
        pa_operation* o = pa_context_get_sink_input_info(context,
                                                         pa_stream_get_index(stream),
                                                         sink_input_info_cb, NULL);

        if (o)
        {
            pa_operation_unref(o);
        }
    }

    stream_fmt  = fmt;
    stream_rate = rate;
    stream_nch  = nch;
    pa_rate     = ss.rate;
    stream_bps  = pa_rate * nch * bytes_per_sample;
    frame_size  = nch * bytes_per_sample;

    switch (ss.format)
    {
    case PA_SAMPLE_U8:
        conv_fmt = FMT_U8;
        break;
    case PA_SAMPLE_S16LE:
        conv_fmt = FMT_S16_LE;
        break;
    case PA_SAMPLE_S16BE:
        conv_fmt = FMT_S16_BE;
        break;
    case PA_SAMPLE_S32LE:
        conv_fmt = FMT_S32_LE;
        break;
    default:
        conv_fmt = FMT_S32_BE;
        break;
    }

    resample     = FALSE;
    resample_nch = nch;

    if (pa_rate != rate)
    {
        if (!resample_bufs)
        {
            resample_bufs = xmms_convert_buffers_new();
        }

        xmms_convert_buffers_free(resample_bufs);
        resample = TRUE;
        g_message("PulseAudio: resampling %d Hz to %d Hz", rate, pa_rate);
    }

    partial_len = 0;
    started     = FALSE;
    underflow   = FALSE;
    free_called = FALSE;

    return TRUE;
}

/*
 * The format the active effect plugin produces from the input
 * format, or the input format if no effect is active.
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

int pulse_open(AFormat fmt, int rate, int nch)
{
    pa_sample_spec ss;
    AFormat        efmt;
    int            erate, ench, bytes_per_sample;

    if ((bytes_per_sample = setup_format(fmt, rate, nch, &ss)) == 0)
    {
        return 0;
    }

    if (!start_mainloop())
    {
        return 0;
    }

    input_fmt  = fmt;
    input_rate = rate;
    input_nch  = nch;
    /* The playback time is based on the data XMMS writes */
    bps        = rate * nch * bytes_per_sample;

    effect_format(&efmt, &erate, &ench);

    pa_threaded_mainloop_lock(mainloop);

    if (!create_stream(efmt, erate, ench))
    {
        pa_threaded_mainloop_unlock(mainloop);
        return 0;
    }

    written     = 0;
    time_offset = 0;
    paused      = FALSE;

    pa_threaded_mainloop_unlock(mainloop);
    return 1;
}

void pulse_close(void)
{
    if (!mainloop)
    {
        return;
    }

    pa_threaded_mainloop_lock(mainloop);
    destroy_stream();
    pa_threaded_mainloop_unlock(mainloop);

    g_free(convert_buffer);
    convert_buffer      = NULL;
    convert_buffer_size = 0;
    xmms_convert_buffers_destroy(resample_bufs);
    resample_bufs       = NULL;
    resample            = FALSE;
}

/*
 * XMMS has no cleanup call for output plugins and unloads them with
 * dlclose() when it quits.  Stop the main loop thread before the code it
 * runs is unmapped.
 */
static void __attribute__((destructor)) pulse_unload(void)
{
    if (!mainloop)
    {
        return;
    }

    pulse_close();
    pa_threaded_mainloop_lock(mainloop);
    disconnect_context();
    pa_threaded_mainloop_unlock(mainloop);
    pa_threaded_mainloop_stop(mainloop);
    pa_threaded_mainloop_free(mainloop);
    mainloop = NULL;
}

static void* convert_data(void* ptr, int length)
{
    guchar* p;
    int     i;

    if (convert == CONVERT_NONE)
    {
        return ptr;
    }

    if (convert_buffer_size < (gsize) length)
    {
        convert_buffer      = g_realloc(convert_buffer, length);
        convert_buffer_size = length;
    }

    memcpy(convert_buffer, ptr, length);
    p = convert_buffer;

    switch (convert)
    {
    case CONVERT_S8_TO_U8:

        for (i = 0; i < length; i++)
        {
            p[i] ^= 0x80;
        }

        break;
    case CONVERT_U16LE_TO_S16LE:

        for (i = 1; i < length; i += 2)
        {
            p[i] ^= 0x80;
        }

        break;
    case CONVERT_U16BE_TO_S16BE:

        for (i = 0; i < length; i += 2)
        {
            p[i] ^= 0x80;
        }

        break;
    }

    return convert_buffer;
}

/* Write whole frames to the stream.  Called with the lock held */
static void write_frames(const guchar* data, gsize length)
{
    while (length > 0 && stream_ok())
    {
        size_t n = pa_stream_writable_size(stream);

        if (n == (size_t) -1)
        {
            break;
        }

        if (n == 0)
        {
            /* XMMS checks buffer_free() first, so this is rare */
            pa_threaded_mainloop_wait(mainloop);
            continue;
        }

        if (n > length)
        {
            n = length;
        }

        n -= n % frame_size;

        if (n == 0)
        {
            n = MIN(length, (gsize) frame_size);
        }

        if (pa_stream_write(stream, data, n, NULL, 0, PA_SEEK_RELATIVE) < 0)
        {
            report_error("Write failed");
            break;
        }

        data   += n;
        length -= n;
    }
}

/* Write whole frames, resampled first if needed.  Lock held */
static void emit_frames(guchar* data, gsize length)
{
    if (resample && length > 0)
    {
        void* p = data;
        int   n = xmms_convert_resample(resample_bufs, conv_fmt, resample_nch, &p,
                                        (int) length, stream_rate, pa_rate);

        write_frames(p, n > 0 ? (gsize) n : 0);
        return;
    }

    write_frames(data, length);
}

void pulse_write(void* ptr, int length)
{
    guchar*       data;
    gsize         whole;
    gint          total = length;
    EffectPlugin* ep;
    AFormat       efmt;
    int           erate, ench;

    if (!mainloop || length <= 0)
    {
        return;
    }

    /*
     * Effect plugins are applied by the output plugin.  The effect
     * may produce a different format than it is given; the stream
     * is then recreated in that format.
     */
    ep = effect_format(&efmt, &erate, &ench);

    if (efmt != stream_fmt || erate != stream_rate || ench != stream_nch)
    {
        pa_threaded_mainloop_lock(mainloop);
        /* Keep the current volume for the new stream */
        volume_pending = volume_left >= 0;

        if (!create_stream(efmt, erate, ench))
        {
            g_warning("PulseAudio: Failed to change to the effect plugin's format");
        }
        else if (paused)
        {
            wait_operation(pa_stream_cork(stream, 1, success_cb, NULL));
        }

        pa_threaded_mainloop_unlock(mainloop);
    }

    if (ep)
    {
        length = ep->mod_samples(&ptr, length, input_fmt, input_rate, input_nch);
    }

    if (length <= 0)
    {
        return;
    }

    data = convert_data(ptr, length);

    pa_threaded_mainloop_lock(mainloop);

    /* Complete a partial frame left over from the previous write */
    if (partial_len > 0)
    {
        gint n = MIN(frame_size - partial_len, length);

        memcpy(partial + partial_len, data, n);
        partial_len += n;
        data        += n;
        length      -= n;

        if (partial_len == frame_size)
        {
            emit_frames(partial, frame_size);
            partial_len = 0;
        }
    }

    whole = length - length % frame_size;
    emit_frames(data, whole);

    if (length > (gint) whole)
    {
        memcpy(partial, data + whole, length - whole);
        partial_len = length - whole;
    }

    /* Count all bytes received, so the timing matches what XMMS wrote */
    written    += total;
    underflow   = FALSE;
    free_called = FALSE;
    pa_threaded_mainloop_unlock(mainloop);
}

void pulse_flush(int time)
{
    if (!mainloop)
    {
        return;
    }

    pa_threaded_mainloop_lock(mainloop);

    if (stream_ok())
    {
        wait_operation(pa_stream_flush(stream, success_cb, NULL));
    }

    time_offset = time;
    written     = 0;
    partial_len = 0;

    if (resample_bufs)
    {
        xmms_convert_buffers_free(resample_bufs);
    }

    started   = FALSE;
    underflow = FALSE;
    pa_threaded_mainloop_unlock(mainloop);
}

void pulse_pause(short p)
{
    if (!mainloop)
    {
        return;
    }

    pa_threaded_mainloop_lock(mainloop);

    if (stream_ok())
    {
        wait_operation(pa_stream_cork(stream, p, success_cb, NULL));
    }

    paused = p;
    pa_threaded_mainloop_unlock(mainloop);
}

int pulse_free(void)
{
    size_t n = 0;

    if (!mainloop)
    {
        return 0;
    }

    pa_threaded_mainloop_lock(mainloop);

    if (stream_ok())
    {
        /*
         * Two calls without a write in between mean that the
         * input has nothing more to give right now, so start
         * playing even if the prebuffer isn't full yet.
         */
        if (free_called && !started && !paused)
        {
            pa_operation* o = pa_stream_trigger(stream, NULL, NULL);

            if (o)
            {
                pa_operation_unref(o);
            }
        }

        free_called = TRUE;

        n           = pa_stream_writable_size(stream);

        if (n == (size_t) -1)
        {
            n = 0;
        }
        else if (stream_bps != bps && stream_bps > 0)
        {
            /*
             * XMMS asks in bytes of its own format; an effect plugin
             * may have changed the stream format.
             */
            n = (size_t) ((guint64) n * bps / stream_bps);
        }
    }

    pa_threaded_mainloop_unlock(mainloop);

    return MIN(n, (size_t) G_MAXINT);
}

int pulse_playing(void)
{
    gboolean playing = FALSE;

    if (!mainloop)
    {
        return FALSE;
    }

    pa_threaded_mainloop_lock(mainloop);

    if (stream_ok() && written > 0)
    {
        if (paused)
        {
            /* Don't let the input move on to the next song */
            playing = !underflow;
        }
        else if (!started && !underflow)
        {
            /* Short songs may never fill the prebuffer */
            pa_operation* o = pa_stream_trigger(stream, NULL, NULL);

            if (o)
            {
                pa_operation_unref(o);
            }

            playing = TRUE;
        }
        else
        {
            playing = !underflow;
        }
    }

    pa_threaded_mainloop_unlock(mainloop);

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

int pulse_get_written_time(void)
{
    int t;

    if (!mainloop)
    {
        return 0;
    }

    pa_threaded_mainloop_lock(mainloop);
    t = written_ms();
    pa_threaded_mainloop_unlock(mainloop);
    return t;
}

int pulse_get_output_time(void)
{
    pa_usec_t latency;
    int       negative, t;

    if (!mainloop)
    {
        return 0;
    }

    pa_threaded_mainloop_lock(mainloop);
    t = written_ms();

    if (stream_ok() && !underflow)
    {
        if (pa_stream_get_latency(stream, &latency, &negative) >= 0)
        {
            if (!negative)
            {
                t -= (int) (latency / PA_USEC_PER_MSEC);
            }
        }
        else if (!started)
        {
            /* No timing information yet */
            t = time_offset;
        }
    }

    if (t < time_offset)
    {
        t = time_offset;
    }

    pa_threaded_mainloop_unlock(mainloop);

    return t;
}

/* ---------------------------------------------------------------- */
/* Volume                                                             */

void pulse_get_volume(int* l, int* r)
{
    if (volume_left < 0)
    {
        return;                 /* unknown, leave the caller's values alone */
    }

    *l = volume_left;
    *r = volume_right;
}

void pulse_set_volume(int l, int r)
{
    pa_cvolume cv;

    volume_left  = CLAMP(l, 0, 100);
    volume_right = CLAMP(r, 0, 100);

    if (!mainloop)
    {
        volume_pending = TRUE;
        return;
    }

    pa_threaded_mainloop_lock(mainloop);

    if (stream_ok())
    {
        pa_operation* o;

        fill_cvolume(&cv, pa_stream_get_sample_spec(stream)->channels,
                     volume_left, volume_right);
        o = pa_context_set_sink_input_volume(context, pa_stream_get_index(stream),
                                             &cv, NULL, NULL);

        if (o)
        {
            pa_operation_unref(o);
        }
    }
    else
    {
        /* Applied when the next stream is created */
        volume_pending = TRUE;
    }

    pa_threaded_mainloop_unlock(mainloop);
}

/* ---------------------------------------------------------------- */
/* Sink list for the configuration dialog                            */

struct sink_list
{
    GList*   names, * descriptions;
    gboolean done;
};

static void sink_info_cb(pa_context* c, const pa_sink_info* i, int eol, void* data)
{
    (void) c;
    struct sink_list* list = data;

    if (eol)
    {
        list->done = TRUE;
        pa_threaded_mainloop_signal(mainloop, 0);
        return;
    }

    if (!i)
    {
        return;
    }

    list->names        = g_list_append(list->names, g_strdup(i->name));
    list->descriptions = g_list_append(list->descriptions,
                                       g_strdup(i->description ? i->description : i->name));
}

/* How long the dialog waits for another server */
#define SINK_LIST_TIMEOUT (5 * PA_USEC_PER_SEC)

static void sink_list_timeout_cb(pa_mainloop_api* api, pa_time_event* e,
                                 const struct timeval* tv, void* data)
{
    (void) api;
    (void) e;
    (void) tv;
    *(gboolean*) data = TRUE;
    pa_threaded_mainloop_signal(mainloop, 0);
}

static gboolean temp_context_ok(pa_context* c)
{
    return PA_CONTEXT_IS_GOOD(pa_context_get_state(c));
}

/*
 * Return the names of the sinks of server (NULL or "" = the default
 * server) and their descriptions in *descriptions.  Both lists and their
 * strings must be freed.  The playback connection is used when it is to
 * that server; otherwise a temporary connection is made, so that the
 * dialog can list another server's sinks without affecting playback.
 * Gives up after SINK_LIST_TIMEOUT.  Called from the GUI thread.
 */
GList* pulse_get_sinks(const gchar* server, GList** descriptions)
{
    struct sink_list list      = {NULL, NULL, FALSE};
    gboolean         timed_out = FALSE;
    pa_context*      c         = NULL;
    pa_context*      temp      = NULL;
    pa_time_event*   timer     = NULL;
    pa_operation*    o;

    *descriptions = NULL;
    server        = nonempty_or_null(server);

    if (!start_mainloop())
    {
        return NULL;
    }

    pa_threaded_mainloop_lock(mainloop);

    if (context && pa_context_get_state(context) == PA_CONTEXT_READY &&
        !g_strcmp0(context_server, server))
    {
        c = context;
    }
    else if ((temp = pa_context_new(pa_threaded_mainloop_get_api(mainloop), "XMMS")) != NULL)
    {
        pa_context_set_state_callback(temp, context_state_cb, NULL);

        if (pa_context_connect(temp, server, PA_CONTEXT_NOFLAGS, NULL) >= 0)
        {
            c = temp;
        }
        else
        {
            g_warning("PulseAudio: Can't connect to %s: %s",
                      server ? server : "the default server",
                      pa_strerror(pa_context_errno(temp)));
        }
    }

    if (c)
    {
        timer = pa_context_rttime_new(c, pa_rtclock_now() + SINK_LIST_TIMEOUT,
                                      sink_list_timeout_cb, &timed_out);

        /* A temporary connection: wait until it is ready */
        while (c == temp && !timed_out && temp_context_ok(c) &&
               pa_context_get_state(c) != PA_CONTEXT_READY)
        {
            pa_threaded_mainloop_wait(mainloop);
        }

        if (!timed_out && pa_context_get_state(c) == PA_CONTEXT_READY &&
            (o = pa_context_get_sink_info_list(c, sink_info_cb, &list)) != NULL)
        {
            while (!list.done && !timed_out && temp_context_ok(c))
            {
                pa_threaded_mainloop_wait(mainloop);
            }

            /* 'list' is on the stack; make sure the callback can't run later */
            if (!list.done)
            {
                pa_operation_cancel(o);
            }

            pa_operation_unref(o);
        }

        if (timer)
        {
            pa_threaded_mainloop_get_api(mainloop)->time_free(timer);
        }

        if (timed_out || !list.done)
        {
            g_warning("PulseAudio: Can't list the sinks of %s: %s",
                      server ? server : "the default server",
                      timed_out ? "timeout" : pa_strerror(pa_context_errno(c)));
        }
    }

    if (temp)
    {
        pa_context_set_state_callback(temp, NULL, NULL);
        pa_context_disconnect(temp);
        pa_context_unref(temp);
    }

    pa_threaded_mainloop_unlock(mainloop);

    *descriptions = list.descriptions;
    return list.names;
}

/*
 * Replace the settings (takes ownership of server and sink).  Called from
 * the GUI thread; the decoder thread reads them with the lock held.
 */
void pulse_set_config(gchar* server, gchar* sink, gint buffer_time)
{
    if (mainloop)
    {
        pa_threaded_mainloop_lock(mainloop);
    }

    g_free(pulse_cfg.server);
    pulse_cfg.server      = server;
    g_free(pulse_cfg.sink);
    pulse_cfg.sink        = sink;
    pulse_cfg.buffer_time = buffer_time;

    if (mainloop)
    {
        pa_threaded_mainloop_unlock(mainloop);
    }
}
