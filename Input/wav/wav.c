/*  XMMS - Cross-platform multimedia player
 *  Copyright (C) 1998-2000  Peter Alm, Mikael Alm, Olle Hallnas, Thomas Nilsson and 4Front Technologies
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
#include "wav.h"
#include "libxmms/util.h"
#include "libxmms/titlestring.h"
#include "xmms/i18n.h"

InputPlugin wav_ip =
{
    NULL,
    NULL,
    NULL,     /* Description */
    wav_init,
    NULL,
    NULL,
    is_our_file,
    NULL,
    play_file,
    stop,
    wav_pause,
    seek,
    NULL,
    get_time,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    get_song_info,
    NULL,                       /* file_info_box */
    NULL
};

static WaveFile* wav_file    = NULL;
static pthread_t decode_thread;
static gboolean  audio_error = FALSE;

InputPlugin* get_iplugin_info(void)
{
    wav_ip.description = g_strdup_printf(_("Wave Player %s"), VERSION);
    return &wav_ip;
}

static void wav_init(void)
{
}

/* needed for is_our_file() */
static int read_n_bytes(FILE* file, guint8* buf, size_t n)
{
    if (fread(buf, 1, n, file) != n)
    {
        return FALSE;
    }

    return TRUE;
}

static guint32 convert_to_header(guint8* buf)
{
    return ((guint32)buf[0] << 24) + (buf[1] << 16) + (buf[2] << 8) + buf[3];
}

static off_t convert_to_off_t(guint8* buf)
{
    return ((off_t)buf[3] << 24) + (buf[2] << 16) + (buf[1] << 8) + buf[0];
}

/*
 * WAVE_FORMAT_EXTENSIBLE keeps the real format in a SubFormat GUID:
 * {0000xxxx-0000-0010-8000-00AA00389B71}, xxxx being the format tag.
 * Returns that tag, or WAVE_FORMAT_UNKNOWN for any other GUID.
 */
static guint16 extensible_format_tag(const guint8* guid)
{
    static const guint8 tail[14] = {
        0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00,
        0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71
    };

    if (memcmp(guid + 2, tail, sizeof(tail)) != 0)
    {
        return WAVE_FORMAT_UNKNOWN;
    }

    return guid[0] | (guid[1] << 8);
}

static guint16 read_wav_id(char* filename)
{
    FILE*   file;
    guint16 wavid;
    guint8  buf[4];
    guint32 head;
    off_t   seek;

    if (!(file = fopen(filename, "rb")))
    {                           /* Could not open file */
        return 0;
    }

    if (!(read_n_bytes(file, buf, 4)))
    {
        fclose(file);
        return 0;
    }

    head = convert_to_header(buf);

    if (head == ('R' << 24) + ('I' << 16) + ('F' << 8) + 'F')
    {                           /* Found a riff -- maybe WAVE */
        if (fseek(file, 4, SEEK_CUR) != 0)
        {                       /* some error occured */
            fclose(file);
            return 0;
        }

        if (!(read_n_bytes(file, buf, 4)))
        {
            fclose(file);
            return 0;
        }

        head = convert_to_header(buf);

        if (head == ('W' << 24) + ('A' << 16) + ('V' << 8) + 'E')
        {                       /* Found a WAVE */
            seek = 0;

            do
            {
                /* we'll be looking for the fmt-chunk which comes before the data-chunk
                 * A chunk consists of an header identifier (4 bytes), the length of the chunk
                 * (4 bytes), and the chunkdata itself, padded to be an even number of bytes.
                 * We'll skip all chunks until we find the "data"-one which contains sound */
                if (seek != 0)
                {
                    if (fseeko(file, seek, SEEK_CUR) != 0)
                    {                           /* some error occured */
                        fclose(file);
                        return 0;
                    }
                }

                if (!(read_n_bytes(file, buf, 4)))
                {
                    fclose(file);
                    return 0;
                }

                head = convert_to_header(buf);

                if (!(read_n_bytes(file, buf, 4)))
                {
                    fclose(file);
                    return 0;
                }

                seek = convert_to_off_t(buf);
                seek = seek + (seek % 2);                       /* Has to be even (padding) */

                if (seek >= 2 && head == ('f' << 24) + ('m' << 16) + ('t' << 8) + ' ')
                {
                    if (!(read_n_bytes(file, buf, 2)))
                    {
                        fclose(file);
                        return 0;
                    }

                    wavid = buf[0] + 256 * buf[1];

                    if (wavid == WAVE_FORMAT_EXTENSIBLE)
                    {
                        guint8 guid[16];

                        /* skip to the SubFormat GUID at offset 24 of the chunk */
                        if (seek < 40 ||
                            fseeko(file, 22, SEEK_CUR) != 0 ||
                            !read_n_bytes(file, guid, 16))
                        {
                            wavid = WAVE_FORMAT_UNKNOWN;
                        }
                        else
                        {
                            wavid = extensible_format_tag(guid);
                        }
                    }

                    /* we could go on looking for other things, but all we wanted was the wavid */
                    fclose(file);
                    return wavid;
                }
            }while (head != ('d' << 24) + ('a' << 16) + ('t' << 8) + 'a');

            /* it's RIFF WAVE */
        }

        /* it's RIFF */
    }

    /* it's not even RIFF */
    fclose(file);
    return 0;
}

