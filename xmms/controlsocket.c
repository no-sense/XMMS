/*  XMMS - Cross-platform multimedia player
 *  Copyright (C) 1998-2003  Peter Alm, Mikael Alm, Olle Hallnas,
 *                           Thomas Nilsson and 4Front Technologies
 *  Copyright (C) 1999-2003  Haavard Kvaalen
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
#include "libxmms/xmmsctrl.h"
#include "libxmms/util.h"

/*
 * This is just a *quick* implementation, it will change in the future
 * to something more sophisticated
 */

extern HSlider* mainwin_balance;
extern TButton* mainwin_repeat, * mainwin_shuffle;

static gint     session_id = 0;
static gint     ctrl_fd    = -1;
static gchar*   socket_name;

static void* ctrlsocket_func(void*);
static pthread_t ctrlsocket_thread;
static gboolean  going = TRUE, started = FALSE;

typedef struct
{
    ClientPktHeader hdr;
    gpointer        data;
    gint            fd;
}
PacketNode;

static GList*          packet_list;
static pthread_mutex_t packet_list_mutex = PTHREAD_MUTEX_INITIALIZER, start_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  start_cond = PTHREAD_COND_INITIALIZER;

/* Maximum allowed packet size */
#define MAX_DATA_SIZE (16 * (1 << 20))

gboolean setup_ctrlsocket(void)
{
    struct sockaddr_un saddr;
    gboolean           retval = FALSE;
    gint               i;

    if ((ctrl_fd = socket(AF_UNIX, SOCK_STREAM, 0)) != -1)
    {
        for (i = 0;; i++)
        {
            gint   res;
            mode_t old;
            saddr.sun_family = AF_UNIX;

            if (g_snprintf(saddr.sun_path, sizeof(saddr.sun_path), "%s/xmms_%s.%d",
                           g_get_tmp_dir(), g_get_user_name(), i) >= (gint)sizeof(saddr.sun_path))
            {
                g_warning("setup_ctrlsocket(): Temp directory path length too long: %s", g_get_tmp_dir());
                break;
            }

            if (!xmms_check_control_socket(saddr.sun_path))
            {
                g_warning("setup_ctrlsocket(): socket inode unusable: %s", saddr.sun_path);
                continue;
            }

            if (!xmms_remote_is_running(i))
            {
                if ((unlink(saddr.sun_path) == -1) && errno != ENOENT)
                {
                    g_log(NULL, G_LOG_LEVEL_CRITICAL,
                          "setup_ctrlsocket(): Failed to unlink %s (Error: %s)",
                          saddr.sun_path, strerror(errno));
                }
            }
            else
            {
                if (cfg.allow_multiple_instances)
                {
                    continue;
                }

                session_id = i;
                break;
            }

            old = umask(077);
            res = bind(ctrl_fd, (struct sockaddr*) &saddr, sizeof(saddr));
            (void) umask(old);

            if (res == 0)
            {
                session_id = i;
                listen(ctrl_fd, 100);
                going      = TRUE;

                pthread_create(&ctrlsocket_thread, NULL, ctrlsocket_func, NULL);
                socket_name = g_strdup(saddr.sun_path);
                retval      = TRUE;
                break;
            }
            else
            {
                g_log(NULL, G_LOG_LEVEL_CRITICAL,
                      "setup_ctrlsocket(): Failed to assign %s to a socket (Error: %s)",
                      saddr.sun_path, strerror(errno));
                break;
            }
        }
    }
    else
    {
        g_log(NULL, G_LOG_LEVEL_CRITICAL,
              "setup_ctrlsocket(): Failed to open socket: %s", strerror(errno));
    }

    if (!retval)
    {
        if (ctrl_fd != -1)
        {
            close(ctrl_fd);
        }

        ctrl_fd = -1;
    }

    return retval;
}

gint ctrlsocket_get_session_id(void)
{
    return session_id;
}

void cleanup_ctrlsocket(void)
{
    if (ctrl_fd >= 0)
    {
        pthread_mutex_lock(&start_mutex);
        going = FALSE;
        pthread_cond_signal(&start_cond);
        pthread_mutex_unlock(&start_mutex);
        pthread_join(ctrlsocket_thread, NULL);
        close(ctrl_fd);
        unlink(socket_name);
        g_free(socket_name);
        ctrl_fd = -1;
    }
}

void start_ctrlsocket(void)
{
    pthread_mutex_lock(&start_mutex);
    started = TRUE;
    pthread_cond_signal(&start_cond);
    pthread_mutex_unlock(&start_mutex);
}

