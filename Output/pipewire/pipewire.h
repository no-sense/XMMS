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
#ifndef XMMS_PIPEWIRE_H
#define XMMS_PIPEWIRE_H

#include "config.h"

#include <gtk/gtk.h>
#include <pipewire/pipewire.h>

#include "xmms/i18n.h"
#include "xmms/plugin.h"
#include "libxmms/configfile.h"
#include "libxmms/util.h"

typedef struct
{
    gchar* target;              /* node name of the sink, NULL or "" for the default */
    gint   buffer_time;         /* XMMS side buffer length in ms */
}
PipeWireConfig;

extern PipeWireConfig pipewire_cfg;
extern OutputPlugin   pipewire_op;

/* pipewire.c */
void pipewire_init(void);
void pipewire_about(void);
void pipewire_configure(void);
void pipewire_save_config(void);

/* audio.c */
void   pipewire_get_volume(int* l, int* r);
void   pipewire_set_volume(int l, int r);
int    pipewire_open(AFormat fmt, int rate, int nch);
void   pipewire_write(void* ptr, int length);
void   pipewire_close(void);
void   pipewire_flush(int time);
void   pipewire_pause(short p);
int    pipewire_free(void);
int    pipewire_playing(void);
int    pipewire_get_output_time(void);
int    pipewire_get_written_time(void);
GList* pipewire_get_sinks(GList** descriptions);

#endif