static int is_our_file(char* filename)
{
    gchar* ext;

    ext = strrchr(filename, '.');

    if (ext)
    {
        if (!strcasecmp(ext, ".wav"))
        {
            guint16 wavid = read_wav_id(filename);

            if (wavid == WAVE_FORMAT_PCM || wavid == WAVE_FORMAT_IEEE_FLOAT)
            {
                return TRUE;
            }
        }
    }

    return FALSE;
}

static gchar* get_title(gchar* filename)
{
    TitleInput* input;
    gchar*      ext, * title, * dir;

    XMMS_NEW_TITLEINPUT(input);

    /* %f: name without extension, %e: extension, %F: directory ending in / */
    dir              = g_path_get_dirname(filename);
    input->file_name = g_path_get_basename(filename);
    ext              = strrchr((gchar*) input->file_name, '.');

    if (ext && ext != input->file_name)
    {
        *ext++ = '\0';
    }
    else
    {
        ext = NULL;
    }

    input->file_ext  = ext;
    input->file_path = g_str_has_suffix(dir, "/") ? g_strdup(dir) : g_strconcat(dir, "/", NULL);
    g_free(dir);

    title = xmms_get_titlestring(xmms_get_gentitle_format(), input);

    if (title == NULL)
    {
        title = g_strdup(input->file_name);
    }

    g_free((gchar*) input->file_name);
    g_free(input->file_path);
    g_free(input);

    return title;
}

static int read_le_long(FILE* file, long* ret)
{
    unsigned char buf[4];

    if (fread(buf, 1, 4, file) != 4)
    {
        return 0;
    }

    *ret = ((guint32)buf[3] << 24) | (buf[2] << 16) | (buf[1] << 8) | buf[0];
    return TRUE;
}

static int read_le_off_t(FILE* file, off_t* ret)
{
    unsigned char buf[4];

    if (fread(buf, 1, 4, file) != 4)
    {
        return 0;
    }

    *ret = ((off_t)buf[3] << 24) |
           ((off_t)buf[2] << 16) |
           ((off_t)buf[1] << 8)  |
           (off_t)buf[0];
    return TRUE;
}

static int read_le_short(FILE* file, short* ret)
{
    unsigned char buf[2];

    if (fread(buf, 1, 2, file) != 2)
    {
        return 0;
    }

    *ret = (buf[1] << 8) | buf[0];
    return TRUE;
}

/*
 * Reads the body of a "fmt " chunk of fmt_len bytes (its header has been
 * read) into wf and leaves the file at the start of the next chunk.
 * Handles WAVE_FORMAT_EXTENSIBLE.  Returns FALSE for formats we can't play:
 * we take 8, 16, 24 and 32 bit integer PCM and 32 and 64 bit float.
 */
