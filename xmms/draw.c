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
#include "draw.h"
#include <string.h>

XmmsGC* xmms_gc_new(void)
{
    return g_new0(XmmsGC, 1);
}

void xmms_gc_free(XmmsGC* gc)
{
    g_free(gc);
}

void xmms_gc_set_foreground(XmmsGC* gc, const GdkColor* color)
{
    gc->r = color->red / 65535.0;
    gc->g = color->green / 65535.0;
    gc->b = color->blue / 65535.0;
}

void xmms_gc_set_rgb(XmmsGC* gc, guint32 rgb)
{
    gc->r = ((rgb >> 16) & 0xff) / 255.0;
    gc->g = ((rgb >> 8) & 0xff) / 255.0;
    gc->b = (rgb & 0xff) / 255.0;
}

cairo_surface_t* xmms_pixmap_new(gint width, gint height)
{
    cairo_surface_t* surface;
    cairo_t*         cr;

    surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, width, height);
    /* Start out black, like a fresh X pixmap usually was */
    cr      = cairo_create(surface);
    cairo_set_source_rgb(cr, 0, 0, 0);
    cairo_paint(cr);
    cairo_destroy(cr);
    return surface;
}

static cairo_surface_t* pixmap_from_pixbuf(GdkPixbuf* pixbuf)
{
    cairo_surface_t* surface;
    cairo_t*         cr;

    surface = xmms_pixmap_new(gdk_pixbuf_get_width(pixbuf),
                              gdk_pixbuf_get_height(pixbuf));
    cr      = cairo_create(surface);
    gdk_cairo_set_source_pixbuf(cr, pixbuf, 0, 0);
    cairo_paint(cr);
    cairo_destroy(cr);
    return surface;
}

cairo_surface_t* xmms_pixmap_new_from_xpm(gchar** xpm)
{
    GdkPixbuf*       pixbuf;
    cairo_surface_t* surface;

    pixbuf = gdk_pixbuf_new_from_xpm_data((const char**) xpm);

    if (!pixbuf)
    {
        return NULL;
    }

    surface = pixmap_from_pixbuf(pixbuf);
    g_object_unref(pixbuf);
    return surface;
}

cairo_surface_t* xmms_pixmap_new_from_rgb(const guchar* rgb, gint width, gint height, gint rowstride)
{
    cairo_surface_t* surface;
    guchar*          data;
    gint             stride, x, y;

    surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, width, height);
    cairo_surface_flush(surface);
    data    = cairo_image_surface_get_data(surface);
    stride  = cairo_image_surface_get_stride(surface);

    for (y = 0; y < height; y++)
    {
        guint32*      dst = (guint32*) (data + y * stride);
        const guchar* src = rgb + y * rowstride;

        for (x = 0; x < width; x++, src += 3)
        {
            dst[x] = 0xff000000 | (src[0] << 16) | (src[1] << 8) | src[2];
        }
    }

    cairo_surface_mark_dirty(surface);
    return surface;
}

void xmms_pixmap_get_size(cairo_surface_t* pixmap, gint* width, gint* height)
{
    if (width)
    {
        *width = cairo_image_surface_get_width(pixmap);
    }

    if (height)
    {
        *height = cairo_image_surface_get_height(pixmap);
    }
}

guint32 xmms_pixmap_get_pixel(cairo_surface_t* pixmap, gint x, gint y)
{
    guchar* data;

    if (x < 0 || y < 0 ||
        x >= cairo_image_surface_get_width(pixmap) ||
        y >= cairo_image_surface_get_height(pixmap))
    {
        return 0;
    }

    cairo_surface_flush(pixmap);
    data = cairo_image_surface_get_data(pixmap);
    return ((guint32*) (data + y * cairo_image_surface_get_stride(pixmap)))[x] & 0xffffff;
}

