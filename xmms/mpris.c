#include "xmms.h"

#include <gio/gio.h>

#include "mpris.h"

#define MPRIS_PATH         "/org/mpris/MediaPlayer2"
#define MPRIS_ROOT_IFACE   "org.mpris.MediaPlayer2"
#define MPRIS_PLAYER_IFACE "org.mpris.MediaPlayer2.Player"
#define MPRIS_TRACK_PATH   "/org/xmms/Xmms/Track/"
#define MPRIS_NO_TRACK     "/org/mpris/MediaPlayer2/TrackList/NoTrack"
#define MPRIS_UPDATE_MS    250

static const gchar mpris_xml[] =
    "<node>"
    "  <interface name='" MPRIS_ROOT_IFACE "'>"
    "    <method name='Raise'/>"
    "    <method name='Quit'/>"
    "    <property name='CanQuit' type='b' access='read'/>"
    "    <property name='CanRaise' type='b' access='read'/>"
    "    <property name='HasTrackList' type='b' access='read'/>"
    "    <property name='Identity' type='s' access='read'/>"
    "    <property name='DesktopEntry' type='s' access='read'/>"
    "    <property name='SupportedUriSchemes' type='as' access='read'/>"
    "    <property name='SupportedMimeTypes' type='as' access='read'/>"
    "  </interface>"
    "  <interface name='" MPRIS_PLAYER_IFACE "'>"
    "    <method name='Next'/>"
    "    <method name='Previous'/>"
    "    <method name='Pause'/>"
    "    <method name='PlayPause'/>"
    "    <method name='Stop'/>"
    "    <method name='Play'/>"
    "    <method name='Seek'>"
    "      <arg name='Offset' type='x' direction='in'/>"
    "    </method>"
    "    <method name='SetPosition'>"
    "      <arg name='TrackId' type='o' direction='in'/>"
    "      <arg name='Position' type='x' direction='in'/>"
    "    </method>"
    "    <method name='OpenUri'>"
    "      <arg name='Uri' type='s' direction='in'/>"
    "    </method>"
    "    <signal name='Seeked'>"
    "      <arg name='Position' type='x'/>"
    "    </signal>"
    "    <property name='PlaybackStatus' type='s' access='read'/>"
    "    <property name='LoopStatus' type='s' access='readwrite'/>"
    "    <property name='Rate' type='d' access='readwrite'/>"
    "    <property name='Shuffle' type='b' access='readwrite'/>"
    "    <property name='Metadata' type='a{sv}' access='read'/>"
    "    <property name='Volume' type='d' access='readwrite'/>"
    "    <property name='Position' type='x' access='read'>"
    "      <annotation name='org.freedesktop.DBus.Property.EmitsChangedSignal' value='false'/>"
    "    </property>"
    "    <property name='MinimumRate' type='d' access='read'/>"
    "    <property name='MaximumRate' type='d' access='read'/>"
    "    <property name='CanGoNext' type='b' access='read'/>"
    "    <property name='CanGoPrevious' type='b' access='read'/>"
    "    <property name='CanPlay' type='b' access='read'/>"
    "    <property name='CanPause' type='b' access='read'/>"
    "    <property name='CanSeek' type='b' access='read'/>"
    "    <property name='CanControl' type='b' access='read'/>"
    "  </interface>"
    "</node>";

static const gchar* const mpris_watched[] =
{
    "PlaybackStatus", "LoopStatus",    "Shuffle", "Metadata", "Volume",
    "CanGoNext",      "CanGoPrevious", "CanPlay", "CanSeek"
};

#define MPRIS_N_WATCHED G_N_ELEMENTS(mpris_watched)

static GDBusConnection* mpris_conn;
static GDBusNodeInfo*   mpris_node;
static guint            mpris_root_reg, mpris_player_reg, mpris_owner_id;
static guint            mpris_update_tag, mpris_idle_tag, mpris_rename_tag;
static gboolean         mpris_instance_tried, mpris_seek_pending;
static GVariant*        mpris_last[MPRIS_N_WATCHED];
static gint             mpris_track_pos = -1;
static gchar*           mpris_track_file;
static guint            mpris_track_serial;

static gboolean mpris_can_seek(void)
{
    return get_input_playing() && playlist_get_current_length() > 0;
}

static gchar* mpris_track_path(gint pos, const gchar* filename)
{
    if (pos != mpris_track_pos || g_strcmp0(filename, mpris_track_file))
    {
        mpris_track_pos  = pos;
        g_free(mpris_track_file);
        mpris_track_file = g_strdup(filename);
        mpris_track_serial++;
    }

    return g_strdup_printf(MPRIS_TRACK_PATH "%u", mpris_track_serial);
}

