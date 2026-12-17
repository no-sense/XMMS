/*
 *  Copyright (C) 2001-2003  Haavard Kvaalen <havardk@xmms.org>
 *
 *  Licensed under GNU LGPL version 2.
 */

#include "config.h"
#include <stdlib.h>
#include <string.h>
#include <xmms/plugin.h>
#include "xconvert.h"
#include "resampler.h"

#ifdef WORDS_BIGENDIAN
#define IS_BIG_ENDIAN TRUE
#else
#define IS_BIG_ENDIAN FALSE
#endif

struct xmms_convert_buffers{
    struct buffer           format_buffer, stereo_buffer, freq_buffer;
    struct resampler_state* state;           /* resample_s32(), see resampler.h */
    struct buffer           mix_buffer;      /* xmms_convert_channels(): gint32 samples */
    struct buffer           resample_buffer; /* xmms_convert_resample(): 8/16-bit result */
    struct buffer           remap_buffer;    /* xmms_convert_remap() */
};

struct xmms_convert_buffers* xmms_convert_buffers_new(void)
{
    return g_malloc0(sizeof(struct xmms_convert_buffers));
}

void* convert_get_buffer(struct buffer* buffer, size_t size)
{
    if (size > 0 && size <= buffer->size)
    {
        return buffer->buffer;
    }

    buffer->size   = size;
    buffer->buffer = g_realloc(buffer->buffer, size);
    return buffer->buffer;
}

void xmms_convert_buffers_free(struct xmms_convert_buffers* buf)
{
    convert_get_buffer(&buf->format_buffer, 0);
    convert_get_buffer(&buf->stereo_buffer, 0);
    convert_get_buffer(&buf->freq_buffer, 0);
    convert_get_buffer(&buf->mix_buffer, 0);
    convert_get_buffer(&buf->resample_buffer, 0);
    convert_get_buffer(&buf->remap_buffer, 0);
    resampler_reset(&buf->state);
}

void xmms_convert_buffers_destroy(struct xmms_convert_buffers* buf)
{
    if (!buf)
    {
        return;
    }

    xmms_convert_buffers_free(buf);
    g_free(buf);
}

/* Triangular (TPDF) dither noise */
static gint32 dither(gint32 v, int size)
{
    int     shift  = 32 - (size << 3);
    gdouble lsbval = (gdouble)(1 << shift);
    gint64  x      = v;

    gdouble a      = (gdouble)random() / ((gdouble)((1UL << 31) - 1.0)) - 0.5;
    gdouble b      = (gdouble)random() / ((gdouble)((1UL << 31) - 1.0)) - 0.5;

    x += (gint64) ((a + b) * (double) lsbval); /* add TPDF dither */
    x += (gint64) (lsbval / 2);                /* round */

    x  = CLAMP(x, G_MININT32, G_MAXINT32);

    return (gint32) x;
}

/*
 * Conversions to and from FMT_S32_LE/BE (24-bit audio).
 * Dither on downsizing.
 */
#define HR_SIZE_U8    1
#define HR_SIZE_S8    1
#define HR_SIZE_U16LE 2
#define HR_SIZE_U16BE 2
#define HR_SIZE_S16LE 2
#define HR_SIZE_S16BE 2
#define HR_SIZE_S32LE 4
#define HR_SIZE_S32BE 4

#define HR_READ_U8(p)    ((guint32) ((p)[0] ^ 0x80) << 24)
#define HR_READ_S8(p)    ((guint32) (p)[0] << 24)
#define HR_READ_U16LE(p) ((guint32) ((p)[1] ^ 0x80) << 24 | (guint32) (p)[0] << 16)
#define HR_READ_U16BE(p) ((guint32) ((p)[0] ^ 0x80) << 24 | (guint32) (p)[1] << 16)
#define HR_READ_S16LE(p) ((guint32) (p)[1] << 24 | (guint32) (p)[0] << 16)
#define HR_READ_S16BE(p) ((guint32) (p)[0] << 24 | (guint32) (p)[1] << 16)
/* HR_READ_S32LE/BE(): in resampler.h */

