/*
 *  Copyright 2000,2001 Haavard Kvaalen <havardk@sol.no>
 *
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <glib.h>
#include <math.h>
#include <ctype.h>
#include "config.h"
#include "xmms/plugin.h"
#include "xmms/i18n.h"
#include "libxmms/util.h"

#define MIN_FREQ     20
#define MAX_FREQ     20000
#define OUTPUT_FREQ  44100
#define NYQUIST_FREQ (OUTPUT_FREQ / 2.0)

#ifndef PI
#define PI 3.14159265358979323846
#endif

static InputPlugin tone_ip;

static gboolean    going;
static gboolean    audio_error;
static pthread_t   play_thread;

typedef enum {
    SINE = 0, /* must be 0, 1, 2,....NUM_WAVEFORMS */
    TRIANGLE,
    SAWTOOTH,
    SQUARE,
    NOISE,
    NUM_WAVEFORMS
} WaveForm;

const gchar  WaveID[] = {
    's', /* Sine */
    't', /* Triangle */
    'w', /* Sawtooth */
    'q', /* Square */
    'n', /* Noise */
};

const gchar* WaveStr[] = {
    N_("Sine"),
    N_("Triangle"),
    N_("Sawtooth"),
    N_("Square"),
    N_("Noise")
};

typedef struct {
    WaveForm type;
    double   frequency;
} Tone;

static void tone_about(void)
{
    static GtkWidget* box;
    box = xmms_show_message(
        _("About Tone Generator"),
        /* I18N: UTF-8 Translation: "Haavard Kvaalen" -> "H\303\245vard Kv\303\245len" */
        _("Sine tone generator by Haavard Kvaalen <havardk@xmms.org>\n"
          "Modified by Eric Koldeweij <eric@no-sense.net>\n\n"
          "Modified by Daniel J. Peng <danielpeng@bigfoot.com>\n\n"
          "To use it, add a URL: tone://x:frequency1;x:frequency2;frequency3;...\n"
          "where x is 's' for a sine wave, 't' for a triangle wave\n"
          "'w' for a sawtooth wave, 'q' for a square wave, and 'n' for noise\n"
          "if type not specified (e.g. tone://frequency) sine is used.\n"
          "When using n: the frequency is ignored and can be omitted\n"
          "example: tone://q:2000;2005 to play a 2000Hz square wave and a 2005Hz sine wave"),
        _("Ok"), FALSE, NULL, NULL);
    g_signal_connect(G_OBJECT(box), "destroy",
                     G_CALLBACK(gtk_widget_destroyed), &box);
}

static int tone_is_our_file(char* filename)
{
    if (!strncmp(filename, "tone://", 7))
    {
        return TRUE;
    }

    return FALSE;
}

#define BUF_SAMPLES 512
#define BUF_BYTES   BUF_SAMPLES* 2

static void* play_loop(void* arg)
{
    GArray* tones = arg;
    gint16  data[BUF_SAMPLES];
    guint   i;
    struct {
        WaveForm     type;
        double       frequency;
        double       wd;
        unsigned int period, t;
        int          nharm;
    }
    * tone;

    tone = g_malloc(tones->len * sizeof(*tone));

    for (i = 0; i < tones->len; i++)
    {
        Tone t = g_array_index(tones, Tone, i);

        tone[i].type      = t.type;
        tone[i].frequency = t.frequency;
        tone[i].wd        = t.frequency / OUTPUT_FREQ;
        tone[i].period    = (G_MAXINT * 2U / OUTPUT_FREQ) *
                            (OUTPUT_FREQ / t.frequency);
        tone[i].t         = 0;
        tone[i].nharm     = ceil(NYQUIST_FREQ / t.frequency) - 1;
    }

    while (going)
    {
        for (i = 0; i < BUF_SAMPLES; i++)
        {
            guint  j;
            double sum_waves, int_part, frac_part;

            for (sum_waves = 0, j = 0; j < tones->len; j++)
            {
                int    k;
                double s = 0;
                frac_part = modf(tone[j].wd * tone[j].t, &int_part);

                switch (tone[j].type)
                {
                case SINE:
                    s = sin(2 * PI * tone[j].wd * tone[j].t);
                    break;
                case TRIANGLE:
                {
                    double x    = 2.0 * PI * frac_part;
                    double c    = -2.0 * cos(2.0 * x);
                    double cur  = sin(x);
                    double prev = cur;

                    for (k = 1; k <= tone[j].nharm; k += 2)
                    {
                        double next = c * cur - prev;
                        s   += cur / ((double)k * k);
                        prev = cur;
                        cur  = next;
                    }

                    s = s * 8 / (PI * PI);
                    break;
                }
                case SAWTOOTH:
                {
                    double x    = 2.0 * PI * frac_part;
                    double c    = -2.0 * cos(x);
                    double prev = 0;
                    double cur  = sin(x);

                    for (k = 1; k <= tone[j].nharm; k++)
                    {
                        double next = c * cur - prev;
                        s   += cur * 1 / k;
                        prev = cur;
                        cur  = next;
                    }

                    s = (s * 2 / PI) / 1.17;
                    break;
                }
                case SQUARE:
                {
                    double x    = 2.0 * PI * frac_part;
                    double c    = 2.0 * cos(2.0 * x);
                    double cur  = sin(x);
                    double prev = -cur;

                    for (k = 1; k <= tone[j].nharm; k += 2)
                    {
                        double next = c * cur - prev;
                        s   += cur * 1 / k;
                        prev = cur;
                        cur  = next;
                    }

                    /* scale down to make RMS about as loud as sine */
                    s = s * 0.9;
                    break;
                }
                case NOISE:
                    s = (((double)random() / 1073741823.5) - 1);
                    break;
                default:
                    break;
                }

                sum_waves += s;

                if (tone[j].t > tone[j].period)
                {
                    tone[j].t -= tone[j].period;
                }

                tone[j].t++;
            }

            sum_waves = CLAMP(sum_waves / tones->len, -1, 1);

            data[i]   = rint(((1 << 15) - 1) * sum_waves);
        }

        tone_ip.add_vis_pcm(tone_ip.output->written_time(),
                            FMT_S16_NE, 1, BUF_BYTES, data);

        while (tone_ip.output->buffer_free() < BUF_BYTES && going)
        {
            xmms_usleep(30000);
        }

        if (going)
        {
            tone_ip.output->write_audio(data, BUF_BYTES);
        }
    }

    g_array_free(tones, TRUE);
    g_free(tone);

    /* Make sure the output plugin stops prebuffering */
    tone_ip.output->buffer_free();
    tone_ip.output->buffer_free();

    pthread_exit(NULL);
}

