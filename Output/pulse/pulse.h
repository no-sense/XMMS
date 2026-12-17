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
#ifndef XMMS_PULSE_H
#define XMMS_PULSE_H

#include "config.h"

#include <gtk/gtk.h>
#include <pulse/pulseaudio.h>

#include "xmms/i18n.h"
#include "xmms/plugin.h"
#include "libxmms/configfile.h"
#include "libxmms/util.h"

typedef struct
{
    gchar* server;              /* NULL or "" for the default server */
    gchar* sink;                /* NULL or "" for the default sink */
    gint   buffer_time;         /* target buffer length in ms */
}
PulseConfig;

extern PulseConfig  pulse_cfg;
extern OutputPlugin pulse_op;

/* pulse.c */
void pulse_init(void);
void pulse_about(void);
void pulse_configure(void);
void pulse_save_config(void);

/* audio.c */
void   pulse_get_volume(int* l, int* r);
void   pulse_set_volume(int l, int r);
int    pulse_open(AFormat fmt, int rate, int nch);
void   pulse_write(void* ptr, int length);
void   pulse_close(void);
void   pulse_flush(int time);
void   pulse_pause(short p);
int    pulse_free(void);
int    pulse_playing(void);
int    pulse_get_output_time(void);
int    pulse_get_written_time(void);
GList* pulse_get_sinks(const gchar* server, GList** descriptions);
void   pulse_set_config(gchar* server, gchar* sink, gint buffer_time);

#endif
