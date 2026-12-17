/*  XMMS - Cross-platform multimedia player
 *  Copyright (C) 1998-2003  Peter Alm, Mikael Alm, Olle Hallnas,
 *                           Thomas Nilsson and 4Front Technologies
 *  Copyright (C) 1999-2004  Haavard Kvaalen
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
 *
 */

#include "xmms.h"

void hint_set_skip_winlist(GtkWidget* window)
{
    gtk_window_set_skip_taskbar_hint(GTK_WINDOW(window), TRUE);
    gtk_window_set_skip_pager_hint(GTK_WINDOW(window), TRUE);
}

void hint_set_always(gboolean always)
{
    gtk_window_set_keep_above(GTK_WINDOW(mainwin), always);
    gtk_window_set_keep_above(GTK_WINDOW(equalizerwin), always);
    gtk_window_set_keep_above(GTK_WINDOW(playlistwin), always);
}

gboolean hint_always_on_top_available(void)
{
    GdkScreen* screen = gdk_screen_get_default();
    return gdk_x11_screen_supports_net_wm_hint(screen, gdk_atom_intern("_NET_WM_STATE_ABOVE", FALSE));
}

static void set_sticky(GtkWidget* window, gboolean sticky)
{
    if (sticky)
    {
        gtk_window_stick(GTK_WINDOW(window));
    }
    else
    {
        gtk_window_unstick(GTK_WINDOW(window));
    }
}

void hint_set_sticky(gboolean sticky)
{
    set_sticky(mainwin, sticky);
    set_sticky(equalizerwin, sticky);
    set_sticky(playlistwin, sticky);
}