void ctrl_write_packet(gint fd, gpointer data, gint length)
{
    ServerPktHeader pkthdr;

    /* Not strictly necessary, but zeroes padding */
    memset(&pkthdr, 0, sizeof(pkthdr));
    pkthdr.version     = XMMS_PROTOCOL_VERSION;
    pkthdr.data_length = length;

    if (xmms_write_all(fd, &pkthdr, sizeof(ServerPktHeader)) < (ssize_t)sizeof(ServerPktHeader))
    {
        g_warning("ctrl_write_packet(): "
                  "Failed to send data: %s",
                  strerror(errno));
        return;
    }

    if (data && length > 0)
    {
        xmms_write_all(fd, data, length);
    }
}

static void ctrl_write_gint(gint fd, gint val)
{
    ctrl_write_packet(fd, &val, sizeof(gint));
}

static void ctrl_write_gfloat(gint fd, gfloat val)
{
    ctrl_write_packet(fd, &val, sizeof(gfloat));
}

static void ctrl_write_gboolean(gint fd, gboolean bool)
{
    ctrl_write_packet(fd, &bool, sizeof(gboolean));
}

static void ctrl_write_string(gint fd, gchar* string)
{
    ctrl_write_packet(fd, string, string ? strlen(string) + 1 : 0);
}

static void ctrl_ack_packet(PacketNode* pkt)
{
    ctrl_write_packet(pkt->fd, NULL, 0);
    close(pkt->fd);

    if (pkt->data)
    {
        g_free(pkt->data);
    }

    g_free(pkt);
}