static GArray* tone_filename_parse(const char* filename)
{
    GArray* tones = g_array_new(FALSE, FALSE, sizeof(Tone));
    Tone    tone;
    char**  strings, ** ptr;

    if (strncmp(filename, "tone://", 7))
    {
        return NULL;
    }

    filename += 7;
    strings   = g_strsplit(filename, ";", 100);

    for (ptr = strings; *ptr != NULL; ptr++)
    {
        char* field = *ptr;

        /* empty field, skip */
        if (!*field)
        {
            continue;
        }

        tone.type = SINE;

        if (isalpha((unsigned char)*field) &&
            strlen(field) >= 2 && field[1] == ':')
        {
            int i;

            for (i = 0; i < NUM_WAVEFORMS; i++)
            {
                if (tolower((unsigned char)*field) == WaveID[i])
                {
                    tone.type = i;
                    break;
                }
            }

            if (i == NUM_WAVEFORMS)
            {
                continue;
            }

            field += 2;
        }

        tone.frequency = 0;

        if (tone.type != NOISE)
        {
            tone.frequency = strtod(field, NULL);
        }

        if (tone.type == NOISE ||
            (tone.frequency >= MIN_FREQ && tone.frequency <= MAX_FREQ))
        {
            g_array_append_val(tones, tone);
        }
    }

    g_strfreev(strings);

    if (tones->len == 0)
    {
        g_array_free(tones, TRUE);
        tones = NULL;
    }

    return tones;
}

static char* tone_title(char* filename)
{
    GArray* tones;
    Tone    tone;
    char*   title;
    guint   i;

    tones = tone_filename_parse(filename);

    if (tones == NULL)
    {
        return NULL;
    }

    tone = g_array_index(tones, Tone, 0);

    if (tone.type == NOISE)
    {
        title = g_strdup_printf("%s %s", _("Tone Generator: "),
                                _(WaveStr[tone.type]));
    }
    else
    {
        title = g_strdup_printf("%s %.1f Hz %s", _("Tone Generator: "),
                                tone.frequency,
                                _(WaveStr[tone.type]));
    }

    for (i = 1; i < tones->len; i++)
    {
        char* old_title;
        old_title = title;
        tone      = g_array_index(tones, Tone, i);

        if (tone.type == NOISE)
        {
            title = g_strdup_printf("%s; %s", old_title,
                                    _(WaveStr[tone.type]));
        }
        else
        {
            title = g_strdup_printf("%s;%.1f Hz %s", old_title,
                                    tone.frequency,
                                    _(WaveStr[tone.type]));
        }

        g_free(old_title);
    }

    g_array_free(tones, TRUE);

    return title;
}

static void tone_play(char* filename)
{
    GArray* tones;
    char*   name;

    tones = tone_filename_parse(filename);

    if (tones == NULL)
    {
        return;
    }

    going       = TRUE;
    audio_error = FALSE;

    if (tone_ip.output->open_audio(FMT_S16_NE, OUTPUT_FREQ, 1) == 0)
    {
        audio_error = TRUE;
        going       = FALSE;
        return;
    }

    name = tone_title(filename);
    tone_ip.set_info(name, -1, 16 * OUTPUT_FREQ, OUTPUT_FREQ, 1);
    g_free(name);
    pthread_create(&play_thread, NULL, play_loop, tones);
}

static void tone_stop(void)
{
    if (going)
    {
        going = FALSE;
        pthread_join(play_thread, NULL);
        tone_ip.output->close_audio();
    }
}

static void tone_pause(short paused)
{
    tone_ip.output->pause(paused);
}

static int tone_get_time(void)
{
    if (audio_error)
    {
        return -2;
    }

    if (!going && !tone_ip.output->buffer_playing())
    {
        return -1;
    }

    return tone_ip.output->output_time();
}

static void tone_song_info(char* filename, char** title, int* length)
{
    *length = -1;
    *title  = tone_title(filename);
}

static InputPlugin tone_ip =
{
    NULL,
    NULL,
    NULL,     /* Description */
    NULL,
    tone_about,
    NULL,
    tone_is_our_file,
    NULL,
    tone_play,
    tone_stop,
    tone_pause,
    NULL,
    NULL,
    tone_get_time,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    tone_song_info,
    NULL,
    NULL
};

InputPlugin* get_iplugin_info(void)
{
    tone_ip.description = g_strdup_printf(_("Tone Generator %s"), VERSION);
    return &tone_ip;
}