static gboolean read_fmt_chunk(WaveFile* wf, unsigned long fmt_len)
{
    unsigned long used = 16;
    off_t         skip;
    guint16       tag;
    gboolean      ok;

    if (fmt_len < 16 ||
        !read_le_short(wf->file, &wf->format_tag) ||
        !read_le_short(wf->file, &wf->channels) ||
        !read_le_long(wf->file, &wf->samples_per_sec) ||
        !read_le_long(wf->file, &wf->avg_bytes_per_sec) ||
        !read_le_short(wf->file, &wf->block_align) ||
        !read_le_short(wf->file, &wf->bits_per_sample))
    {
        return FALSE;
    }

    tag = (guint16) wf->format_tag;

    if (tag == WAVE_FORMAT_EXTENSIBLE)
    {
        /* cbSize, wValidBitsPerSample, dwChannelMask, SubFormat GUID.
         * Valid bits are left-aligned in bits_per_sample, so they can be
         * ignored. */
        guint8 ext[24];

        if (fmt_len < 40 || fread(ext, 1, sizeof(ext), wf->file) != sizeof(ext))
        {
            return FALSE;
        }

        used           = 40;
        tag            = extensible_format_tag(ext + 8);
        wf->format_tag = tag;
    }

    switch (tag)
    {
    case WAVE_FORMAT_PCM:
        ok = wf->bits_per_sample == 8 || wf->bits_per_sample == 16 ||
             wf->bits_per_sample == 24 || wf->bits_per_sample == 32;
        break;
    case WAVE_FORMAT_IEEE_FLOAT:
        ok = wf->bits_per_sample == 32 || wf->bits_per_sample == 64;
        break;
    default:
        ok = FALSE;
        break;
    }

    if (!ok || wf->channels <= 0 || wf->samples_per_sec <= 0 ||
        wf->avg_bytes_per_sec <= 0)
    {
        return FALSE;
    }

    wf->frame_size = wf->channels * (wf->bits_per_sample / 8);

    /*
     * Pass the file's own bit size: 8 and 16-bit and 32-bit integer
     * PCM as they are; 24-bit PCM as 32 bit with the low byte 0; float
     * rounded to 24 bit in the same way.  The last two are converted
     * by play_loop() (wf->convert).
     */
    wf->convert = FALSE;

    if (tag == WAVE_FORMAT_PCM && wf->bits_per_sample == 8)
    {
        wf->out_fmt = FMT_U8;
    }
    else if (tag == WAVE_FORMAT_PCM && wf->bits_per_sample == 16)
    {
        wf->out_fmt = FMT_S16_LE;
    }
    else if (tag == WAVE_FORMAT_PCM && wf->bits_per_sample == 32)
    {
        wf->out_fmt = FMT_S32_LE;
    }
    else
    {
        wf->out_fmt = FMT_S32_NE;
        wf->convert = TRUE;
    }

    skip = fmt_len - used + (fmt_len % 2);

    if (skip && fseeko(wf->file, skip, SEEK_CUR) != 0)
    {
        return FALSE;
    }

    return TRUE;
}

/* Song length in ms; computed in 64 bit so that it isn't cut to whole seconds */
static int wav_length_ms(WaveFile* wf, unsigned long data_len)
{
    guint64 rate = (guint64) wf->samples_per_sec * wf->frame_size;

    return (int) ((guint64) data_len * 1000 / rate);
}

/*
 * Converts num_samples little-endian 24-bit integer or 32/64-bit float
 * samples to native 32 bit with 24 bits used (low byte 0).  Float is
 * rounded to 24 bit and clipped.  Returns the number of output bytes.
 */
static int convert_to_s32(const guint8* in, gint32* out, int num_samples,
                          guint16 format_tag, int bits)
{
    int bytes = bits / 8;
    int i;

    for (i = 0; i < num_samples; i++, in += bytes)
    {
        if (format_tag == WAVE_FORMAT_IEEE_FLOAT)
        {
            double v;

            if (bits == 32)
            {
                union {
                    guint32 i;
                    float   f;
                }
                u;

                u.i = in[0] | (in[1] << 8) | (in[2] << 16) | ((guint32) in[3] << 24);
                v   = u.f;
            }
            else
            {
                union {
                    guint64 i;
                    double  d;
                }
                    u;
                int j;

                u.i = 0;

                for (j = 7; j >= 0; j--)
                {
                    u.i = (u.i << 8) | in[j];
                }

                v = u.d;
            }

            v *= 8388608.0;             /* 2^23: 24-bit full scale */

            if (v != v)                 /* NaN */
            {
                out[i] = 0;
            }
            else if (v >= 8388607.0)
            {
                out[i] = 8388607 * 256;
            }
            else if (v <= -8388608.0)
            {
                out[i] = -8388608 * 256;
            }
            else
            {
                out[i] = (gint32) (v < 0 ? v - 0.5 : v + 0.5) * 256;
            }
        }
        else
        {
            /* 24-bit PCM: the three bytes on top, low byte 0 */
            out[i] = (gint32) ((guint32) in[2] << 24 | (guint32) in[1] << 16 |
                               (guint32) in[0] << 8);
        }
    }

    return num_samples * 4;
}