static gchar* mpris_current_track_path(void)
{
    gint   pos, length;
    gchar* filename, * title, * path;

    if (!playlist_get_current_info(&pos, &filename, &title, &length))
    {
        return g_strdup(MPRIS_NO_TRACK);
    }

    path = mpris_track_path(pos, filename);
    g_free(filename);
    g_free(title);

    return path;
}

static void mpris_add_string(GVariantBuilder* builder, const gchar* key, const gchar* str)
{
    gchar* valid = g_utf8_make_valid(str, -1);

    g_variant_builder_add(builder, "{sv}", key, g_variant_new_string(valid));
    g_free(valid);
}

static GVariant* mpris_metadata(void)
{
    GVariantBuilder builder;
    gint            pos, length;
    gchar*          filename, * title, * path, * url;

    g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);

    if (!playlist_get_current_info(&pos, &filename, &title, &length))
    {
        g_variant_builder_add(&builder, "{sv}", "mpris:trackid",
                              g_variant_new_object_path(MPRIS_NO_TRACK));
        return g_variant_builder_end(&builder);
    }

    path = mpris_track_path(pos, filename);
    g_variant_builder_add(&builder, "{sv}", "mpris:trackid", g_variant_new_object_path(path));
    g_free(path);

    if (length > 0)
    {
        g_variant_builder_add(&builder, "{sv}", "mpris:length",
                              g_variant_new_int64((gint64) length * 1000));
    }

    if (title)
    {
        mpris_add_string(&builder, "xesam:title", title);
    }
    else
    {
        gchar* base = g_path_get_basename(filename);
        mpris_add_string(&builder, "xesam:title", base);
        g_free(base);
    }

    if (strstr(filename, "://"))
    {
        url = g_strdup(filename);
    }
    else
    {
        url = g_filename_to_uri(filename, NULL, NULL);
    }

    if (url)
    {
        mpris_add_string(&builder, "xesam:url", url);
    }

    g_free(url);
    g_free(filename);
    g_free(title);

    return g_variant_builder_end(&builder);
}

static GVariant* mpris_player_property(const gchar* name)
{
    if (!strcmp(name, "PlaybackStatus"))
    {
        if (!get_input_playing())
        {
            return g_variant_new_string("Stopped");
        }

        return g_variant_new_string(get_input_paused() ? "Paused" : "Playing");
    }

    if (!strcmp(name, "LoopStatus"))
    {
        return g_variant_new_string(cfg.repeat ? "Playlist" : "None");
    }

    if (!strcmp(name, "Rate") || !strcmp(name, "MinimumRate") || !strcmp(name, "MaximumRate"))
    {
        return g_variant_new_double(1.0);
    }

    if (!strcmp(name, "Shuffle"))
    {
        return g_variant_new_boolean(cfg.shuffle);
    }

    if (!strcmp(name, "Metadata"))
    {
        return mpris_metadata();
    }

    if (!strcmp(name, "Volume"))
    {
        gint l, r, v;

        input_get_volume(&l, &r);
        v = MAX(l, r);

        return g_variant_new_double(v < 0 ? 0.0 : MIN(v, 100) / 100.0);
    }

    if (!strcmp(name, "Position"))
    {
        gint t = input_get_time();

        return g_variant_new_int64(t < 0 ? 0 : (gint64) t * 1000);
    }

    if (!strcmp(name, "CanGoNext") || !strcmp(name, "CanGoPrevious") || !strcmp(name, "CanPlay"))
    {
        return g_variant_new_boolean(get_playlist_length() > 0);
    }

    if (!strcmp(name, "CanPause") || !strcmp(name, "CanControl"))
    {
        return g_variant_new_boolean(TRUE);
    }

    if (!strcmp(name, "CanSeek"))
    {
        return g_variant_new_boolean(mpris_can_seek());
    }

    return NULL;
}