#define HR_WRITE_U8(p, v)    do {(p)[0] = ((v) >> 24) ^ 0x80;} while (0)
#define HR_WRITE_S8(p, v)    do {(p)[0] = (v) >> 24;} while (0)
#define HR_WRITE_U16LE(p, v) do {(p)[0] = (v) >> 16; (p)[1] = ((v) >> 24) ^ 0x80;} while (0)
#define HR_WRITE_U16BE(p, v) do {(p)[0] = ((v) >> 24) ^ 0x80; (p)[1] = (v) >> 16;} while (0)
#define HR_WRITE_S16LE(p, v) do {(p)[0] = (v) >> 16; (p)[1] = (v) >> 24;} while (0)
#define HR_WRITE_S16BE(p, v) do {(p)[0] = (v) >> 24; (p)[1] = (v) >> 16;} while (0)
/* HR_WRITE_S32LE/BE(): in resampler.h */

/*
 * convert_hr_IN_OUT(): when the output is not larger than the input the
 * conversion is done in place (a sample is read before its output is
 * written, and output never overtakes input); otherwise into the
 * format buffer.  A partial sample at the end is dropped.
 */
#define HR_DEFINE_CONV(in, out)                                                 \
        static int convert_hr_ ## in ## _ ## out(struct xmms_convert_buffers* buf, \
                                                 void** data, int length)          \
        {                                                                           \
            const guint8* src = *data;                                              \
            guint8*       dst;                                                      \
            int           n   = length / HR_SIZE_ ## in, i;                         \
                                                                                    \
            if (HR_SIZE_ ## out > HR_SIZE_ ## in)                                   \
            {                                                                       \
                *data = convert_get_buffer(&buf->format_buffer,                     \
                                           (size_t) n * HR_SIZE_ ## out);           \
            }                                                                       \
                                                                                    \
            dst = *data;                                                            \
                                                                                    \
            for (i = 0; i < n; i++)                                                 \
            {                                                                       \
                guint32 v = HR_READ_ ## in(src);                                    \
                                                                                    \
                if (HR_SIZE_ ## out < HR_SIZE_ ## in)                               \
                {                                                                   \
                    v = (guint32) dither((gint32)v, HR_SIZE_ ## out);               \
                }                                                                   \
                                                                                    \
                HR_WRITE_ ## out(dst, v);                                           \
                src += HR_SIZE_ ## in;                                              \
                                                                                    \
                dst += HR_SIZE_ ## out;                                             \
            }                                                                       \
                                                                                    \
            return n * HR_SIZE_ ## out;                                             \
        }

#define HR_FOR_EACH_OUT(X, in) \
        X(in, U8) X(in, S8) X(in, U16LE) X(in, U16BE) \
        X(in, S16LE) X(in, S16BE) X(in, S32LE) X(in, S32BE)
#define HR_DEFINE_ROW(in) HR_FOR_EACH_OUT(HR_DEFINE_CONV, in)

HR_DEFINE_ROW(U8)
HR_DEFINE_ROW(S8)
HR_DEFINE_ROW(U16LE)
HR_DEFINE_ROW(U16BE)
HR_DEFINE_ROW(S16LE)
HR_DEFINE_ROW(S16BE)
HR_DEFINE_ROW(S32LE)
HR_DEFINE_ROW(S32BE)

#define HR_ENTRY(in, out) convert_hr_ ## in ## _ ## out,
#define HR_TABLE_ROW(in)  {HR_FOR_EACH_OUT(HR_ENTRY, in)},

/* [input][output], indexed by hr_index() */
static const convert_func_t hr_table[8][8] = {
    HR_TABLE_ROW(U8)
    HR_TABLE_ROW(S8)
    HR_TABLE_ROW(U16LE)
    HR_TABLE_ROW(U16BE)
    HR_TABLE_ROW(S16LE)
    HR_TABLE_ROW(S16BE)
    HR_TABLE_ROW(S32LE)
    HR_TABLE_ROW(S32BE)
};

/* Row/column of an explicit-endian format in hr_table, -1 if none */
static int hr_index(AFormat fmt)
{
    switch (fmt)
    {
    case FMT_U8:
        return 0;
    case FMT_S8:
        return 1;
    case FMT_U16_LE:
        return 2;
    case FMT_U16_BE:
        return 3;
    case FMT_S16_LE:
        return 4;
    case FMT_S16_BE:
        return 5;
    case FMT_S32_LE:
        return 6;
    case FMT_S32_BE:
        return 7;
    default:
        return -1;
    }
}

int xmms_format_bytes(AFormat fmt)
{
    switch (fmt)
    {
    case FMT_U8:
    case FMT_S8:
        return 1;
    case FMT_U16_LE:
    case FMT_U16_BE:
    case FMT_U16_NE:
    case FMT_S16_LE:
    case FMT_S16_BE:
    case FMT_S16_NE:
        return 2;
    case FMT_S32_LE:
    case FMT_S32_BE:
    case FMT_S32_NE:
        return 4;
    }

    return 0;
}

/* The LE/BE form of a _NE format; other formats unchanged */
static AFormat explicit_format(AFormat fmt)
{
    switch (fmt)
    {
    case FMT_U16_NE:
        return IS_BIG_ENDIAN ? FMT_U16_BE : FMT_U16_LE;
    case FMT_S16_NE:
        return IS_BIG_ENDIAN ? FMT_S16_BE : FMT_S16_LE;
    case FMT_S32_NE:
        return IS_BIG_ENDIAN ? FMT_S32_BE : FMT_S32_LE;
    default:
        return fmt;
    }
}

/*
 * Samples of any format as full-scale gint32 (8- and 16-bit samples
 * in the top bits), for effects that work on every format.  Byte-wise,
 * so in needs no alignment.  Returns FALSE for an unknown format.
 */
/* Used in the switch statement to convert formats */
#define S32_READ_CASE(fmt, hr)                                  \
        case fmt:                                                   \
            for (i = 0; i < samples; i++, p += HR_SIZE_ ## hr)      \
            {                                                       \
                out[i] = (gint32) HR_READ_ ## hr(p);                \
            }                                                       \
            break;

gboolean xmms_convert_to_s32(AFormat fmt, const void* in, gint32* out, int samples)
{
    const guchar* p = in;
    int           i;

    switch (explicit_format(fmt))
    {
    S32_READ_CASE(FMT_U8, U8)
    S32_READ_CASE(FMT_S8, S8)
    S32_READ_CASE(FMT_U16_LE, U16LE)
    S32_READ_CASE(FMT_U16_BE, U16BE)
    S32_READ_CASE(FMT_S16_LE, S16LE)
    S32_READ_CASE(FMT_S16_BE, S16BE)
    S32_READ_CASE(FMT_S32_LE, S32LE)
    S32_READ_CASE(FMT_S32_BE, S32BE)
    default:
        return FALSE;
    }

    return TRUE;
}

/* Round a full-scale sample to the top bits bits, clipped */
static inline gint32 s32_round(gint32 v, int bits)
{
    gint64 r = ((gint64) v + ((gint64) 1 << (31 - bits))) >> (32 - bits);

    return (gint32) CLAMP(r, -((gint64) 1 << (bits - 1)), ((gint64) 1 << (bits - 1)) - 1);
}

/*
 * Convert signed 32-bit format to another format (fmt).
 * Note: unlike the functions xmms_convert_get_func() provides this
 * function does NOT dither output when downsizing.
 * This is needed for effects that do not want or need to dither, since
 * effects first widen to 32-bit and then narrow back to the original size
 * after applying the effect.
 * If you need a dithering conversion function, request and call the function
 * from xmms_convert_get_func(fmt, FMT_S32_NE).
 *
 * Returns TRUE if conversion succeeded, FALSE otherwise.
 */
gboolean xmms_convert_from_s32(AFormat fmt, const gint32* in, void* out, int samples)
{
    guchar* p = out;
    int     i;
    guint32 v;

    switch (explicit_format(fmt))
    {
    case FMT_U8:

        for (i = 0; i < samples; i++)
        {
            p[i] = (guchar) (s32_round(in[i], 8) ^ 0x80);
        }

        break;
    case FMT_S8:

        for (i = 0; i < samples; i++)
        {
            p[i] = (guchar) s32_round(in[i], 8);
        }

        break;
    case FMT_U16_LE:
    case FMT_U16_BE:
    case FMT_S16_LE:
    case FMT_S16_BE:
    {
        AFormat  e  = explicit_format(fmt);
        guint32  xr = (e == FMT_U16_LE || e == FMT_U16_BE) ? 0x8000 : 0;
        gboolean be = (e == FMT_U16_BE || e == FMT_S16_BE);

        for (i = 0; i < samples; i++, p += 2)
        {
            v             = ((guint32) s32_round(in[i], 16) ^ xr) & 0xffff;
            p[be ? 0 : 1] = (guchar) (v >> 8);
            p[be ? 1 : 0] = (guchar) v;
        }

        break;
    }
    case FMT_S32_LE:

        for (i = 0; i < samples; i++, p += 4)
        {
            v    = (guint32) in[i];
            p[0] = (guchar) v;
            p[1] = (guchar) (v >> 8);
            p[2] = (guchar) (v >> 16);
            p[3] = (guchar) (v >> 24);
        }

        break;
    case FMT_S32_BE:

        for (i = 0; i < samples; i++, p += 4)
        {
            v    = (guint32) in[i];
            p[0] = (guchar) (v >> 24);
            p[1] = (guchar) (v >> 16);
            p[2] = (guchar) (v >> 8);
            p[3] = (guchar) v;
        }

        break;
    default:
        return FALSE;
    }

    return TRUE;
}

convert_func_t xmms_convert_get_func(AFormat output, AFormat input)
{
    output = explicit_format(output);
    input  = explicit_format(input);

    if (output == input)
    {
        return NULL;
    }

    int in = hr_index(input), out = hr_index(output);

    if (in >= 0 && out >= 0)
    {
        return hr_table[in][out];
    }

    g_warning("Translation needed, but not available.\n"
              "Input: %d; Output %d.", input, output);
    return NULL;
}

static int convert_mono_to_stereo(struct xmms_convert_buffers* buf, void** data, int length, int b16)
{
    int   i;
    void* outbuf = convert_get_buffer(&buf->stereo_buffer, length * 2);

    if (b16)
    {
        guint16* output = outbuf, * input = *data;

        for (i = 0; i < length / 2; i++)
        {
            *output++ = *input;
            *output++ = *input;
            input++;
        }
    }
    else
    {
        guint8* output = outbuf, * input = *data;

        for (i = 0; i < length; i++)
        {
            *output++ = *input;
            *output++ = *input;
            input++;
        }
    }

    *data = outbuf;

    return length * 2;
}

static int convert_mono_to_stereo_8(struct xmms_convert_buffers* buf, void** data, int length)
{
    return convert_mono_to_stereo(buf, data, length, FALSE);
}

static int convert_mono_to_stereo_16(struct xmms_convert_buffers* buf, void** data, int length)
{
    return convert_mono_to_stereo(buf, data, length, TRUE);
}

static int convert_stereo_to_mono_u8(struct xmms_convert_buffers* buf, void** data, int length)
{
    (void) buf;
    guint8* output = *data, * input = *data;
    int     i;

    for (i = 0; i < length / 2; i++)
    {
        guint16 tmp;
        tmp       = *input++;
        tmp      += *input++;
        *output++ = tmp / 2;
    }

    return length / 2;
}

static int convert_stereo_to_mono_s8(struct xmms_convert_buffers* buf, void** data, int length)
{
    (void) buf;
    gint8* output = *data, * input = *data;
    int    i;

    for (i = 0; i < length / 2; i++)
    {
        gint16 tmp;
        tmp       = *input++;
        tmp      += *input++;
        *output++ = tmp / 2;
    }

    return length / 2;
}

static int convert_stereo_to_mono_u16le(struct xmms_convert_buffers* buf, void** data, int length)
{
    (void) buf;
    guint16* output = *data, * input = *data;
    int      i;

    for (i = 0; i < length / 4; i++)
    {
        guint32 tmp;
        guint16 stmp;
        tmp       = GUINT16_FROM_LE(*input);
        input++;
        tmp      += GUINT16_FROM_LE(*input);
        input++;
        stmp      = tmp / 2;
        *output++ = GUINT16_TO_LE(stmp);
    }

    return length / 2;
}

static int convert_stereo_to_mono_u16be(struct xmms_convert_buffers* buf, void** data, int length)
{
    (void) buf;
    guint16* output = *data, * input = *data;
    int      i;

    for (i = 0; i < length / 4; i++)
    {
        guint32 tmp;
        guint16 stmp;
        tmp       = GUINT16_FROM_BE(*input);
        input++;
        tmp      += GUINT16_FROM_BE(*input);
        input++;
        stmp      = tmp / 2;
        *output++ = GUINT16_TO_BE(stmp);
    }

    return length / 2;
}

static int convert_stereo_to_mono_s16le(struct xmms_convert_buffers* buf, void** data, int length)
{
    (void) buf;
    gint16* output = *data, * input = *data;
    int     i;

    for (i = 0; i < length / 4; i++)
    {
        gint32 tmp;
        gint16 stmp;
        tmp       = GINT16_FROM_LE(*input);
        input++;
        tmp      += GINT16_FROM_LE(*input);
        input++;
        stmp      = tmp / 2;
        *output++ = GINT16_TO_LE(stmp);
    }

    return length / 2;
}

static int convert_stereo_to_mono_s16be(struct xmms_convert_buffers* buf, void** data, int length)
{
    (void) buf;
    gint16* output = *data, * input = *data;
    int     i;

    for (i = 0; i < length / 4; i++)
    {
        gint32 tmp;
        gint16 stmp;
        tmp       = GINT16_FROM_BE(*input);
        input++;
        tmp      += GINT16_FROM_BE(*input);
        input++;
        stmp      = tmp / 2;
        *output++ = GINT16_TO_BE(stmp);
    }

    return length / 2;
}

/* 32-bit (24-bit audio) mono <-> stereo; byte order doesn't matter for copying */
static int convert_mono_to_stereo_32(struct xmms_convert_buffers* buf, void** data, int length)
{
    const guint8* in = *data;
    guint8*       out;
    int           n = length / 4, i;

    out = convert_get_buffer(&buf->stereo_buffer, (size_t) n * 8);

    for (i = 0; i < n; i++, in += 4, out += 8)
    {
        memcpy(out, in, 4);
        memcpy(out + 4, in, 4);
    }

    *data = buf->stereo_buffer.buffer;
    return n * 8;
}

#define S32_STEREO_TO_MONO(e)                                                      \
        static int convert_stereo_to_mono_s32 ## e(struct xmms_convert_buffers* buf,   \
                                                   void** data, int length)            \
        {                                                                              \
            guint8* p = *data, * out = *data;                                          \
            int     n = length / 8, i;                                                 \
                                                                                   \
            (void) buf;                                                                \
                                                                                   \
            for (i = 0; i < n; i++, p += 8, out += 4)                                  \
            {                                                                          \
                gint64  l = (gint32) HR_READ_S32 ## e(p);                              \
                gint64  r = (gint32) HR_READ_S32 ## e(p + 4);                          \
                guint32 v = (guint32) (gint32) ((l + r) / 2);                          \
                                                                                   \
                HR_WRITE_S32 ## e(out, v);                                             \
            }                                                                          \
                                                                                   \
            return n * 4;                                                              \
        }

S32_STEREO_TO_MONO(LE)
S32_STEREO_TO_MONO(BE)

convert_channel_func_t xmms_convert_get_channel_func(AFormat fmt, int output, int input)
{
    fmt = explicit_format(fmt);

    if (output == input)
    {
        return NULL;
    }

    if (input == 1 && output == 2)
    {
        switch (fmt)
        {
        case FMT_S32_LE:
        case FMT_S32_BE:
            return convert_mono_to_stereo_32;
        case FMT_U8:
        case FMT_S8:
            return convert_mono_to_stereo_8;
        case FMT_U16_LE:
        case FMT_U16_BE:
        case FMT_S16_LE:
        case FMT_S16_BE:
            return convert_mono_to_stereo_16;
        default:
            g_warning("Unknown format: %d"
                      "No conversion available.", fmt);
            return NULL;
        }
    }

    if (input == 2 && output == 1)
    {
        switch (fmt)
        {
        case FMT_S32_LE:
            return convert_stereo_to_mono_s32LE;
        case FMT_S32_BE:
            return convert_stereo_to_mono_s32BE;
        case FMT_U8:
            return convert_stereo_to_mono_u8;
        case FMT_S8:
            return convert_stereo_to_mono_s8;
        case FMT_U16_LE:
            return convert_stereo_to_mono_u16le;
        case FMT_U16_BE:
            return convert_stereo_to_mono_u16be;
        case FMT_S16_LE:
            return convert_stereo_to_mono_s16le;
        case FMT_S16_BE:
            return convert_stereo_to_mono_s16be;
        default:
            g_warning("Unknown format: %d.  "
                      "No conversion available.", fmt);
            return NULL;
        }
    }

    g_warning("Input has %d channels, soundcard uses %d channels\n"
              "No conversion is available", input, output);
    return NULL;
}

/*
 * Channel mixing between the default WAV (WAVEFORMATEXTENSIBLE) / FLAC
 * layouts, which is what a channel count means in XMMS:
 *   1 mono, 2 FL FR, 3 FL FR FC, 4 FL FR BL BR, 5 FL FR FC BL BR,
 *   6 FL FR FC LFE BL BR, 7 FL FR FC LFE BC SL SR,
 *   8 FL FR FC LFE BL BR SL SR
 */
enum { POS_FL, POS_FR, POS_FC, POS_LFE, POS_BL, POS_BR, POS_BC, POS_SL, POS_SR, POS_MONO, POS_NONE };

#define MIX_MAX_CHANNELS 8
#define M3DB             0.70710678     /* -3 dB */

static const int mix_layout[MIX_MAX_CHANNELS + 1][MIX_MAX_CHANNELS] =
{
    {POS_NONE},
    {POS_MONO},
    {POS_FL, POS_FR},
    {POS_FL, POS_FR, POS_FC},
    {POS_FL, POS_FR, POS_BL, POS_BR},
    {POS_FL, POS_FR, POS_FC, POS_BL, POS_BR},
    {POS_FL, POS_FR, POS_FC, POS_LFE, POS_BL, POS_BR},
    {POS_FL, POS_FR, POS_FC, POS_LFE, POS_BC, POS_SL, POS_SR},
    {POS_FL, POS_FR, POS_FC, POS_LFE, POS_BL, POS_BR, POS_SL, POS_SR},
};

/* Add gain * input position p to the output position q, if it exists */
static gboolean mix_add(double m[MIX_MAX_CHANNELS][MIX_MAX_CHANNELS], int nch_out, int in, int q, double gain)
{
    int o;

    for (o = 0; o < nch_out; o++)
    {
        if (mix_layout[nch_out][o] == q)
        {
            m[o][in] += gain;
            return TRUE;
        }
    }

    return FALSE;
}

static gboolean mix_has(int nch, int q)
{
    int o;

    for (o = 0; o < nch; o++)
    {
        if (mix_layout[nch][o] == q)
        {
            return TRUE;
        }
    }

    return FALSE;
}

/*
 * m[out][in]: every input position goes to the same position in the
 * output if it has it, otherwise to its nearest neighbours (-3 dB each);
 * LFE is dropped when the output has none.  Rows whose gains add up to
 * more than 1 are scaled down so the mix can't clip.
 */
static void mix_matrix(double m[MIX_MAX_CHANNELS][MIX_MAX_CHANNELS], int nch_out, int nch_in)
{
    int o, i;

    memset(m, 0, sizeof(double) * MIX_MAX_CHANNELS * MIX_MAX_CHANNELS);

    for (i = 0; i < nch_in; i++)
    {
        int p = mix_layout[nch_in][i];

        if (nch_out == 1)
        {
            if (p == POS_LFE)
            {
                continue;
            }

            m[0][i] = (p == POS_FL || p == POS_FR || p == POS_FC || p == POS_MONO) ? 1.0 : M3DB;
            continue;
        }

        if (mix_add(m, nch_out, i, p, 1.0))
        {
            continue;
        }

        switch (p)
        {
        case POS_MONO:

            if (!mix_add(m, nch_out, i, POS_FC, 1.0))
            {
                mix_add(m, nch_out, i, POS_FL, 1.0);
                mix_add(m, nch_out, i, POS_FR, 1.0);
            }

            break;
        case POS_FC:
            mix_add(m, nch_out, i, POS_FL, M3DB);
            mix_add(m, nch_out, i, POS_FR, M3DB);
            break;
        case POS_LFE:
            break;
        case POS_BL:
        case POS_SL:

            if (!mix_add(m, nch_out, i, p == POS_BL ? POS_SL : POS_BL, 1.0))
            {
                mix_add(m, nch_out, i, POS_FL, M3DB);
            }

            break;
        case POS_BR:
        case POS_SR:

            if (!mix_add(m, nch_out, i, p == POS_BR ? POS_SR : POS_BR, 1.0))
            {
                mix_add(m, nch_out, i, POS_FR, M3DB);
            }

            break;
        case POS_BC:

            if (mix_has(nch_out, POS_BL))
            {
                mix_add(m, nch_out, i, POS_BL, M3DB);
                mix_add(m, nch_out, i, POS_BR, M3DB);
            }
            else if (mix_has(nch_out, POS_SL))
            {
                mix_add(m, nch_out, i, POS_SL, M3DB);
                mix_add(m, nch_out, i, POS_SR, M3DB);
            }
            else
            {
                mix_add(m, nch_out, i, POS_FL, M3DB);
                mix_add(m, nch_out, i, POS_FR, M3DB);
            }

            break;
        }
    }

    for (o = 0; o < nch_out; o++)
    {
        double sum = 0;

        for (i = 0; i < nch_in; i++)
        {
            sum += m[o][i];
        }

        if (sum > 1.0)
        {
            for (i = 0; i < nch_in; i++)
            {
                m[o][i] /= sum;
            }
        }
    }
}

int xmms_convert_channels(struct xmms_convert_buffers* buf, AFormat fmt,
                          int nch_out, int nch_in, void** data, int length)
{
    double  m[MIX_MAX_CHANNELS][MIX_MAX_CHANNELS];
    int     bps = xmms_format_bytes(fmt);
    int     frames, f, o, i;
    gint32* in32, * out32;
    void*   out;

    if (bps == 0 || nch_in < 1 || nch_out < 1 || nch_in == nch_out || length <= 0)
    {
        return length;
    }

    frames = length / (bps * nch_in);
    in32   = convert_get_buffer(&buf->mix_buffer,
                                (size_t) frames * (nch_in + nch_out) * sizeof(gint32));
    out32  = in32 + (size_t) frames * nch_in;
    out    = convert_get_buffer(&buf->stereo_buffer, (size_t) frames * nch_out * bps);

    if (frames == 0 || !in32 || !out)
    {
        return 0;
    }

    xmms_convert_to_s32(fmt, *data, in32, frames * nch_in);

    if (nch_in > MIX_MAX_CHANNELS || nch_out > MIX_MAX_CHANNELS)
    {
        /* No layout known: keep the channels both have, others silent */
        for (f = 0; f < frames; f++)
        {
            for (o = 0; o < nch_out; o++)
            {
                out32[f * nch_out + o] = o < nch_in ? in32[f * nch_in + o] : 0;
            }
        }
    }
    else
    {
        mix_matrix(m, nch_out, nch_in);

        for (f = 0; f < frames; f++)
        {
            const gint32* s = in32 + f * nch_in;

            for (o = 0; o < nch_out; o++)
            {
                double acc = 0;

                for (i = 0; i < nch_in; i++)
                {
                    acc += m[o][i] * s[i];
                }

                acc                    = acc < 0 ? acc - 0.5 : acc + 0.5;
                out32[f * nch_out + o] = (gint32) CLAMP(acc, (double) G_MININT32, (double) G_MAXINT32);
            }
        }
    }

    xmms_convert_from_s32(fmt, out32, out, frames * nch_out);
    *data = out;
    return frames * nch_out * bps;
}

int xmms_convert_resample(struct xmms_convert_buffers* buf, AFormat fmt, int nch,
                          void** data, int length, int ifreq, int ofreq)
{
    AFormat e   = explicit_format(fmt);
    int     bps = xmms_format_bytes(fmt);
    int     samples, out_len;
    void*   s32;
    void*   out;

    if (bps == 0 || nch < 1 || ifreq <= 0 || ofreq <= 0)
    {
        return 0;
    }

    if (ifreq == ofreq)
    {
        return length;
    }

    if (bps == 4)
    {
        return resample_s32(&buf->state, &buf->freq_buffer, data, length, ifreq, ofreq, nch,
                            e == FMT_S32_BE);
    }

    /* 8/16 bit: through native S32, then back to fmt */
    samples = length / (bps * nch) * nch;

    if (samples == 0)
    {
        return 0;
    }

    s32 = convert_get_buffer(&buf->mix_buffer, (size_t) samples * sizeof(gint32));
    xmms_convert_to_s32(fmt, *data, s32, samples);

    out_len = resample_s32(&buf->state, &buf->freq_buffer, &s32, samples * 4, ifreq, ofreq, nch,
                           IS_BIG_ENDIAN);

    if (out_len <= 0)
    {
        return 0;
    }

    out   = convert_get_buffer(&buf->resample_buffer, (size_t) out_len / 4 * bps);
    xmms_convert_from_s32(fmt, s32, out, out_len / 4);
    *data = out;
    return out_len / 4 * bps;
}

int xmms_convert_remap(struct xmms_convert_buffers* buf, AFormat fmt, int nch_out, int nch_in,
                       const int* map, void** data, int length)
{
    AFormat       e          = explicit_format(fmt);
    int           bps        = xmms_format_bytes(fmt);
    guint8        silence[4] = {0, 0, 0, 0};
    const guint8* in         = *data;
    guint8*       out;
    int           frames, f, o;

    if (bps == 0 || nch_in < 1 || nch_out < 1 || length <= 0)
    {
        return 0;
    }

    /* Silence of the unsigned formats is the middle value */
    if (e == FMT_U8)
    {
        silence[0] = 0x80;
    }
    else if (e == FMT_U16_LE)
    {
        silence[1] = 0x80;
    }
    else if (e == FMT_U16_BE)
    {
        silence[0] = 0x80;
    }

    frames = length / (bps * nch_in);
    out    = convert_get_buffer(&buf->remap_buffer, (size_t) frames * nch_out * bps);

    if (frames == 0 || !out)
    {
        return 0;
    }

    for (f = 0; f < frames; f++)
    {
        const guint8* src = in + (size_t) f * nch_in * bps;
        guint8*       dst = out + (size_t) f * nch_out * bps;

        for (o = 0; o < nch_out; o++)
        {
            int i = map[o];

            memcpy(dst + o * bps, (i >= 0 && i < nch_in) ? src + i * bps : silence, bps);
        }
    }

    *data = out;
    return frames * nch_out * bps;
}