static void* play_loop(void* arg)
{
    (void) arg;
    char*    data, * out;
    size_t   bytes;
    long     blk_size, rate;
    int      actual_read, out_len;
    gboolean convert = wav_file->convert;

    blk_size = 512 * wav_file->frame_size;
    rate     = wav_file->samples_per_sec * wav_file->frame_size;
    data     = g_malloc(blk_size);
    out      = convert ? g_malloc(512 * wav_file->channels * 4) : data;

    while (wav_file->going)
    {
        if (!wav_file->eof)
        {
            bytes = blk_size;

            if (wav_file->length - wav_file->position < bytes)
            {
                bytes = wav_file->length - wav_file->position;
            }

            if (bytes > 0)
            {
                actual_read = fread(data, 1, bytes, wav_file->file);

                if (actual_read == 0)
                {
                    wav_file->eof = 1;
                    wav_ip.output->buffer_free();
                    wav_ip.output->buffer_free();
                }
                else
                {
                    out_len = actual_read;

                    if (convert)
                    {
                        /* whole frames only; a partial last frame is dropped */
                        out_len = convert_to_s32((guint8*) data, (gint32*) out,
                                                 actual_read / wav_file->frame_size * wav_file->channels,
                                                 (guint16) wav_file->format_tag,
                                                 wav_file->bits_per_sample);
                    }

                    if (out_len > 0)
                    {
                        wav_ip.add_vis_pcm(wav_ip.output->written_time(),
                                           wav_file->out_fmt,
                                           wav_file->channels,
                                           out_len,
                                           out);

                        while (wav_ip.output->buffer_free() < out_len && wav_file->going && wav_file->seek_to == -1)
                        {
                            xmms_usleep(10000);
                        }

                        if (wav_file->going && wav_file->seek_to == -1)
                        {
                            wav_ip.output->write_audio(out, out_len);
                        }
                    }

                    wav_file->position += actual_read;
                }
            }
            else
            {
                wav_file->eof = TRUE;
                wav_ip.output->buffer_free();
                wav_ip.output->buffer_free();
                xmms_usleep(10000);
            }
        }
        else
        {
            xmms_usleep(10000);
        }

        if (wav_file->seek_to != -1)
        {
            wav_file->position = wav_file->seek_to * rate;
            fseeko(wav_file->file, wav_file->position + wav_file->data_offset, SEEK_SET);
            wav_ip.output->flush(wav_file->seek_to * 1000);
            wav_file->seek_to = -1;
        }
    }

    if (convert)
    {
        g_free(out);
    }

    g_free(data);
    fclose(wav_file->file);
    pthread_exit(NULL);
}

static void play_file(char* filename)
{
    char   magic[4], * name;
    off_t  filelen;
    size_t len;
    long   rate;

    audio_error = FALSE;

    wav_file    = g_malloc0(sizeof(WaveFile));

    if ((wav_file->file = fopen(filename, "rb")))
    {
        len = fread(magic, 1, 4, wav_file->file);

        if (len != 4 || strncmp(magic, "RIFF", 4))
        {
            fclose(wav_file->file);
            g_free(wav_file);
            wav_file = NULL;
            return;
        }

        read_le_off_t(wav_file->file, &filelen);
        len = fread(magic, 1, 4, wav_file->file);

        if (len != 4 || strncmp(magic, "WAVE", 4))
        {
            fclose(wav_file->file);
            g_free(wav_file);
            wav_file = NULL;
            return;
        }

        for (;;)
        {
            len = fread(magic, 1, 4, wav_file->file);

            if (len != 4 || !read_le_off_t(wav_file->file, &filelen))
            {
                fclose(wav_file->file);
                g_free(wav_file);
                wav_file = NULL;
                return;
            }

            if (!strncmp("fmt ", magic, 4))
            {
                break;
            }

            fseeko(wav_file->file, filelen + (filelen % 2), SEEK_CUR);
        }

        if (!read_fmt_chunk(wav_file, filelen))
        {
            fclose(wav_file->file);
            g_free(wav_file);
            wav_file = NULL;
            return;
        }

        for (;;)
        {
            len = fread(magic, 4, 1, wav_file->file);

            if (len != 1 || !read_le_off_t(wav_file->file, &filelen))
            {
                fclose(wav_file->file);
                g_free(wav_file);
                wav_file = NULL;
                return;
            }

            if (!strncmp("data", magic, 4))
            {
                break;
            }

            fseeko(wav_file->file, filelen + (filelen % 2), SEEK_CUR);
        }

        wav_file->data_offset = ftello(wav_file->file);
        wav_file->length      = filelen;

        wav_file->position    = 0;
        wav_file->going       = 1;

        if (wav_ip.output->open_audio(wav_file->out_fmt,
                                      wav_file->samples_per_sec,
                                      wav_file->channels) == 0)
        {
            audio_error = TRUE;
            fclose(wav_file->file);
            g_free(wav_file);
            wav_file = NULL;
            return;
        }

        name = get_title(filename);
        rate = wav_file->samples_per_sec * wav_file->frame_size;
        wav_ip.set_info(name, wav_length_ms(wav_file, wav_file->length), 8 * rate,
                        wav_file->samples_per_sec, wav_file->channels);
        g_free(name);
        wav_file->seek_to = -1;
        pthread_create(&decode_thread, NULL, play_loop, NULL);
    }
    else
    {
        g_free(wav_file);
        wav_file = NULL;
        return;
    }
}