static gboolean mpris_update(gpointer data)
{
    GVariantBuilder changed;
    gboolean        any = FALSE;
    guint           i;

    g_variant_builder_init(&changed, G_VARIANT_TYPE_VARDICT);

    for (i = 0; i < MPRIS_N_WATCHED; i++)
    {
        GVariant* value = g_variant_ref_sink(mpris_player_property(mpris_watched[i]));

        if (mpris_last[i] && g_variant_equal(mpris_last[i], value))
        {
            g_variant_unref(value);
            continue;
        }

        if (mpris_last[i])
        {
            g_variant_unref(mpris_last[i]);
        }

        mpris_last[i] = value;
        g_variant_builder_add(&changed, "{sv}", mpris_watched[i], value);
        any           = TRUE;
    }

    if (any)
    {
        g_dbus_connection_emit_signal(mpris_conn, NULL, MPRIS_PATH,
                                      "org.freedesktop.DBus.Properties", "PropertiesChanged",
                                      g_variant_new("(sa{sv}@as)", MPRIS_PLAYER_IFACE, &changed,
                                                    g_variant_new_strv(NULL, 0)),
                                      NULL);
    }
    else
    {
        g_variant_builder_clear(&changed);
    }

    if (data && mpris_seek_pending)
    {
        gint t = input_get_time();

        mpris_seek_pending = FALSE;
        g_dbus_connection_emit_signal(mpris_conn, NULL, MPRIS_PATH, MPRIS_PLAYER_IFACE, "Seeked",
                                      g_variant_new("(x)", t < 0 ? (gint64) 0 : (gint64) t * 1000),
                                      NULL);
    }

    return G_SOURCE_CONTINUE;
}

static gboolean mpris_idle_update(gpointer data)
{
    (void) data;

    mpris_idle_tag = 0;
    mpris_update(NULL);

    return G_SOURCE_REMOVE;
}

static void mpris_update_soon(void)
{
    if (!mpris_idle_tag)
    {
        mpris_idle_tag = g_idle_add(mpris_idle_update, NULL);
    }
}

static gboolean mpris_quit(gpointer data)
{
    (void) data;

    mainwin_quit_cb();

    return G_SOURCE_REMOVE;
}

static void mpris_root_method(GDBusConnection* conn, const gchar* sender, const gchar* path,
                              const gchar* iface, const gchar* method, GVariant* params,
                              GDBusMethodInvocation* invocation, gpointer data)
{
    (void) conn;
    (void) sender;
    (void) path;
    (void) iface;
    (void) params;
    (void) data;

    if (!strcmp(method, "Raise"))
    {
        if (!cfg.player_visible)
        {
            mainwin_show(TRUE);
        }

        gtk_window_present(GTK_WINDOW(mainwin));
    }
    else if (!strcmp(method, "Quit"))
    {
        g_idle_add(mpris_quit, NULL);
    }

    g_dbus_method_invocation_return_value(invocation, NULL);
}

static GVariant* mpris_root_get(GDBusConnection* conn, const gchar* sender, const gchar* path,
                                const gchar* iface, const gchar* name, GError** error,
                                gpointer data)
{
    static const gchar* const schemes[] = {"file", "http", "https", NULL};
    static const gchar* const mimes[]   =
    {
        "audio/mpeg", "audio/ogg", "audio/x-vorbis+ogg", "audio/flac",  "audio/x-flac",
        "audio/mp4",  "audio/aac", "audio/x-wav",        "audio/x-mod", NULL
    };

    (void) conn;
    (void) sender;
    (void) path;
    (void) iface;
    (void) error;
    (void) data;

    if (!strcmp(name, "CanQuit") || !strcmp(name, "CanRaise"))
    {
        return g_variant_new_boolean(TRUE);
    }

    if (!strcmp(name, "HasTrackList"))
    {
        return g_variant_new_boolean(FALSE);
    }

    if (!strcmp(name, "Identity"))
    {
        return g_variant_new_string("XMMS");
    }

    if (!strcmp(name, "DesktopEntry"))
    {
        return g_variant_new_string("xmms");
    }

    if (!strcmp(name, "SupportedUriSchemes"))
    {
        return g_variant_new_strv(schemes, -1);
    }

    if (!strcmp(name, "SupportedMimeTypes"))
    {
        return g_variant_new_strv(mimes, -1);
    }

    return NULL;
}

static void mpris_seek(gint64 offset)
{
    gint64 length, t;

    if (!mpris_can_seek())
    {
        return;
    }

    length = playlist_get_current_length();
    t      = input_get_time() + offset / 1000;

    if (t < 0)
    {
        t = 0;
    }

    if (t > length)
    {
        playlist_next();
    }
    else
    {
        input_seek(t / 1000);
    }
}

static void mpris_set_position(const gchar* track, gint64 position)
{
    gchar* current;

    if (!mpris_can_seek() || position < 0 ||
        position / 1000 > playlist_get_current_length())
    {
        return;
    }

    current = mpris_current_track_path();

    if (!strcmp(current, track))
    {
        input_seek(position / 1000000);
    }

    g_free(current);
}