void* ctrlsocket_func(void* arg)
{
    (void)             arg;
    fd_set             set;
    struct timeval     tv;
    struct sockaddr_un saddr;
    gint               res, fd, b, i;
    int                v[2];
    guint32            info[3];
    PacketNode*        pkt;
    socklen_t          len;
    gfloat             fval[11];
    size_t             pktlen;

    pthread_mutex_lock(&start_mutex);

    while (!started && going)
    {
        pthread_cond_wait(&start_cond, &start_mutex);
    }

    pthread_mutex_unlock(&start_mutex);

    while (going)
    {
        FD_ZERO(&set);
        FD_SET(ctrl_fd, &set);
        tv.tv_sec  = 0;
        tv.tv_usec = 100000;
        len        = sizeof(saddr);

        res        = select(ctrl_fd + 1, &set, NULL, NULL, &tv);

        if (res <= 0)
        {
            if (res == 0 || errno == EINTR || errno == EAGAIN)
            {
                continue;
            }

            break;
        }

        if ((fd = accept(ctrl_fd, (struct sockaddr*) &saddr, &len)) == -1)
        {
            continue;
        }

        if (!xmms_check_peer_uid(fd))
        {
            close(fd);
            continue;
        }

        tv.tv_sec  = 10;
        tv.tv_usec = 0;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        pkt = g_malloc0(sizeof(PacketNode));

        res = xmms_read_all(fd, &pkt->hdr, sizeof(ClientPktHeader));

        if (res < (int) sizeof(ClientPktHeader))
        {
            if (res < 0)
            {
                g_warning((errno == EAGAIN) ?
                          "ctrlsocket_func(): Timeout reading data" :
                          "ctrlsocket_func(): Error reading data");
            }
            else
            {
                g_warning("ctrlsocket_func(): Undersized data packet dropped");
                res = 0;
            }
        }

        if (res <= 0)
        {
            g_free(pkt);
            close(fd);
            continue;
        }

        if (pkt->hdr.data_length > MAX_DATA_SIZE)
        {
            g_free(pkt);
            close(fd);
            g_warning("ctrlsocket_func(): Oversized data packet dropped");
            continue;
        }

        if (pkt->hdr.data_length > 0)
        {
            pkt->data = g_malloc0(pkt->hdr.data_length + 1);

            if (xmms_read_all(fd, pkt->data, pkt->hdr.data_length) < (int)pkt->hdr.data_length)
            {
                g_free(pkt->data);
                g_free(pkt);
                close(fd);
                g_warning("ctrlsocket_func(): Incomplete data packet dropped");
                continue;
            }
        }

        pkt->fd = fd;
        pktlen  = pkt->hdr.data_length;

        switch (pkt->hdr.command)
        {
        case CMD_GET_VERSION:
            ctrl_write_gint(pkt->fd, 0x09a3);
            ctrl_ack_packet(pkt);
            break;
        case CMD_IS_PLAYING:
            ctrl_write_gboolean(pkt->fd, get_input_playing());
            ctrl_ack_packet(pkt);
            break;
        case CMD_IS_PAUSED:
            ctrl_write_gboolean(pkt->fd, get_input_paused());
            ctrl_ack_packet(pkt);
            break;
        case CMD_GET_PLAYLIST_POS:
            ctrl_write_gint(pkt->fd, get_playlist_position());
            ctrl_ack_packet(pkt);
            break;
        case CMD_GET_PLAYLIST_LENGTH:
            ctrl_write_gint(pkt->fd, get_playlist_length());
            ctrl_ack_packet(pkt);
            break;
        case CMD_GET_OUTPUT_TIME:
        {
            int time = input_get_time();

            if (time > 0)
            {
                ctrl_write_gint(pkt->fd, time);
            }
            else
            {
                ctrl_write_gint(pkt->fd, 0);
            }

            ctrl_ack_packet(pkt);
            break;
        }
        case CMD_GET_VOLUME:
            input_get_volume(&v[0], &v[1]);
            ctrl_write_packet(pkt->fd, v, sizeof(v));
            ctrl_ack_packet(pkt);
            break;
        case CMD_GET_BALANCE:
            input_get_volume(&v[0], &v[1]);

            if (v[0] > v[1] && v[0] != 0)
            {
                b = -100 + ((v[1] * 100) / v[0]);
            }
            else if (v[1] > v[0] && v[1] != 0)
            {
                b = 100 - ((v[0] * 100) / v[1]);
            }
            else
            {
                b = 0;
            }

            ctrl_write_gint(pkt->fd, b);
            ctrl_ack_packet(pkt);
            break;
        case CMD_GET_PLAYLIST_FILE:

            if (pkt->data && pktlen >= sizeof(guint32))
            {
                gchar* filename;
                filename = playlist_get_filename(*((guint32*) pkt->data));
                ctrl_write_string(pkt->fd, filename);
                g_free(filename);
            }
            else
            {
                ctrl_write_string(pkt->fd, NULL);
            }

            ctrl_ack_packet(pkt);
            break;
        case CMD_GET_PLAYLIST_TITLE:

            if (pkt->data && pktlen >= sizeof(guint32))
            {
                gchar* title;
                title = playlist_get_songtitle(*((guint32*) pkt->data));
                ctrl_write_string(pkt->fd, title);
                g_free(title);
            }
            else
            {
                ctrl_write_string(pkt->fd, NULL);
            }

            ctrl_ack_packet(pkt);
            break;
        case CMD_GET_PLAYLIST_TIME:

            if (pkt->data && pktlen >= sizeof(guint32))
            {
                ctrl_write_gint(pkt->fd, playlist_get_songtime(*((guint32*) pkt->data)));
            }
            else
            {
                ctrl_write_gint(pkt->fd, -1);
            }

            ctrl_ack_packet(pkt);
            break;
        case CMD_GET_INFO:
        {
            int rate, freq, chn;
            mainwin_get_song_info(&rate, &freq, &chn);
            info[0] = rate;
            info[1] = freq;
            info[2] = chn;
            ctrl_write_packet(pkt->fd, info, 3 * sizeof(gint));
            ctrl_ack_packet(pkt);
            break;
        }
        case CMD_GET_EQ_DATA:
        case CMD_SET_EQ_DATA:
            /* obsolete */
            ctrl_ack_packet(pkt);
            break;
        case CMD_PING:
            ctrl_ack_packet(pkt);
            break;
        case CMD_PLAYLIST_ADD:

            if (pkt->data)
            {
                guint32* dataptr = pkt->data;

                while (pktlen >= 4 && (len = *dataptr) > 0 && len < MAX_DATA_SIZE)
                {
                    size_t incr_words = (len + 3) / 4;
                    gchar* filename;

                    dataptr++;
                    pktlen -= 4;

                    if (incr_words * 4 > pktlen)
                    {
                        break;
                    }

                    filename = g_malloc0(len + 1);
                    memcpy(filename, dataptr, len);
                    playlist_add_url_string(filename);
                    g_free(filename);
                    pktlen  -= (incr_words * 4);
                    dataptr += incr_words;
                }
            }

            ctrl_ack_packet(pkt);
            break;
        case CMD_PLAYLIST_ADD_URL_STRING:

            if (pkt->data)
            {
                playlist_add_url_string(pkt->data);
            }

            ctrl_ack_packet(pkt);
            break;
        case CMD_PLAYLIST_INS_URL_STRING:

            if (pkt->data && pktlen >= sizeof(int))
            {
                int   pos = *(int*) pkt->data;
                char* ptr = pkt->data;
                ptr += sizeof(int);
                playlist_ins_url_string(ptr, pos);
            }

            ctrl_ack_packet(pkt);
            break;
        case CMD_PLAYLIST_DELETE:
        case CMD_PLAYLIST_CLEAR:
        case CMD_GET_SKIN:
            /*
             * These use the GUI or the skin: check_ctrlsocket() runs them
             * in the main thread and acknowledges them when they are done.
             */
            pthread_mutex_lock(&packet_list_mutex);
            packet_list = g_list_append(packet_list, pkt);
            pthread_mutex_unlock(&packet_list_mutex);
            break;
        case CMD_IS_MAIN_WIN:
            ctrl_write_gboolean(pkt->fd, cfg.player_visible);
            ctrl_ack_packet(pkt);
            break;
        case CMD_IS_PL_WIN:
            ctrl_write_gboolean(pkt->fd, cfg.playlist_visible);
            ctrl_ack_packet(pkt);
            break;
        case CMD_IS_EQ_WIN:
            ctrl_write_gboolean(pkt->fd, cfg.equalizer_visible);
            ctrl_ack_packet(pkt);
            break;
        case CMD_IS_REPEAT:
            ctrl_write_gboolean(pkt->fd, cfg.repeat);
            ctrl_ack_packet(pkt);
            break;
        case CMD_IS_SHUFFLE:
            ctrl_write_gboolean(pkt->fd, cfg.shuffle);
            ctrl_ack_packet(pkt);
            break;
        case CMD_GET_EQ:
            fval[0] = equalizerwin_get_preamp();

            for (i = 0; i < 10; i++)
            {
                fval[i + 1] = equalizerwin_get_band(i);
            }

            ctrl_write_packet(pkt->fd, fval, 11 * sizeof(gfloat));
            ctrl_ack_packet(pkt);
            break;
        case CMD_GET_EQ_PREAMP:
            ctrl_write_gfloat(pkt->fd, equalizerwin_get_preamp());
            ctrl_ack_packet(pkt);
            break;
        case CMD_GET_EQ_BAND:

            if (pkt->data && pktlen >= sizeof(guint32))
            {
                i = *((guint32*) pkt->data);
                ctrl_write_gfloat(pkt->fd, equalizerwin_get_band(i));
            }

            ctrl_ack_packet(pkt);
            break;
        default:
            /* Acknowledged now; check_ctrlsocket() runs it later */
            ctrl_write_packet(pkt->fd, NULL, 0);
            close(pkt->fd);
            pkt->fd     = -1;
            pthread_mutex_lock(&packet_list_mutex);
            packet_list = g_list_append(packet_list, pkt);
            pthread_mutex_unlock(&packet_list_mutex);
            break;
        }
    }

    going = started = FALSE;

    pthread_exit(NULL);
}