static void stop(void)
{
    if (wav_file && wav_file->going)
    {
        wav_file->going = 0;
        pthread_join(decode_thread, NULL);
        wav_ip.output->close_audio();
        g_free(wav_file);
        wav_file = NULL;
    }
}

static void wav_pause(short p)
{
    wav_ip.output->pause(p);
}

static void seek(int time)
{
    wav_file->seek_to = time;

    wav_file->eof     = FALSE;

    while (wav_file->seek_to != -1)
    {
        xmms_usleep(10000);
    }
}

static int get_time(void)
{
    if (audio_error)
    {
        return -2;
    }

    if (!wav_file)
    {
        return -1;
    }

    if (!wav_file->going || (wav_file->eof && !wav_ip.output->buffer_playing()))
    {
        return -1;
    }
    else
    {
        return wav_ip.output->output_time();
    }
}

static void get_song_info(char* filename, char** title, int* length)
{
    char      magic[4];
    off_t     filelen;
    size_t    len;
    WaveFile* wav_file;

    wav_file = g_malloc(sizeof(WaveFile));
    memset(wav_file, 0, sizeof(WaveFile));

    if (!(wav_file->file = fopen(filename, "rb")))
    {
        g_free(wav_file);
        return;
    }

    len = fread(magic, 1, 4, wav_file->file);

    if (len != 4 || strncmp(magic, "RIFF", 4))
    {
        fclose(wav_file->file);
        g_free(wav_file);
        wav_file = NULL;
        return;
    }

    read_le_off_t(wav_file->file, &filelen);
    len = fread(magic, 1, 4, wav_file->file);

    if (len != 4 || strncmp(magic, "WAVE", 4))
    {
        fclose(wav_file->file);
        g_free(wav_file);
        wav_file = NULL;
        return;
    }

    for (;;)
    {
        len = fread(magic, 1, 4, wav_file->file);

        if (len != 4 || !read_le_off_t(wav_file->file, &filelen))
        {
            fclose(wav_file->file);
            g_free(wav_file);
            wav_file = NULL;
            return;
        }

        if (!strncmp("fmt ", magic, 4))
        {
            break;
        }

        fseeko(wav_file->file, filelen + (filelen % 2), SEEK_CUR);
    }

    if (!read_fmt_chunk(wav_file, filelen))
    {
        fclose(wav_file->file);
        g_free(wav_file);
        wav_file = NULL;
        return;
    }

    for (;;)
    {
        len = fread(magic, 4, 1, wav_file->file);

        if (len != 1 || !read_le_off_t(wav_file->file, &filelen))
        {
            fclose(wav_file->file);
            g_free(wav_file);
            wav_file = NULL;
            return;
        }

        if (!strncmp("data", magic, 4))
        {
            break;
        }

        fseeko(wav_file->file, filelen + (filelen % 2), SEEK_CUR);
    }

    (*length) = wav_length_ms(wav_file, filelen);
    (*title)  = get_title(filename);

    fclose(wav_file->file);
    g_free(wav_file);
    wav_file = NULL;
}