static gboolean mpris_open_uri(const gchar* uri)
{
    gchar* filename = NULL;
    gint   before;

    if (g_str_has_prefix(uri, "file:"))
    {
        filename = g_filename_from_uri(uri, NULL, NULL);
    }
    else if (g_str_has_prefix(uri, "http://") || g_str_has_prefix(uri, "https://"))
    {
        filename = g_strdup(uri);
    }

    if (!filename)
    {
        return FALSE;
    }

    before = get_playlist_length();
    playlist_add(filename);
    g_free(filename);

    if (get_playlist_length() <= before)
    {
        return FALSE;
    }

    playlist_set_position(before);

    if (!get_input_playing())
    {
        playlist_play();
    }

    return TRUE;
}

static void mpris_player_method(GDBusConnection* conn, const gchar* sender, const gchar* path,
                                const gchar* iface, const gchar* method, GVariant* params,
                                GDBusMethodInvocation* invocation, gpointer data)
{
    (void) conn;
    (void) sender;
    (void) path;
    (void) iface;
    (void) data;

    if (!strcmp(method, "Next"))
    {
        playlist_next();
    }
    else if (!strcmp(method, "Previous"))
    {
        playlist_prev();
    }
    else if (!strcmp(method, "Pause"))
    {
        mainwin_pause_play(FALSE);
    }
    else if (!strcmp(method, "PlayPause"))
    {
        mainwin_pause_play(TRUE);
    }
    else if (!strcmp(method, "Stop"))
    {
        mainwin_stop_pushed();
    }
    else if (!strcmp(method, "Play"))
    {
        if (!get_input_playing() || get_input_paused())
        {
            mainwin_play_pushed();
        }
    }
    else if (!strcmp(method, "Seek"))
    {
        gint64 offset;

        g_variant_get(params, "(x)", &offset);
        mpris_seek(offset);
    }
    else if (!strcmp(method, "SetPosition"))
    {
        const gchar* track;
        gint64       position;

        g_variant_get(params, "(&ox)", &track, &position);
        mpris_set_position(track, position);
    }
    else if (!strcmp(method, "OpenUri"))
    {
        const gchar* uri;

        g_variant_get(params, "(&s)", &uri);

        if (!mpris_open_uri(uri))
        {
            g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR,
                                                  G_DBUS_ERROR_INVALID_ARGS,
                                                  "Cannot open %s", uri);
            return;
        }
    }

    g_dbus_method_invocation_return_value(invocation, NULL);
    mpris_update_soon();
}

static GVariant* mpris_player_get(GDBusConnection* conn, const gchar* sender, const gchar* path,
                                  const gchar* iface, const gchar* name, GError** error,
                                  gpointer data)
{
    (void) conn;
    (void) sender;
    (void) path;
    (void) iface;
    (void) error;
    (void) data;

    return mpris_player_property(name);
}

static gboolean mpris_player_set(GDBusConnection* conn, const gchar* sender, const gchar* path,
                                 const gchar* iface, const gchar* name, GVariant* value,
                                 GError** error, gpointer data)
{
    (void) conn;
    (void) sender;
    (void) path;
    (void) iface;
    (void) error;
    (void) data;

    if (!strcmp(name, "LoopStatus"))
    {
        mainwin_repeat_pushed(strcmp(g_variant_get_string(value, NULL), "None") != 0);
    }
    else if (!strcmp(name, "Shuffle"))
    {
        mainwin_shuffle_pushed(g_variant_get_boolean(value));
    }
    else if (!strcmp(name, "Volume"))
    {
        mainwin_set_volume((gint) rint(CLAMP(g_variant_get_double(value), 0.0, 1.0) * 100));
    }

    mpris_update_soon();

    return TRUE;
}

static const GDBusInterfaceVTable mpris_root_vtable =
{
    .method_call  = mpris_root_method,
    .get_property = mpris_root_get,
    .set_property = NULL,
};

static const GDBusInterfaceVTable mpris_player_vtable =
{
    .method_call  = mpris_player_method,
    .get_property = mpris_player_get,
    .set_property = mpris_player_set,
};

static void mpris_name_lost(GDBusConnection* conn, const gchar* name, gpointer data);

