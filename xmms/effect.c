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
#include "xmms.h"

struct EffectPluginData* ep_data;

/*
 * The enabled effect plugins are run by the output plugin's thread
 * while the list can be changed from the GUI.  This lock keeps a
 * plugin from being removed (and cleaned up) while its mod_samples()
 * runs.
 */
static GRecMutex effect_lock;

/*
 * Run all enabled effect plugins in order.  An effect may change the
 * sample format, rate or channel count (as reported by its
 * query_format()), so each plugin is told the format that the
 * previous one produced.
 */
static int effect_do_mod_samples(gpointer* data, gint length, AFormat fmt, gint srate, gint nch)
{
    GList* l;

    g_rec_mutex_lock(&effect_lock);

    for (l = ep_data->enabled_list; l && length > 0; l = g_list_next(l))
    {
        EffectPlugin* ep = l->data;

        if (!ep)
        {
            continue;
        }

        if (ep->mod_samples)
        {
            length = ep->mod_samples(data, length, fmt, srate, nch);
        }

        if (ep->query_format)
        {
            ep->query_format(&fmt, &srate, &nch);
        }
    }

    g_rec_mutex_unlock(&effect_lock);
    return length;
}

static void effect_do_query_format(AFormat* fmt, gint* rate, gint* nch)
{
    GList* l;

    g_rec_mutex_lock(&effect_lock);

    for (l = ep_data->enabled_list; l; l = g_list_next(l))
    {
        EffectPlugin* ep = l->data;

        if (ep && ep->query_format)
        {
            ep->query_format(fmt, rate, nch);
        }
    }

    g_rec_mutex_unlock(&effect_lock);
}

static EffectPlugin pseudo_effect_plugin =
{
    NULL,
    NULL,
    "XMMS Multiple Effects Support",
    NULL,
    NULL,
    NULL,
    NULL,
    effect_do_mod_samples,
    effect_do_query_format
};

/* get_current_effect_plugin() and effects_enabled() are still to be used by
 * output plugins as they were when we only supported one effects plugin at
 * a time. We now had a pseudo-effects-plugin that chains all the enabled
 * plugins. -- Jakdaw */

EffectPlugin* get_current_effect_plugin(void)
{
    return &pseudo_effect_plugin;
}

int effects_enabled(void)
{
    return TRUE;
}

GList* get_effect_enabled_list(void)
{
    return ep_data->enabled_list;
}

void effect_about(int i)
{
    EffectPlugin* effect;
    GList*        node = g_list_nth(ep_data->effect_list, i);

    if (node)
    {
        effect = node->data;

        if (effect && effect->about)
        {
            effect->about();
        }
    }
}

void effect_configure(int i)
{
    GList*        node = g_list_nth(ep_data->effect_list, i);
    EffectPlugin* effect;

    if (node)
    {
        effect = node->data;

        if (effect && effect->configure)
        {
            effect->configure();
        }
    }
}

void enable_effect_plugin(int i, gboolean enable)
{
    GList*        node = g_list_nth(ep_data->effect_list, i);
    EffectPlugin* ep;

    if (!node || !(node->data))
    {
        return;
    }

    ep = node->data;

    g_rec_mutex_lock(&effect_lock);

    if (enable && !g_list_find(ep_data->enabled_list, ep))
    {
        ep_data->enabled_list = g_list_append(ep_data->enabled_list, ep);

        if (ep->init)
        {
            ep->init();
        }
    }
    else if (!enable && g_list_find(ep_data->enabled_list, ep))
    {
        ep_data->enabled_list = g_list_remove(ep_data->enabled_list, ep);

        if (ep->cleanup)
        {
            ep->cleanup();
        }
    }

    g_rec_mutex_unlock(&effect_lock);
}

GList* get_effect_list(void)
{
    return ep_data->effect_list;
}

gboolean effect_enabled(int i)
{
    return (g_list_find(ep_data->enabled_list,
                        (EffectPlugin*) g_list_nth(ep_data->effect_list, i)->data) ? TRUE : FALSE);
}

gchar* effect_stringify_enabled_list(void)
{
    gchar* enalist = NULL, * temp, * temp2;
    GList* node = ep_data->enabled_list;

    if (g_list_length(node))
    {
        enalist = g_strdup(g_basename(((EffectPlugin*) node->data)->filename));
        node    = node->next;

        while (node)
        {
            temp    = enalist;
            temp2   = g_strdup(g_basename(((EffectPlugin*) node->data)->filename));
            enalist = g_strconcat(temp, ",", temp2, NULL);
            g_free(temp);
            g_free(temp2);
            node = node->next;
        }
    }

    return enalist;
}

void effect_enable_from_stringified_list(gchar* list)
{
    gchar**       plugins;
    const gchar*  base;
    GList*        node;
    gint          i;
    EffectPlugin* ep;

    if (!list || !strcmp(list, ""))
    {
        return;
    }

    plugins = g_strsplit(list, ",", 0);
    g_rec_mutex_lock(&effect_lock);

    for (i = 0; plugins[i]; i++)
    {
        node = ep_data->effect_list;

        while (node)
        {
            base = g_basename(((EffectPlugin*) node->data)->filename);

            if (!strcmp(plugins[i], base))
            {
                ep                    = node->data;
                ep_data->enabled_list = g_list_append(ep_data->enabled_list, ep);

                if (ep->init)
                {
                    ep->init();
                }
            }

            node = node->next;
        }
    }

    g_rec_mutex_unlock(&effect_lock);
    g_strfreev(plugins);
}

/*
 * Move the enabled plugins in 'sel' one place towards the start of the
 * chain (up) or the end.  A block of selected plugins moves as a whole;
 * one that is already at that end stays put.
 */
void effect_move_enabled(GList* sel, gboolean up)
{
    GList*   l;
    GList*   other;
    gpointer tmp;

    g_rec_mutex_lock(&effect_lock);

    for (l = up ? ep_data->enabled_list : g_list_last(ep_data->enabled_list);
         l; l = up ? l->next : l->prev)
    {
        other = up ? l->prev : l->next;

        if (other && g_list_find(sel, l->data) && !g_list_find(sel, other->data))
        {
            tmp         = l->data;
            l->data     = other->data;
            other->data = tmp;
        }
    }

    g_rec_mutex_unlock(&effect_lock);
}
