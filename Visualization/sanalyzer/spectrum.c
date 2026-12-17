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
#include "config.h"

#include <gtk/gtk.h>
#include <math.h>

#include "xmms/plugin.h"
#include "libxmms/util.h"
#include "xmms_logo.xpm"
#include "xmms/i18n.h"

#define NUM_BANDS 16

static GtkWidget*       window = NULL, * area;
static GdkPixbuf*       bg_pixbuf = NULL;
static cairo_surface_t* draw_pixmap = NULL, * bar = NULL;
static gboolean         show_draw = FALSE;
static gint16           bar_heights[NUM_BANDS];
static gint             timeout_tag;
static gdouble          scale;

static void sanalyzer_init(void);
static void sanalyzer_cleanup(void);
static void sanalyzer_playback_start(void);
static void sanalyzer_playback_stop(void);
static void sanalyzer_render_freq(gint16 data[2][256]);

VisPlugin sanalyzer_vp =
{
    NULL,
    NULL,
    0,
    NULL,                     /* Description */
    0,
    1,
    sanalyzer_init,           /* init */
    sanalyzer_cleanup,        /* cleanup */
    NULL,                     /* about */
    NULL,                     /* configure */
    NULL,                     /* disable_plugin */
    sanalyzer_playback_start, /* playback_start */
    sanalyzer_playback_stop,  /* playback_stop */
    NULL,                     /* render_pcm */
    sanalyzer_render_freq     /* render_freq */
};

VisPlugin* get_vplugin_info(void)
{
    sanalyzer_vp.description =
        g_strdup_printf(_("Simple spectrum analyzer %s"), VERSION);
    return &sanalyzer_vp;
}

#define WIDTH  250
#define HEIGHT 100

static void sanalyzer_destroy_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;
    sanalyzer_vp.disable_plugin(&sanalyzer_vp);
}

static gboolean sanalyzer_draw_cb(GtkWidget* w, cairo_t* cr, gpointer data)
{
    (void) w;
    (void) data;

    /* paint the current "background": the logo or the spectrum */
    if (show_draw && draw_pixmap)
    {
        cairo_set_source_surface(cr, draw_pixmap, 0, 0);
    }
    else if (bg_pixbuf)
    {
        gdk_cairo_set_source_pixbuf(cr, bg_pixbuf, 0, 0);
    }
    else
    {
        return TRUE;
    }

    cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_REPEAT);
    cairo_paint(cr);
    return TRUE;
}

static void sanalyzer_init(void)
{
    cairo_t* cr;
    int      i;

    if (window)
    {
        return;
    }

    window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), _("Spectrum analyzer"));
    gtk_window_set_resizable(GTK_WINDOW(window), FALSE);
    gtk_widget_realize(window);
    bg_pixbuf = gdk_pixbuf_new_from_xpm_data((const char**)sanalyzer_xmms_logo_xpm);
    show_draw = FALSE;
    g_signal_connect(G_OBJECT(window), "destroy", G_CALLBACK(sanalyzer_destroy_cb), NULL);
    g_signal_connect(G_OBJECT(window), "destroy", G_CALLBACK(gtk_widget_destroyed), &window);
    gtk_widget_set_size_request(window, WIDTH, HEIGHT);
    draw_pixmap = cairo_image_surface_create(CAIRO_FORMAT_RGB24, WIDTH, HEIGHT);

    bar         = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 25, HEIGHT);
    cr          = cairo_create(bar);

    for (i = 0; i < HEIGHT / 2; i++)
    {
        cairo_set_source_rgb(cr, 1.0, ((i * 255) / (HEIGHT / 2)) / 255.0, 0.0);
        cairo_rectangle(cr, 0, i, 25, 1);
        cairo_fill(cr);
    }

    for (i = 0; i < HEIGHT / 2; i++)
    {
        cairo_set_source_rgb(cr, (255 - ((i * 255) / (HEIGHT / 2))) / 255.0, 1.0, 0.0);
        cairo_rectangle(cr, 0, i + (HEIGHT / 2), 25, 1);
        cairo_fill(cr);
    }

    cairo_destroy(cr);
    scale = HEIGHT / log(256);

    area  = gtk_drawing_area_new();
    gtk_container_add(GTK_CONTAINER(window), area);
    g_signal_connect(G_OBJECT(area), "draw", G_CALLBACK(sanalyzer_draw_cb), NULL);
    gtk_widget_realize(area);

    gtk_widget_show(area);
    gtk_widget_show(window);
}

static void sanalyzer_cleanup(void)
{
    if (window)
    {
        gtk_widget_destroy(window);
    }

    if (bg_pixbuf)
    {
        g_object_unref(bg_pixbuf);
        bg_pixbuf = NULL;
    }

    if (draw_pixmap)
    {
        cairo_surface_destroy(draw_pixmap);
        draw_pixmap = NULL;
    }

    if (bar)
    {
        cairo_surface_destroy(bar);
        bar = NULL;
    }
}

static gint draw_func(gpointer data)
{
    (void) data;
    gint     i;
    cairo_t* cr;

    if (!window)
    {
        timeout_tag = 0;
        return FALSE;
    }

    GDK_THREADS_ENTER();

    if (!window || !draw_pixmap)
    {
        GDK_THREADS_LEAVE();
        return TRUE;
    }

    cr = cairo_create(draw_pixmap);
    cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
    cairo_paint(cr);

    for (i = 0; i < NUM_BANDS; i++)
    {
        /*if(bar_heights[i] > 4)
         *      bar_heights[i] -= 4;
         * else
         *      bar_heights[i] = 0;*/
        cairo_set_source_surface(cr, bar, i * (WIDTH / NUM_BANDS), 0);
        cairo_rectangle(cr,
                        i * (WIDTH / NUM_BANDS),
                        HEIGHT - 1 - bar_heights[i],
                        (WIDTH / NUM_BANDS) - 1,
                        bar_heights[i]);
        cairo_fill(cr);
    }

    cairo_destroy(cr);
    gtk_widget_queue_draw(area);
    GDK_THREADS_LEAVE();

    return TRUE;
}

static void sanalyzer_playback_start(void)
{
    if (window)
    {
        show_draw = TRUE;
        gtk_widget_queue_draw(area);
    }
}

static void sanalyzer_playback_stop(void)
{
    if (window && gtk_widget_get_realized(area))
    {
        show_draw = FALSE;
        gtk_widget_queue_draw(area);
    }
}

static void sanalyzer_render_freq(gint16 data[2][256])
{
    gint i, c;
    gint y;

    gint xscale[] = {0, 1, 2, 3, 5, 7, 10, 14, 20, 28, 40, 54, 74, 101, 137, 187, 255};

    if (!window)
    {
        return;
    }

    for (i = 0; i < NUM_BANDS; i++)
    {
        for (c = xscale[i], y = 0; c < xscale[i + 1]; c++)
        {
            if (data[0][c] > y)
            {
                y = data[0][c];
            }
        }

        y >>= 6;

        if (y != 0)
        {
            y = (gint)(log(y) * scale);

            if (y > HEIGHT - 1)
            {
                y = HEIGHT - 1;
            }
        }

        if (y > bar_heights[i])
        {
            bar_heights[i] = y;
        }
        else if (bar_heights[i] > 4)
        {
            bar_heights[i] -= 4;
        }
        else
        {
            bar_heights[i] = 0;
        }
    }

    draw_func(NULL);
    return;
}