void xmms_draw_pixmap(cairo_surface_t* dest, XmmsGC* gc, cairo_surface_t* src,
                      gint xsrc, gint ysrc, gint xdest, gint ydest,
                      gint width, gint height)
{
    (void) gc;
    cairo_t* cr;

    if (!dest || !src)
    {
        return;
    }

    if (width < 0)
    {
        width = cairo_image_surface_get_width(src) - xsrc;
    }

    if (height < 0)
    {
        height = cairo_image_surface_get_height(src) - ysrc;
    }

    cr = cairo_create(dest);
    cairo_rectangle(cr, xdest, ydest, width, height);
    cairo_clip(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_surface(cr, src, xdest - xsrc, ydest - ysrc);
    cairo_paint(cr);
    cairo_destroy(cr);
}

void xmms_draw_rectangle(cairo_surface_t* dest, XmmsGC* gc, gboolean filled,
                         gint x, gint y, gint width, gint height)
{
    cairo_t* cr;

    if (!dest)
    {
        return;
    }

    cr = cairo_create(dest);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
    cairo_set_source_rgb(cr, gc->r, gc->g, gc->b);

    if (filled)
    {
        cairo_rectangle(cr, x, y, width, height);
        cairo_fill(cr);
    }
    else
    {
        /* X11 outlines cover width + 1 by height + 1 pixels */
        cairo_set_line_width(cr, 1.0);
        cairo_rectangle(cr, x + 0.5, y + 0.5, width, height);
        cairo_stroke(cr);
    }

    cairo_destroy(cr);
}

void xmms_draw_point(cairo_surface_t* dest, XmmsGC* gc, gint x, gint y)
{
    xmms_draw_rectangle(dest, gc, TRUE, x, y, 1, 1);
}

void xmms_draw_indexed_image(cairo_surface_t* dest, gint x, gint y,
                             gint width, gint height, const guchar* data,
                             gint rowstride, const guint32* cmap)
{
    guchar* pixels;
    gint    stride, i, j, dw, dh;

    if (!dest)
    {
        return;
    }

    dw     = cairo_image_surface_get_width(dest);
    dh     = cairo_image_surface_get_height(dest);
    cairo_surface_flush(dest);
    pixels = cairo_image_surface_get_data(dest);
    stride = cairo_image_surface_get_stride(dest);

    for (j = 0; j < height; j++)
    {
        guint32* row;

        if (y + j < 0 || y + j >= dh)
        {
            continue;
        }

        row = (guint32*) (pixels + (y + j) * stride);

        for (i = 0; i < width; i++)
        {
            if (x + i < 0 || x + i >= dw)
            {
                continue;
            }

            row[x + i] = 0xff000000 | cmap[data[j * rowstride + i]];
        }
    }

    cairo_surface_mark_dirty_rectangle(dest, x, y, width, height);
}

void xmms_paint_surface(cairo_t* cr, cairo_surface_t* surface, gboolean doublesize)
{
    if (!surface)
    {
        return;
    }

    cairo_save(cr);

    if (doublesize)
    {
        cairo_scale(cr, 2.0, 2.0);
    }

    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_surface(cr, surface, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
    cairo_paint(cr);
    cairo_restore(cr);
}

void xmms_window_invalidate(GtkWidget* window, gint x, gint y, gint width, gint height, gboolean doublesize)
{
    if (!window || !gtk_widget_get_realized(window))
    {
        return;
    }

    if (doublesize)
    {
        gtk_widget_queue_draw_area(window, x * 2, y * 2, width * 2, height * 2);
    }
    else
    {
        gtk_widget_queue_draw_area(window, x, y, width, height);
    }
}

cairo_region_t* xmms_region_from_polygons(gint width, gint height, gboolean doublesize,
                                          GArray* num_points, GArray* points)
{
    cairo_surface_t* mask;
    cairo_region_t*  region;
    cairo_t*         cr;
    guint            i, offset = 0;
    gint             j, scale = doublesize ? 2 : 1;
    gboolean         created = FALSE;

    mask = cairo_image_surface_create(CAIRO_FORMAT_A1, width * scale, height * scale);
    cr   = cairo_create(mask);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
    cairo_set_source_rgba(cr, 0, 0, 0, 1);

    for (i = 0; i < num_points->len; i++)
    {
        gint n = g_array_index(num_points, gint, i);

        if (n <= 0 || points->len - offset < (guint) n * 2)
        {
            continue;
        }

        for (j = 0; j < n; j++)
        {
            gint px = g_array_index(points, gint, offset + j * 2) * scale;
            gint py = g_array_index(points, gint, offset + j * 2 + 1) * scale;

            if (j == 0)
            {
                cairo_move_to(cr, px, py);
            }
            else
            {
                cairo_line_to(cr, px, py);
            }
        }

        cairo_close_path(cr);
        /* Fill each polygon separately, like XFillPolygon did */
        cairo_fill(cr);
        offset += n * 2;
        created = TRUE;
    }

    cairo_destroy(cr);

    if (!created)
    {
        cairo_surface_destroy(mask);
        return xmms_region_rectangle(width * scale, height * scale);
    }

    region = gdk_cairo_region_create_from_surface(mask);
    cairo_surface_destroy(mask);
    return region;
}

cairo_region_t* xmms_region_rectangle(gint width, gint height)
{
    cairo_rectangle_int_t rect = {0, 0, width, height};

    return cairo_region_create_rectangle(&rect);
}

/*
 * Pango needs UTF-8.  Titles and tags may be in the locale's
 * encoding (or Latin-1), so convert when needed.
 */
gchar* xmms_text_to_utf8(const gchar* text)
{
    gchar* ret;

    if (!text)
    {
        return g_strdup("");
    }

    if (g_utf8_validate(text, -1, NULL))
    {
        return g_strdup(text);
    }

    if ((ret = g_locale_to_utf8(text, -1, NULL, NULL, NULL)) != NULL)
    {
        return ret;
    }

    if ((ret = g_convert(text, -1, "UTF-8", "ISO-8859-1", NULL, NULL, NULL)) != NULL)
    {
        return ret;
    }

    return g_utf8_make_valid(text, -1);
}

static PangoContext* xmms_pango_context(void)
{
    static PangoContext* context;

    if (!context)
    {
        cairo_font_options_t* options = cairo_font_options_create();

        context = pango_font_map_create_context(pango_cairo_font_map_get_default());
        /* Keep text crisp on the pixel-exact skinned windows */
        cairo_font_options_set_hint_style(options, CAIRO_HINT_STYLE_FULL);
        cairo_font_options_set_hint_metrics(options, CAIRO_HINT_METRICS_ON);
        pango_cairo_context_set_font_options(context, options);
        cairo_font_options_destroy(options);
    }

    return context;
}

PangoLayout* xmms_text_layout(PangoFontDescription* font, const gchar* text)
{
    PangoLayout* layout = pango_layout_new(xmms_pango_context());
    gchar*       utf8   = xmms_text_to_utf8(text);

    pango_layout_set_font_description(layout, font);
    pango_layout_set_text(layout, utf8, -1);
    g_free(utf8);
    return layout;
}

gint xmms_text_width(PangoFontDescription* font, const gchar* text)
{
    PangoLayout* layout = xmms_text_layout(font, text);
    gint         width;

    pango_layout_get_pixel_size(layout, &width, NULL);
    g_object_unref(layout);
    return width;
}

void xmms_font_metrics(PangoFontDescription* font, gint* ascent, gint* descent)
{
    PangoFontMetrics* metrics;

    metrics = pango_context_get_metrics(xmms_pango_context(), font, NULL);

    if (ascent)
    {
        *ascent = PANGO_PIXELS_CEIL(pango_font_metrics_get_ascent(metrics));
    }

    if (descent)
    {
        *descent = PANGO_PIXELS_CEIL(pango_font_metrics_get_descent(metrics));
    }

    pango_font_metrics_unref(metrics);
}

/* Draw 'text' with its top left corner at (x,y) */
void xmms_draw_text(cairo_surface_t* dest, XmmsGC* gc, PangoFontDescription* font,
                    gint x, gint y, const gchar* text)
{
    PangoLayout* layout;
    cairo_t*     cr;

    if (!dest)
    {
        return;
    }

    cr     = cairo_create(dest);
    layout = xmms_text_layout(font, text);
    cairo_set_source_rgb(cr, gc->r, gc->g, gc->b);
    cairo_move_to(cr, x, y);
    pango_cairo_show_layout(cr, layout);
    g_object_unref(layout);
    cairo_destroy(cr);
}

void xmms_window_get_size(GtkWidget* window, gint* width, gint* height)
{
    GdkWindow* w = gtk_widget_get_window(window);

    if (!w)
    {
        gtk_widget_get_size_request(window, width, height);
        return;
    }

    if (width)
    {
        *width = gdk_window_get_width(w);
    }

    if (height)
    {
        *height = gdk_window_get_height(w);
    }
}
