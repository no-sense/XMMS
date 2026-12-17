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
 *  w
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA 02111-1307, USA.
 */
#include "config.h"

#include <gtk/gtk.h>
#include <string.h>
#include "xmms/plugin.h"
#include "libxmms/util.h"
#include "libxmms/configfile.h"
#include "xmms_logo.xpm"
#include "blur_scope.h"
#include "xmms/i18n.h"

static GtkWidget*       window = NULL, * area;
static GdkPixbuf*       bg_pixbuf   = NULL;
static cairo_surface_t* surface     = NULL;
static gboolean         show_bg     = TRUE;
static gboolean         config_read = FALSE;

static void bscope_init(void);
static void bscope_cleanup(void);
static void bscope_playback_stop(void);
static void bscope_render_pcm(gint16 data[2][512]);

BlurScopeConfig bscope_cfg;

VisPlugin       bscope_vp =
{
    NULL,
    NULL,
    0,                    /* XMMS Session ID, filled in by XMMS */
    NULL,                 /* description */
    1,                    /* Number of PCM channels wanted */
    0,                    /* Number of freq channels wanted */
    bscope_init,          /* init */
    bscope_cleanup,       /* cleanup */
    NULL,                 /* about */
    bscope_configure,     /* configure */
    NULL,                 /* disable_plugin */
    NULL,                 /* playback_start */
    bscope_playback_stop, /* playback_stop */
    bscope_render_pcm,    /* render_pcm */
    NULL                  /* render_freq */
};

VisPlugin* get_vplugin_info(void)
{
    bscope_vp.description = g_strdup_printf(_("Blur Scope %s"), VERSION);
    return &bscope_vp;
}

#define WIDTH  256
#define HEIGHT 128
#define min(x, y) ((x) < (y)?(x):(y))
#define BPL    ((WIDTH + 2))

static guchar  rgb_buf[(WIDTH + 2) * (HEIGHT + 2)];
static guint32 cmap[256];

static void draw_pixel_8(guchar* buffer, gint x, gint y, guchar c)
{
    buffer[((y + 1) * BPL) + (x + 1)] = c;
}

void bscope_read_config(void)
{
    ConfigFile* cfg;
    gchar*      filename;

    if (!config_read)
    {
        bscope_cfg.color = 0xFF3F7F;
        filename         = g_strconcat(g_get_home_dir(), "/.xmms/config", NULL);
        cfg              = xmms_cfg_open_file(filename);

        if (cfg)
        {
            xmms_cfg_read_int(cfg, "BlurScope", "color", (gint*)&bscope_cfg.color);
            xmms_cfg_free(cfg);
        }

        g_free(filename);
        config_read = TRUE;
    }
}

static void bscope_blur_8(guchar* ptr, gint w, gint h, gint bpl)
{
    (void) w;
    register guint   i, sum;
    register guchar* iptr;

    iptr = ptr + bpl + 1;
    i    = bpl * h;

    while (i--)
    {
        sum = (iptr[-bpl] + iptr[-1] + iptr[1] + iptr[bpl]) >> 2;

        if (sum > 2)
        {
            sum -= 2;
        }

        *(iptr++) = sum;
    }
}

void generate_cmap(void)
{
    guint32* colors = cmap, i, red, blue, green;

    if (window)
    {
        red   = (guint32)(bscope_cfg.color / 0x10000);
        green = (guint32)((bscope_cfg.color % 0x10000) / 0x100);
        blue  = (guint32)(bscope_cfg.color % 0x100);

        for (i = 255; i > 0; i--)
        {
            colors[i] = (((guint32)(i * red / 256) << 16) | ((guint32)(i * green / 256) <<
                                                             8) | ((guint32)(i * blue / 256)));
        }

        colors[0] = 0;
    }
}

static void bscope_destroy_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;
    bscope_vp.disable_plugin(&bscope_vp);
}

