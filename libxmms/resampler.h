/*
 *  Copyright (C) 2026  Eric Koldeweij <eric at no-sense.net>
 *
 *  Licensed under GNU LGPL version 2.
 */

/*
 * Internal to libxmms (not installed): the resampler behind
 * xmms_convert_resample().  configure builds resampler_lsr.c
 * (libsamplerate) when libsamplerate is found, otherwise resampler.c
 * (built-in linear interpolation); --disable-samplerate forces the
 * built-in one.
 */

#ifndef XMMS_RESAMPLER_H
#define XMMS_RESAMPLER_H

#include <stddef.h>
#include <glib.h>

/* A buffer that only grows; convert_get_buffer() is in xconvert.c */
struct buffer{
    void*  buffer;
    size_t size;
};

G_GNUC_INTERNAL void* convert_get_buffer(struct buffer* buffer, size_t size);

/* Signed 32-bit samples in a given byte order, independent of the host */
#define HR_READ_S32LE(p)     ((guint32) (p)[3] << 24 | (guint32) (p)[2] << 16 | \
                              (guint32) (p)[1] << 8 | (guint32) (p)[0])
#define HR_READ_S32BE(p)     ((guint32) (p)[0] << 24 | (guint32) (p)[1] << 16 | \
                              (guint32) (p)[2] << 8 | (guint32) (p)[3])
#define HR_WRITE_S32LE(p, v) do {(p)[0] = (v); (p)[1] = (v) >> 8; \
                                 (p)[2] = (v) >> 16; (p)[3] = (v) >> 24;} while (0)
#define HR_WRITE_S32BE(p, v) do {(p)[0] = (v) >> 24; (p)[1] = (v) >> 16; \
                                 (p)[2] = (v) >> 8; (p)[3] = (v);} while (0)

/* Defined by the resampler; *state is NULL until the first resample_s32() */
struct resampler_state;

/* End the stream: free *state and set it to NULL */
G_GNUC_INTERNAL void resampler_reset(struct resampler_state** state);

/*
 * Resample length bytes of signed 32-bit samples (nch channels,
 * big_endian or little-endian) at *data from ifreq to ofreq.  The calls
 * form one continuous stream (state is carried in *state).  The result
 * is put in out and *data is pointed at it; returns its length in bytes,
 * or 0 (then *data is unchanged).
 */
G_GNUC_INTERNAL int resample_s32(struct resampler_state** state, struct buffer* out,
                                 void** data, int length, int ifreq, int ofreq,
                                 int nch, gboolean big_endian);

#endif
