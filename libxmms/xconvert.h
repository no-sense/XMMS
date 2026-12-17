/*
 *  Copyright (C) 2003  Haavard Kvaalen <havardk@xmms.org>
 *
 *  Licensed under GNU LGPL version 2.
 */

#include <xmms/plugin.h>

void convert_free_buffer(void);

struct xmms_convert_buffers;

struct xmms_convert_buffers* xmms_convert_buffers_new(void);
/*
 * Free the data assosiated with the buffers, without destroying the
 * context.  The context can be reused.
 */
void                         xmms_convert_buffers_free(struct xmms_convert_buffers* buf);
void                         xmms_convert_buffers_destroy(struct xmms_convert_buffers* buf);

typedef int(*convert_func_t)(struct xmms_convert_buffers* buf, void** data, int length);
typedef int(*convert_channel_func_t)(struct xmms_convert_buffers* buf, void** data, int length);

/* Bytes per sample of fmt (1, 2 or 4), 0 for an unknown format */
int xmms_format_bytes(AFormat fmt);

/*
 * Samples of any format to and from full-scale gint32 (8/16-bit samples
 * in the top bits; back to 8/16 bit rounded to nearest and clipped).
 * For effects that process every format and return the same format.
 * FALSE for an unknown format.
 */
gboolean xmms_convert_to_s32(AFormat fmt, const void* in, gint32* out, int samples);
gboolean xmms_convert_from_s32(AFormat fmt, const gint32* in, void* out, int samples);

/*
 * Mix nch_in channels to nch_out in format fmt (any format), using the
 * default WAV/FLAC channel layouts for 1-8 channels; a channel missing
 * in the output goes to its neighbours at -3 dB, LFE is dropped, and
 * the mix is scaled so it can't clip.  Above 8 channels the common
 * channels are kept.  *data is replaced by a buffer in buf (stereo
 * buffer); returns the new length.  Whole frames only.
 */
int xmms_convert_channels(struct xmms_convert_buffers* buf, AFormat fmt,
                          int nch_out, int nch_in, void** data, int length);

/*
 * Resample from ifreq to ofreq, any format and channel count (linear
 * interpolation, computed in 64 bit).  The fraction of an output frame
 * is carried in buf to the next call; xmms_convert_buffers_free()
 * resets it, so call that when a new stream starts.  *data is replaced
 * by a buffer in buf; returns the new length (0 if nothing is output).
 */
int xmms_convert_resample(struct xmms_convert_buffers* buf, AFormat fmt, int nch,
                          void** data, int length, int ifreq, int ofreq);

/*
 * Rearrange channels: output channel o gets input channel map[o], or
 * silence when map[o] is -1.  For output devices with another channel
 * order, or that need more channels than the stream has.  *data is
 * replaced by a buffer in buf; returns the new length.
 */
int xmms_convert_remap(struct xmms_convert_buffers* buf, AFormat fmt, int nch_out,
                       int nch_in, const int* map, void** data, int length);

convert_func_t         xmms_convert_get_func(AFormat output, AFormat input);
convert_channel_func_t xmms_convert_get_channel_func(AFormat fmt, int output, int input);
