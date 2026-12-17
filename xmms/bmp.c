/*  XMMS - Cross-platform multimedia player
 *  Copyright (C) 2026       Eric Koldeweij
 *  Copyright (C) 1998-2002  Peter Alm, Mikael Alm, Olle Hallnas,
 *                           Thomas Nilsson and 4Front Technologies
 *  Copyright (C) 1999-2002  Haavard Kvaalen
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

/*
 * Skin bitmap loader
 */

#include "xmms.h"

/*
 * Skin images are small (the main window is 275x116)
 * refuse any BMP file higher or wider than 4096 before
 * any other check
 */
#define BMP_MAX_SIZE 4096

static gboolean bmp_size_ok(gint w, gint h)
{
    return w > 0 && h > 0 && w <= BMP_MAX_SIZE && h <= BMP_MAX_SIZE;
}

static GdkPixbuf* bmp_load(const gchar* filename)
{
    GdkPixbufLoader* loader;
    GdkPixbuf*       pixbuf = NULL;
    GError*          error  = NULL;
    gchar*           contents;
    gsize            length;

    if (!g_file_get_contents(filename, &contents, &length, &error))
    {
        g_warning("read_bmp(): %s", error->message);
        g_error_free(error);
        return NULL;
    }

    loader = gdk_pixbuf_loader_new_with_type("bmp", &error);

    if (loader == NULL)
    {
        g_warning("read_bmp(): %s", error->message);
        g_error_free(error);
        g_free(contents);
        return NULL;
    }

    if (gdk_pixbuf_loader_write(loader, (const guchar*) contents, length, &error) &&
        gdk_pixbuf_loader_close(loader, &error))
    {
        if ((pixbuf = gdk_pixbuf_loader_get_pixbuf(loader)) != NULL)
        {
            g_object_ref(pixbuf);
        }
    }
    else
    {
        g_warning("read_bmp(): %s: %s", filename, error->message);
        g_error_free(error);
        /* A loader must always be closed; ignore the result */
        gdk_pixbuf_loader_close(loader, NULL);
    }

    g_object_unref(loader);
    g_free(contents);
    return pixbuf;
}

cairo_surface_t* read_bmp(gchar* filename)
{
    GdkPixbufFormat* format;
    GdkPixbuf*       pixbuf;
    cairo_surface_t* ret;
    const guchar*    pixels;
    guchar*          data;
    gint             w, h, x, y, rowstride, channels;

    /* Check the type and size from the header before decoding anything */
    format = gdk_pixbuf_get_file_info(filename, &w, &h);

    if (format == NULL || strcmp(gdk_pixbuf_format_get_name(format), "bmp"))
    {
        g_warning("read_bmp(): %s: not a valid BMP file", filename);
        return NULL;
    }

    if (!bmp_size_ok(w, h))
    {
        g_warning("read_bmp(): %s: unsupported image size %dx%d", filename, w, h);
        return NULL;
    }

    if ((pixbuf = bmp_load(filename)) == NULL)
    {
        return NULL;
    }

    w         = gdk_pixbuf_get_width(pixbuf);
    h         = gdk_pixbuf_get_height(pixbuf);
    rowstride = gdk_pixbuf_get_rowstride(pixbuf);
    channels  = gdk_pixbuf_get_n_channels(pixbuf);

    /* The file may have changed since the header check */
    if (!bmp_size_ok(w, h) || gdk_pixbuf_get_bits_per_sample(pixbuf) != 8 ||
        channels < 3)
    {
        g_warning("read_bmp(): %s: unsupported image", filename);
        g_object_unref(pixbuf);
        return NULL;
    }

    /*
     * Pack to R, G, B.  Skins have no transparency (masks come from
     * region.txt), so like the original loader we ignore any alpha
     * channel; some programs write 32 bit BMPs with all alpha set to 0.
     */
    pixels = gdk_pixbuf_get_pixels(pixbuf);
    data   = g_malloc((gsize) w * h * 3);

    for (y = 0; y < h; y++)
    {
        const guchar* src = pixels + (gsize) y * rowstride;
        guchar*       dst = data + (gsize) y * w * 3;

        for (x = 0; x < w; x++, src += channels, dst += 3)
        {
            dst[0] = src[0];
            dst[1] = src[1];
            dst[2] = src[2];
        }
    }

    g_object_unref(pixbuf);

    ret = xmms_pixmap_new_from_rgb(data, w, h, w * 3);
    g_free(data);

    return ret;
}
