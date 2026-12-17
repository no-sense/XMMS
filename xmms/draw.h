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
#ifndef XMMS_DRAW_H
#define XMMS_DRAW_H

/*
 * Small drawing layer used by the skinned windows.  It replaces the
 * GTK+ 1.2 cairo_surface_t/XmmsGC/GdkImage primitives with cairo image
 * surfaces.  All skinned windows keep a backing surface at 1x size;
 * double size mode is handled by scaling when the window is painted.
 */

#include <gtk/gtk.h>

typedef struct
{
    gdouble r, g, b;
} XmmsGC;

XmmsGC*          xmms_gc_new(void);
void             xmms_gc_free(XmmsGC* gc);
void             xmms_gc_set_foreground(XmmsGC* gc, const GdkColor* color);
void             xmms_gc_set_rgb(XmmsGC* gc, guint32 rgb);

cairo_surface_t* xmms_pixmap_new(gint width, gint height);
cairo_surface_t* xmms_pixmap_new_from_xpm(gchar** xpm);
cairo_surface_t* xmms_pixmap_new_from_rgb(const guchar* rgb, gint width, gint height, gint rowstride);
void             xmms_pixmap_get_size(cairo_surface_t* pixmap, gint* width, gint* height);
guint32          xmms_pixmap_get_pixel(cairo_surface_t* pixmap, gint x, gint y);

void             xmms_draw_pixmap(cairo_surface_t* dest, XmmsGC* gc, cairo_surface_t* src,
                                  gint xsrc, gint ysrc, gint xdest, gint ydest,
                                  gint width, gint height);
void xmms_draw_rectangle(cairo_surface_t* dest, XmmsGC* gc, gboolean filled,
                         gint x, gint y, gint width, gint height);
void xmms_draw_point(cairo_surface_t* dest, XmmsGC* gc, gint x, gint y);
void xmms_draw_indexed_image(cairo_surface_t* dest, gint x, gint y,
                             gint width, gint height, const guchar* data,
                             gint rowstride, const guint32* cmap);

void xmms_window_get_size(GtkWidget* window, gint* width, gint* height);

/* Text, drawn with Pango */
gchar*       xmms_text_to_utf8(const gchar* text);
PangoLayout* xmms_text_layout(PangoFontDescription* font, const gchar* text);
gint         xmms_text_width(PangoFontDescription* font, const gchar* text);
void         xmms_font_metrics(PangoFontDescription* font, gint* ascent, gint* descent);
void         xmms_draw_text(cairo_surface_t* dest, XmmsGC* gc, PangoFontDescription* font,
                            gint x, gint y, const gchar* text);

/* Paint a 1x backing surface onto a window, scaled if doublesize */
void xmms_paint_surface(cairo_t* cr, cairo_surface_t* surface, gboolean doublesize);
/* Invalidate a region (in 1x coordinates) of a skinned window */
void xmms_window_invalidate(GtkWidget* window, gint x, gint y, gint width, gint height, gboolean doublesize);

/* Build a window shape from a 1-bit mask drawn on a surface */
cairo_region_t* xmms_region_from_polygons(gint width, gint height, gboolean doublesize,
                                          GArray* num_points, GArray* points);
cairo_region_t* xmms_region_rectangle(gint width, gint height);

#endif