static gboolean bscope_draw_cb(GtkWidget* w, cairo_t* cr, gpointer data)
{
    (void) w;
    (void) data;

    /* The logo is the background, the scope image is drawn on top */
    if (bg_pixbuf)
    {
        gdk_cairo_set_source_pixbuf(cr, bg_pixbuf, 0, 0);
        cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_REPEAT);
        cairo_paint(cr);
    }

    if (!show_bg && surface)
    {
        cairo_set_source_surface(cr, surface, 0, 0);
        cairo_paint(cr);
    }

    return TRUE;
}

static void bscope_init(void)
{
    if (window)
    {
        return;
    }

    bscope_read_config();

    window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), _("Blur scope"));
    gtk_window_set_resizable(GTK_WINDOW(window), FALSE);
    gtk_widget_realize(window);
    bg_pixbuf = gdk_pixbuf_new_from_xpm_data((const char**)bscope_xmms_logo_xpm);
    surface   = cairo_image_surface_create(CAIRO_FORMAT_RGB24, WIDTH, HEIGHT);
    show_bg   = TRUE;
    g_signal_connect(G_OBJECT(window), "destroy", G_CALLBACK(bscope_destroy_cb), NULL);
    g_signal_connect(G_OBJECT(window), "destroy", G_CALLBACK(gtk_widget_destroyed), &window);
    gtk_widget_set_size_request(window, WIDTH, HEIGHT);

    area = gtk_drawing_area_new();
    gtk_container_add(GTK_CONTAINER(window), area);
    g_signal_connect(G_OBJECT(area), "draw", G_CALLBACK(bscope_draw_cb), NULL);
    gtk_widget_realize(area);
    generate_cmap();
    memset(rgb_buf, 0, (WIDTH + 2) * (HEIGHT + 2));

    gtk_widget_show(area);
    gtk_widget_show(window);
}

static void bscope_cleanup(void)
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

    if (surface)
    {
        cairo_surface_destroy(surface);
        surface = NULL;
    }
}

static void bscope_playback_stop(void)
{
    if (window && gtk_widget_get_realized(area))
    {
        show_bg = TRUE;
        gtk_widget_queue_draw(area);
    }
}

static void draw_vert_line(guchar* buffer, gint x, gint y1, gint y2)
{
    int y;

    if (y1 < y2)
    {
        for (y = y1; y <= y2; y++)
        {
            draw_pixel_8(buffer, x, y, 0xFF);
        }
    }
    else if (y2 < y1)
    {
        for (y = y2; y <= y1; y++)
        {
            draw_pixel_8(buffer, x, y, 0xFF);
        }
    }
    else
    {
        draw_pixel_8(buffer, x, y1, 0xFF);
    }
}

static void blit_to_surface(void)
{
    guchar* dst, * src;
    gint    x, y, stride;

    cairo_surface_flush(surface);
    dst    = cairo_image_surface_get_data(surface);
    stride = cairo_image_surface_get_stride(surface);

    for (y = 0; y < HEIGHT; y++)
    {
        guint32* row = (guint32*)(dst + y * stride);
        src = rgb_buf + (y + 1) * BPL + 1;

        for (x = 0; x < WIDTH; x++)
        {
            row[x] = cmap[src[x]];
        }
    }

    cairo_surface_mark_dirty(surface);
}

static void bscope_render_pcm(gint16 data[2][512])
{
    gint i, y, prev_y;

    if (!window)
    {
        return;
    }

    bscope_blur_8(rgb_buf, WIDTH, HEIGHT, BPL);
    prev_y = y = (HEIGHT / 2) + (data[0][0] >> 9);

    for (i = 0; i < WIDTH; i++)
    {
        y = (HEIGHT / 2) + (data[0][i >> 1] >> 9);

        if (y < 0)
        {
            y = 0;
        }

        if (y >= HEIGHT)
        {
            y = HEIGHT - 1;
        }

        draw_vert_line(rgb_buf, i, prev_y, y);
        prev_y = y;
    }

    GDK_THREADS_ENTER();

    if (window && surface)
    {
        blit_to_surface();
        show_bg = FALSE;
        gtk_widget_queue_draw(area);
    }

    GDK_THREADS_LEAVE();
    return;
}