static gboolean mpris_own_instance_name(gpointer data)
{
    gchar* name;

    (void) data;

    mpris_rename_tag = 0;

    if (mpris_owner_id)
    {
        g_bus_unown_name(mpris_owner_id);
    }

    name           = g_strdup_printf("%s.instance%d", MPRIS_BUS_NAME, (int) getpid());
    mpris_owner_id = g_bus_own_name_on_connection(mpris_conn, name,
                                                  G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE,
                                                  NULL, mpris_name_lost, NULL, NULL);
    g_free(name);

    return G_SOURCE_REMOVE;
}

static void mpris_name_lost(GDBusConnection* conn, const gchar* name, gpointer data)
{
    (void) data;

    if (!conn || !mpris_owner_id)
    {
        return;
    }

    if (!mpris_instance_tried)
    {
        mpris_instance_tried = TRUE;

        if (!mpris_rename_tag)
        {
            mpris_rename_tag = g_idle_add(mpris_own_instance_name, NULL);
        }
    }
    else
    {
        g_warning("MPRIS: cannot own the D-Bus name %s", name);
    }
}

static void mpris_stop(void)
{
    guint i;

    if (mpris_update_tag)
    {
        g_source_remove(mpris_update_tag);
        mpris_update_tag = 0;
    }

    if (mpris_idle_tag)
    {
        g_source_remove(mpris_idle_tag);
        mpris_idle_tag = 0;
    }

    if (mpris_rename_tag)
    {
        g_source_remove(mpris_rename_tag);
        mpris_rename_tag = 0;
    }

    if (mpris_owner_id)
    {
        g_bus_unown_name(mpris_owner_id);
        mpris_owner_id = 0;
    }

    if (mpris_player_reg)
    {
        g_dbus_connection_unregister_object(mpris_conn, mpris_player_reg);
        mpris_player_reg = 0;
    }

    if (mpris_root_reg)
    {
        g_dbus_connection_unregister_object(mpris_conn, mpris_root_reg);
        mpris_root_reg = 0;
    }

    for (i = 0; i < MPRIS_N_WATCHED; i++)
    {
        if (mpris_last[i])
        {
            g_variant_unref(mpris_last[i]);
            mpris_last[i] = NULL;
        }
    }

    g_clear_object(&mpris_conn);
    mpris_seek_pending = FALSE;
    mpris_track_pos    = -1;
    g_free(mpris_track_file);
    mpris_track_file   = NULL;
}

static void mpris_start(void)
{
    GError* error = NULL;
    guint   i;

    if (mpris_conn)
    {
        return;
    }

    if (xmms_app && g_application_get_dbus_connection(G_APPLICATION(xmms_app)))
    {
        mpris_conn = g_object_ref(g_application_get_dbus_connection(G_APPLICATION(xmms_app)));
    }
    else
    {
        mpris_conn = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    }

    if (!mpris_conn)
    {
        return;
    }

    if (!mpris_node)
    {
        mpris_node = g_dbus_node_info_new_for_xml(mpris_xml, NULL);
    }

    mpris_root_reg = g_dbus_connection_register_object(mpris_conn, MPRIS_PATH,
                                                       mpris_node->interfaces[0],
                                                       &mpris_root_vtable, NULL, NULL, &error);

    if (mpris_root_reg)
    {
        mpris_player_reg = g_dbus_connection_register_object(mpris_conn, MPRIS_PATH,
                                                             mpris_node->interfaces[1],
                                                             &mpris_player_vtable, NULL, NULL,
                                                             &error);
    }

    if (!mpris_root_reg || !mpris_player_reg)
    {
        g_warning("MPRIS: %s", error ? error->message : "cannot register " MPRIS_PATH);
        g_clear_error(&error);
        mpris_stop();
        return;
    }

    for (i = 0; i < MPRIS_N_WATCHED; i++)
    {
        mpris_last[i] = g_variant_ref_sink(mpris_player_property(mpris_watched[i]));
    }

    mpris_instance_tried = FALSE;
    mpris_owner_id       = g_bus_own_name_on_connection(mpris_conn, MPRIS_BUS_NAME,
                                                        G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE,
                                                        NULL, mpris_name_lost, NULL, NULL);
    mpris_update_tag = g_timeout_add(MPRIS_UPDATE_MS, mpris_update, GINT_TO_POINTER(1));
}

void mpris_set_enabled(gboolean enable)
{
    if (enable)
    {
        mpris_start();
    }
    else
    {
        mpris_stop();
    }
}

void mpris_seeked(void)
{
    if (mpris_conn)
    {
        mpris_seek_pending = TRUE;
    }
}