void check_ctrlsocket(void)
{
    GList*      pkt_list, * next;
    PacketNode* pkt;
    gpointer    data;
    int         v[2], i, num;
    size_t      pktlen;
    gboolean    tbool;
    gfloat*     fval, f;

    pthread_mutex_lock(&packet_list_mutex);

    for (pkt_list = packet_list; pkt_list; pkt_list = next)
    {
        pkt    = pkt_list->data;
        data   = pkt->data;
        pktlen = pkt->hdr.data_length;

        switch (pkt->hdr.command)
        {
        case CMD_PLAY:

            if (get_input_paused())
            {
                input_pause();
            }
            else if (get_playlist_length())
            {
                playlist_play();
            }
            else
            {
                mainwin_eject_pushed();
            }

            break;
        case CMD_PAUSE:
            input_pause();
            break;
        case CMD_STOP:
            input_stop();
            mainwin_clear_song_info();
            break;
        case CMD_PLAY_PAUSE:

            if (get_input_playing())
            {
                input_pause();
            }
            else
            {
                playlist_play();
            }

            break;
        case CMD_SET_PLAYLIST_POS:

            if (pktlen >= sizeof(gint32))
            {
                num = *((gint32*) data);

                if (num >= 0 && num < get_playlist_length())
                {
                    playlist_set_position(num);
                }
            }

            break;
        case CMD_JUMP_TO_TIME:

            if (pktlen >= sizeof(gint32))
            {
                num = *((gint32*) data);
                num = (num > 0) ? num : 0;

                if (playlist_get_current_length() > 0 &&
                    num < playlist_get_current_length())
                {
                    input_seek(num / 1000);
                }
            }

            break;
        case CMD_SET_VOLUME:

            if (pktlen >= 2 * sizeof(gint32))
            {
                v[0] = ((gint32*) data)[0];
                v[1] = ((gint32*) data)[1];

                for (i = 0; i < 2; i++)
                {
                    if (v[i] > 100)
                    {
                        v[i] = 100;
                    }

                    if (v[i] < 0)
                    {
                        v[i] = 0;
                    }
                }

                input_set_volume(v[0], v[1]);
            }

            break;
        case CMD_SET_SKIN:

            if (data)
            {
                load_skin(data);
            }

            break;
        case CMD_PL_WIN_TOGGLE:

            if (pktlen >= sizeof(gboolean))
            {
                tbool = *((gboolean*) data);
                playlistwin_show(!!tbool);
            }

            break;
        case CMD_EQ_WIN_TOGGLE:

            if (pktlen >= sizeof(gboolean))
            {
                tbool = *((gboolean*) data);
                equalizerwin_show(!!tbool);
            }

            break;
        case CMD_SHOW_PREFS_BOX:
            show_prefs_window();
            break;
        case CMD_TOGGLE_AOT:

            if (pktlen >= sizeof(gboolean))
            {
                tbool = *((gboolean*) data);
                mainwin_set_always_on_top(tbool);
            }

            break;
        case CMD_SHOW_ABOUT_BOX:
            break;
        case CMD_EJECT:
            mainwin_eject_pushed();
            break;
        case CMD_PLAYLIST_PREV:
            playlist_prev();
            break;
        case CMD_PLAYLIST_NEXT:
            playlist_next();
            break;
        case CMD_TOGGLE_REPEAT:
            mainwin_repeat_pushed(!cfg.repeat);
            tbutton_set_toggled(mainwin_repeat, util_action_get_active("repeat"));
            break;
        case CMD_TOGGLE_SHUFFLE:
            mainwin_shuffle_pushed(!cfg.shuffle);
            tbutton_set_toggled(mainwin_shuffle, util_action_get_active("shuffle"));
            break;
        case CMD_MAIN_WIN_TOGGLE:

            if (pktlen >= sizeof(gboolean))
            {
                tbool = *((gboolean*) data);
                mainwin_show(!!tbool);
            }

            break;
        case CMD_SET_EQ:

            if (pktlen >= 11 * sizeof(gfloat))
            {
                fval = (gfloat*) data;
                equalizerwin_set_preamp(fval[0]);

                for (i = 0; i < 10; i++)
                {
                    equalizerwin_set_band(i, fval[i + 1]);
                }
            }

            break;
        case CMD_SET_EQ_PREAMP:

            if (pktlen >= sizeof(gfloat))
            {
                f = *((gfloat*) data);
                equalizerwin_set_preamp(f);
            }

            break;
        case CMD_SET_EQ_BAND:

            if (pktlen >= sizeof(gint) + sizeof(gfloat))
            {
                i = *((gint*) data);
                f = *((gfloat*) ((gchar*)data + sizeof(gint)));
                equalizerwin_set_band(i, f);
            }

            break;
        case CMD_PLAYLIST_DELETE:

            if (data && pktlen >= sizeof(guint32))
            {
                playlist_delete_index(*((guint32*) data));
            }

            break;
        case CMD_PLAYLIST_CLEAR:
            playlist_clear();
            mainwin_clear_song_info();
            mainwin_set_info_text();
            break;
        case CMD_GET_SKIN:
            ctrl_write_string(pkt->fd, skin->path);
            break;
        case CMD_QUIT:
            /*
             * We unlock the packet_list_mutex to
             * avoid that cleanup_ctrlsocket() can
             * deadlock, mainwin_quit_cb() will
             * never return anyway, so this will
             * work ok.
             */
            pthread_mutex_unlock(&packet_list_mutex);
            mainwin_quit_cb();
            break;
        default:
            g_log(NULL, G_LOG_LEVEL_MESSAGE, "Unknown socket command received");
            break;
        }

        /* Commands that wait for their acknowledgement */
        if (pkt->fd >= 0)
        {
            ctrl_write_packet(pkt->fd, NULL, 0);
            close(pkt->fd);
        }

        next        = g_list_next(pkt_list);
        packet_list = g_list_remove_link(packet_list, pkt_list);
        g_list_free_1(pkt_list);

        if (pkt->data)
        {
            g_free(pkt->data);
        }

        g_free(pkt);
    }

    pthread_mutex_unlock(&packet_list_mutex);
}
