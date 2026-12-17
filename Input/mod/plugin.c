/*
 * libmikmod for xmms
 *
 * Modified mikmod lib 2/1/99 for xmms by J. Nick Koston (BlueDraco)
 *
 * Current Version 0.9.9
 *
 * Changes: (1) 2/1/99 Inital Build / Release
 * (2) 2/2/99 Psychotron fixed a small problem w/interfacing
 * (3) 2/2/99 Shows Channels in spectrum analyzer
 * (4) 2/2/99 Fixed the infinate loop problem, and the absured channel
 * value problem, removed the mod_going stuff
 * (5) 2/2/99 Added back in mod_going (it is needed)
 * (6) 2/2/99 Repaired SEGV on playlist goes to next song, bad
 * printf when the mod cannot be loaded and xmms is in repeat mode.
 * Also made the absured channel display code work
 * (7) 2/5/99 Removed some old useless stuff
 * (8) 2/5/99 Added about -- (doesn't work .. not in xmms yet)
 * (9) 2/8/99 Added configure -- (about and configure work now w/a2)
 *
 */

#include "xmms/i18n.h"
#include "mod-plugin.h"
#include "libxmms/configfile.h"
#include "libxmms/util.h"
#include "libxmms/titlestring.h"
#include <gtk/gtk.h>

#include "mod.xpm"

static void  init(void);
static int   is_our_file(char* filename);
extern InputPlugin mod_ip;
static void  play_file(char* filename);
static int   get_time(void);
static void  stop(void);
static void* play_loop(void* arg);
static void  mod_pause(short p);
static void  seek(int time);
static void  aboutbox(void);
static void  get_song_info(char* filename, char** title, int* length);
static void  configure();
static void  config_ok(GtkWidget* widget, gpointer data);

static pthread_t decode_thread;

MODConfig        mod_cfg;
extern gboolean  mod_xmms_audio_error;

/* current module */
static MODULE* mf = NULL;

/* module parameters */
static gboolean   cfg_extspd  = 1;  /* Extended Speed enable */
static gboolean   cfg_panning = 1;  /* DMP panning enable (8xx effects) */
static gboolean   cfg_wrap    = 0;  /* auto song-wrapping disable */
static gboolean   cfg_loop    = 0;  /* allow module to loop */
gboolean          mod_going   = 1;

static GtkWidget* Res_16, * Res_8, * Chan_ST, * Chan_MO;

static GtkWidget* Sample_44, * Sample_22, * Sample_11, * Curious_Check, * Surrond_Check, * Fadeout_Check,
                * Interp_Check;

static GtkAdjustment* pansep_adj;

static GtkWidget*     mod_conf_window = NULL, * about_window = NULL;

static void* play_loop(void* arg);
static void  config_ok(GtkWidget* widget, gpointer data);

static void aboutbox()
{
    GtkWidget* dialog_vbox1;
    GtkWidget* hbox1;
    GtkWidget* label1;
    GtkWidget* dialog_action_area1;
    GtkWidget* about_exit;
    GtkWidget* pixmapwid;
    GdkPixbuf* pixbuf;

    if (!about_window)
    {
        about_window = gtk_dialog_new();
        g_object_set_data(G_OBJECT(about_window), "about_window", about_window);
        gtk_window_set_title(GTK_WINDOW(about_window), _("About mikmod plugin"));
        gtk_window_set_resizable(GTK_WINDOW(about_window), FALSE);
        gtk_window_set_position(GTK_WINDOW(about_window), GTK_WIN_POS_MOUSE);
        g_signal_connect(G_OBJECT(about_window), "destroy", G_CALLBACK(gtk_widget_destroyed), &about_window);
        gtk_container_set_border_width(GTK_CONTAINER(about_window), 10);

        dialog_vbox1 = gtk_dialog_get_content_area(GTK_DIALOG(about_window));
        g_object_set_data(G_OBJECT(about_window), "dialog_vbox1", dialog_vbox1);
        gtk_widget_show(dialog_vbox1);
        gtk_container_set_border_width(GTK_CONTAINER(dialog_vbox1), 5);

        hbox1 = gtk_hbox_new(FALSE, 0);
        g_object_set_data(G_OBJECT(about_window), "hbox1", hbox1);
        gtk_widget_show(hbox1);
        gtk_box_pack_start(GTK_BOX(dialog_vbox1), hbox1, TRUE, TRUE, 0);
        gtk_container_set_border_width(GTK_CONTAINER(hbox1), 5);
        gtk_widget_realize(about_window);

        pixbuf    = gdk_pixbuf_new_from_xpm_data((const char**) mod_xpm);
        pixmapwid = gtk_image_new_from_pixbuf(pixbuf);
        g_object_unref(pixbuf);

        gtk_widget_show(pixmapwid);
        gtk_box_pack_start(GTK_BOX(hbox1), pixmapwid, TRUE, TRUE, 0);

        label1 =
            gtk_label_new(_(
                              "Mikmod Plugin\nhttp://www.multimania.com/miodrag/mikmod/\nPorted to xmms by J. Nick Koston"));
        g_object_set_data(G_OBJECT(about_window), "label1", label1);
        gtk_widget_show(label1);
        gtk_box_pack_start(GTK_BOX(hbox1), label1, TRUE, TRUE, 0);

        dialog_action_area1 = gtk_dialog_get_action_area(GTK_DIALOG(about_window));
        g_object_set_data(G_OBJECT(about_window), "dialog_action_area1", dialog_action_area1);
        gtk_widget_show(dialog_action_area1);
        gtk_container_set_border_width(GTK_CONTAINER(dialog_action_area1), 10);

        about_exit = gtk_button_new_with_label(_("Ok"));
        g_signal_connect_swapped(G_OBJECT(about_exit), "clicked",
                                 G_CALLBACK(gtk_widget_destroy),
                                 G_OBJECT(about_window));

        g_object_set_data(G_OBJECT(about_window), "about_exit", about_exit);
        gtk_widget_show(about_exit);
        gtk_box_pack_start(GTK_BOX(dialog_action_area1), about_exit, TRUE, TRUE, 0);

        gtk_widget_show(about_window);
    }
    else
    {
        gtk_window_present(GTK_WINDOW(about_window));
    }
}

static void stop(void)
{
    if (mod_going)
    {
        mod_going = 0;
        pthread_join(decode_thread, NULL);
    }
}

static void seek(int time)
{
    (void) time;
    /*
     * We need to seek in pattrens somehow
     * can't seek by time only by X pattrens on way or the other
     *
     * Player_NextPosition ();
     * Player_PrevPosition ();
     *
     */
    return;
}

static void mod_pause(short p)
{
    mod_ip.output->pause(p);
}

static int get_time(void)
{
    if (mod_xmms_audio_error)
    {
        return -2;
    }

    if (!mod_going)
    {
        return -1;
    }

    if (!Player_Active() && !mod_ip.output->buffer_playing())
    {
        return -1;
    }

    return mod_ip.output->output_time();
}

InputPlugin* get_iplugin_info(void)
{
    mod_ip.description = g_strdup_printf(_("MikMod Player %s"), VERSION);
    return &mod_ip;
}

static void init(void)
{
    ConfigFile* cfg;

    md_device               = 0;    /* standard device: autodetect */
    md_reverb               = 0;    /* Reverb (max 15) */

    mod_cfg.mixing_freq     = SAMPLE_FREQ_44;
    mod_cfg.volumefadeout   = 0;
    mod_cfg.surround        = 0;
    mod_cfg.force8bit       = 0;
    mod_cfg.hidden_patterns = 0;
    mod_cfg.force_mono      = 0;
    mod_cfg.interpolation   = TRUE;
    mod_cfg.def_pansep      = 64;

    if ((cfg = xmms_cfg_open_default_file()) != NULL)
    {
        xmms_cfg_read_int(cfg, "MIKMOD", "mixing_freq", &mod_cfg.mixing_freq);
        xmms_cfg_read_int(cfg, "MIKMOD", "volumefadeout", &mod_cfg.volumefadeout);
        xmms_cfg_read_int(cfg, "MIKMOD", "surround", &mod_cfg.surround);
        xmms_cfg_read_int(cfg, "MIKMOD", "force8bit", &mod_cfg.force8bit);
        xmms_cfg_read_int(cfg, "MIKMOD", "hidden_patterns", &mod_cfg.hidden_patterns);
        xmms_cfg_read_int(cfg, "MIKMOD", "force_mono", &mod_cfg.force_mono);
        xmms_cfg_read_int(cfg, "MIKMOD", "interpolation", &mod_cfg.interpolation);
        xmms_cfg_read_int(cfg, "MIKMOD", "default_panning", &mod_cfg.def_pansep);
        xmms_cfg_free(cfg);
    }

    MikMod_RegisterAllLoaders();
    MikMod_RegisterDriver(&drv_xmms);
}

static int is_our_file(char* filename)
{
    char* ext, * tmp;

    tmp = strrchr(filename, '/');
    ext = strrchr(filename, '.');

    if (ext)
    {
        if (!strcasecmp(ext, ".669"))
        {
            return 1;
        }

        if (!strcasecmp(ext, ".amf"))
        {
            return 1;
        }

        if (!strcasecmp(ext, ".dsm"))
        {
            return 1;
        }

        if (!strcasecmp(ext, ".far"))
        {
            return 1;
        }

        if (!strcasecmp(ext, ".it"))
        {
            return 1;
        }

        if (!strcasecmp(ext, ".m15"))
        {
            return 1;
        }

        if (!strcasecmp(ext, ".med"))
        {
            return 1;
        }

        if (!strcasecmp(ext, ".mod"))
        {
            return 1;
        }

        if (!strcasecmp(ext, ".mtm"))
        {
            return 1;
        }

        if (!strcasecmp(ext, ".s3m"))
        {
            return 1;
        }

        if (!strcasecmp(ext, ".stm"))
        {
            return 1;
        }

        if (!strcasecmp(ext, ".ult"))
        {
            return 1;
        }

        if (!strcasecmp(ext, ".xm"))
        {
            return 1;
        }

        if (!strcasecmp(ext, ".imf"))
        {
            return 1;
        }

        if (!strcasecmp(ext, ".gdm"))
        {
            return 1;
        }

        if (!strcasecmp(ext, ".stx"))
        {
            return 1;
        }
    }

    if (tmp)
    {
        if (!strncasecmp("/mod.", tmp, 5))
        {
            return 1;
        }
    }

    return 0;
}

static gchar* get_title(gchar* filename)
{
    TitleInput* input;
    gchar*      temp, * ext, * title, * dir;

    temp = Player_LoadTitle(filename);

    if (temp != NULL && *temp != '\0')
    {
        title = g_strdup(temp);
    }
    else
    {
        XMMS_NEW_TITLEINPUT(input);

        /* %f: name without extension, %e: extension, %F: directory ending in / */
        dir              = g_path_get_dirname(filename);
        input->file_name = g_path_get_basename(filename);
        ext              = strrchr((gchar*) input->file_name, '.');

        if (ext && ext != input->file_name)
        {
            *ext++ = '\0';
        }
        else
        {
            ext = NULL;
        }

        input->file_ext  = ext;
        input->file_path = g_str_has_suffix(dir, "/") ? g_strdup(dir) : g_strconcat(dir, "/", NULL);
        g_free(dir);

        title = xmms_get_titlestring(xmms_get_gentitle_format(),
                                     input);

        if (title == NULL)
        {
            title = g_strdup(input->file_name);
        }

        g_free((gchar*) input->file_name);
        g_free(input->file_path);
        g_free(input);
    }

    MikMod_free(temp);

    return title;
}

static void get_song_info(char* filename, char** title, int* length)
{
    (*title)  = get_title(filename);
    (*length) = -1;
}

static void play_file(char* filename)
{
    int   cfg_maxchn = 128;
    int   uservolume = 128;
    int   channelcnt = 1;
    char *title;
    FILE* f;

    if (!(f = fopen(filename, "rb")))
    {
        mod_going = 0;
        return;
    }

    fclose(f);

    mod_xmms_audio_error = FALSE;
    mod_going            = 1;

    switch (mod_cfg.mixing_freq)
    {
    case SAMPLE_FREQ_22:
        md_mixfreq = 22050;                     /* 1:2 mixing freq */
        break;
    case SAMPLE_FREQ_11:
        md_mixfreq = 11025;                     /* 1:4 mixing freq */
        break;
    default:
        md_mixfreq = 44100;                     /* standard mixing freq */
        break;
    }

    md_mode = DMODE_SOFT_MUSIC;

    if ((mod_cfg.surround == 1))
    {
        md_mode |= DMODE_SURROUND;
    }

    if ((mod_cfg.force8bit == 0))
    {
        md_mode |= DMODE_16BITS;
    }

    if ((mod_cfg.force_mono == 0))
    {
        channelcnt = DMODE_STEREO;
        md_mode   |= DMODE_STEREO;
    }

    if ((mod_cfg.interpolation == 1))
    {
        md_mode |= DMODE_INTERP;
    }

    md_pansep = mod_cfg.def_pansep;

    MikMod_Init("");

    if (!(mf = Player_Load(filename, cfg_maxchn, mod_cfg.hidden_patterns)))
    {
        mod_ip.set_info_text(_("Couldn't load mod"));
        mod_going = 0;
        MikMod_Exit();
        return;
    }

    mf->extspd  = cfg_extspd;
    mf->panflag = cfg_panning;
    mf->wrap    = cfg_wrap;
    mf->loop    = cfg_loop;
    mf->fadeout = mod_cfg.volumefadeout;

    Player_Start(mf);

    if (mf->volume > uservolume)
    {
        Player_SetVolume(uservolume);
    }

    /* mods are in patterns .. you need to be able to seek
     * back and forth from patterns */

    if (mf->songname && *(mf->songname))
    {
        title = g_strdup(mf->songname);
    }
    else
    {
        title = get_title(filename);
    }

    mod_ip.set_info(title, -1, ((mf->bpm * 1000)), md_mixfreq, channelcnt);
    g_free(title);
    pthread_create(&decode_thread, NULL, play_loop, NULL);
    return;
}

static void* play_loop(void* arg)
{
    (void) arg;

    while (mod_going)
    {
        if (Player_Active())
        {
            drv_xmms.Update();
        }
        else
        {
            xmms_usleep(10000);
        }
    }

    Player_Stop();              /* stop playing */
    Player_Free(mf);            /* and free the module */

    mod_going = 0;
    MikMod_Exit();
    pthread_exit(NULL);
}

static void configure()
{
    GtkWidget* notebook1, * vbox, * vbox1, * hbox1, * Resolution_Frame, * vbox4;
    GSList*    resolution_group = NULL, * vbox5_group = NULL;
    GtkWidget* Channels_Frame, * vbox5, * Downsample_Frame, * vbox3;
    GSList*    sample_group = NULL;
    GtkWidget* vbox6, * Quality_Label, * Options_Label;
    GtkWidget* pansep_label, * pansep_hscale;
    GtkWidget* bbox, * ok, * cancel;

    if (!mod_conf_window)
    {
        mod_conf_window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
        g_object_set_data(G_OBJECT(mod_conf_window), "mod_conf_window", mod_conf_window);
        gtk_window_set_title(GTK_WINDOW(mod_conf_window), _("MikMod Configuration"));
        gtk_window_set_resizable(GTK_WINDOW(mod_conf_window), FALSE);
        gtk_window_set_position(GTK_WINDOW(mod_conf_window), GTK_WIN_POS_MOUSE);
        g_signal_connect(G_OBJECT(mod_conf_window), "destroy", G_CALLBACK(gtk_widget_destroyed),
                         &mod_conf_window);
        gtk_container_set_border_width(GTK_CONTAINER(mod_conf_window), 10);

        vbox = gtk_vbox_new(FALSE, 10);
        gtk_container_add(GTK_CONTAINER(mod_conf_window), vbox);

        notebook1 = gtk_notebook_new();
        g_object_set_data(G_OBJECT(mod_conf_window), "notebook1", notebook1);
        gtk_widget_show(notebook1);
        gtk_box_pack_start(GTK_BOX(vbox), notebook1, TRUE, TRUE, 0);
        gtk_container_set_border_width(GTK_CONTAINER(notebook1), 3);

        vbox1 = gtk_vbox_new(FALSE, 0);
        g_object_set_data(G_OBJECT(mod_conf_window), "vbox1", vbox1);
        gtk_widget_show(vbox1);

        hbox1 = gtk_hbox_new(FALSE, 0);
        g_object_set_data(G_OBJECT(mod_conf_window), "hbox1", hbox1);
        gtk_widget_show(hbox1);
        gtk_box_pack_start(GTK_BOX(vbox1), hbox1, TRUE, TRUE, 0);

        Resolution_Frame = gtk_frame_new(_("Resolution:"));
        g_object_set_data(G_OBJECT(mod_conf_window), "Resolution_Frame", Resolution_Frame);
        gtk_widget_show(Resolution_Frame);
        gtk_box_pack_start(GTK_BOX(hbox1), Resolution_Frame, TRUE, TRUE, 0);
        gtk_container_set_border_width(GTK_CONTAINER(Resolution_Frame), 5);

        vbox4 = gtk_vbox_new(FALSE, 0);
        g_object_set_data(G_OBJECT(mod_conf_window), "vbox4", vbox4);
        gtk_widget_show(vbox4);
        gtk_container_add(GTK_CONTAINER(Resolution_Frame), vbox4);

        Res_16           = gtk_radio_button_new_with_label(resolution_group, _("16 bit"));
        resolution_group = gtk_radio_button_get_group(GTK_RADIO_BUTTON(Res_16));
        g_object_set_data(G_OBJECT(mod_conf_window), "Res_16", Res_16);
        gtk_widget_show(Res_16);
        gtk_box_pack_start(GTK_BOX(vbox4), Res_16, TRUE, TRUE, 0);

        if (mod_cfg.force8bit == 0)
        {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Res_16), TRUE);
        }

        Res_8            = gtk_radio_button_new_with_label(resolution_group, _("8 bit"));
        resolution_group = gtk_radio_button_get_group(GTK_RADIO_BUTTON(Res_8));
        g_object_set_data(G_OBJECT(mod_conf_window), "Res_8", Res_8);
        gtk_widget_show(Res_8);
        gtk_box_pack_start(GTK_BOX(vbox4), Res_8, TRUE, TRUE, 0);

        if (mod_cfg.force8bit == 1)
        {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Res_8), TRUE);
        }

        Channels_Frame = gtk_frame_new(_("Channels:"));
        g_object_set_data(G_OBJECT(mod_conf_window), "Channels_Frame", Channels_Frame);
        gtk_widget_show(Channels_Frame);
        gtk_box_pack_start(GTK_BOX(hbox1), Channels_Frame, TRUE, TRUE, 0);
        gtk_container_set_border_width(GTK_CONTAINER(Channels_Frame), 5);

        vbox5 = gtk_vbox_new(FALSE, 0);
        g_object_set_data(G_OBJECT(mod_conf_window), "vbox5", vbox5);
        gtk_widget_show(vbox5);
        gtk_container_add(GTK_CONTAINER(Channels_Frame), vbox5);

        Chan_ST     = gtk_radio_button_new_with_label(vbox5_group, _("Stereo"));
        vbox5_group = gtk_radio_button_get_group(GTK_RADIO_BUTTON(Chan_ST));
        g_object_set_data(G_OBJECT(mod_conf_window), "Chan_ST", Chan_ST);
        gtk_widget_show(Chan_ST);
        gtk_box_pack_start(GTK_BOX(vbox5), Chan_ST, TRUE, TRUE, 0);

        if (mod_cfg.force_mono == 0)
        {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Chan_ST), TRUE);
        }

        Chan_MO     = gtk_radio_button_new_with_label(vbox5_group, _("Mono"));
        vbox5_group = gtk_radio_button_get_group(GTK_RADIO_BUTTON(Chan_MO));
        g_object_set_data(G_OBJECT(mod_conf_window), "Chan_MO", Chan_MO);
        gtk_widget_show(Chan_MO);
        gtk_box_pack_start(GTK_BOX(vbox5), Chan_MO, TRUE, TRUE, 0);

        if (mod_cfg.force_mono == 1)
        {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Chan_MO), TRUE);
        }

        Downsample_Frame = gtk_frame_new(_("Downsample:"));
        g_object_set_data(G_OBJECT(mod_conf_window), "Downsample_Frame", Downsample_Frame);
        gtk_widget_show(Downsample_Frame);
        gtk_box_pack_start(GTK_BOX(vbox1), Downsample_Frame, TRUE, TRUE, 0);
        gtk_container_set_border_width(GTK_CONTAINER(Downsample_Frame), 5);

        vbox3 = gtk_vbox_new(FALSE, 0);
        g_object_set_data(G_OBJECT(mod_conf_window), "vbox3", vbox3);
        gtk_widget_show(vbox3);
        gtk_container_add(GTK_CONTAINER(Downsample_Frame), vbox3);

        Sample_44    = gtk_radio_button_new_with_label(sample_group, _("1:1 (44 kHz)"));
        sample_group = gtk_radio_button_get_group(GTK_RADIO_BUTTON(Sample_44));
        g_object_set_data(G_OBJECT(mod_conf_window), "Sample_44", Sample_44);
        gtk_widget_show(Sample_44);
        gtk_box_pack_start(GTK_BOX(vbox3), Sample_44, TRUE, TRUE, 0);

        if (mod_cfg.mixing_freq == SAMPLE_FREQ_44)
        {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Sample_44), TRUE);
        }

        Sample_22    = gtk_radio_button_new_with_label(sample_group, _("1:2 (22 kHz)"));
        sample_group = gtk_radio_button_get_group(GTK_RADIO_BUTTON(Sample_22));
        g_object_set_data(G_OBJECT(mod_conf_window), "Sample_22", Sample_22);
        gtk_widget_show(Sample_22);
        gtk_box_pack_start(GTK_BOX(vbox3), Sample_22, TRUE, TRUE, 0);

        if (mod_cfg.mixing_freq == SAMPLE_FREQ_22)
        {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Sample_22), TRUE);
        }

        Sample_11    = gtk_radio_button_new_with_label(sample_group, _("1:4 (11 kHz)"));
        sample_group = gtk_radio_button_get_group(GTK_RADIO_BUTTON(Sample_11));
        g_object_set_data(G_OBJECT(mod_conf_window), "Sample_11", Sample_11);
        gtk_widget_show(Sample_11);
        gtk_box_pack_start(GTK_BOX(vbox3), Sample_11, TRUE, TRUE, 0);

        if (mod_cfg.mixing_freq == SAMPLE_FREQ_11)
        {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Sample_11), TRUE);
        }

        vbox6 = gtk_vbox_new(FALSE, 0);
        g_object_set_data(G_OBJECT(mod_conf_window), "vbox6", vbox6);
        gtk_widget_show(vbox6);

        Curious_Check = gtk_check_button_new_with_label(_("Look for hidden patterns in modules "));
        g_object_set_data(G_OBJECT(mod_conf_window), "Curious_Check", Curious_Check);
        gtk_widget_show(Curious_Check);
        gtk_box_pack_start(GTK_BOX(vbox6), Curious_Check, TRUE, TRUE, 0);

        if (mod_cfg.hidden_patterns == 1)
        {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Curious_Check), TRUE);
        }

        Surrond_Check = gtk_check_button_new_with_label(_("Use surround mixing"));
        g_object_set_data(G_OBJECT(mod_conf_window), "Surround_Check", Surrond_Check);
        gtk_widget_show(Surrond_Check);
        gtk_box_pack_start(GTK_BOX(vbox6), Surrond_Check, TRUE, TRUE, 0);

        if (mod_cfg.surround == 1)
        {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Surrond_Check), TRUE);
        }

        Fadeout_Check = gtk_check_button_new_with_label(_("Force volume fade at the end of the module"));
        g_object_set_data(G_OBJECT(mod_conf_window), "Fadeout_Check", Fadeout_Check);
        gtk_widget_show(Fadeout_Check);
        gtk_box_pack_start(GTK_BOX(vbox6), Fadeout_Check, TRUE, TRUE, 0);

        if (mod_cfg.volumefadeout == 1)
        {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Fadeout_Check), TRUE);
        }

        Interp_Check = gtk_check_button_new_with_label(_("Use interpolation"));
        g_object_set_data(G_OBJECT(mod_conf_window), "Interp_Check", Interp_Check);
        gtk_widget_show(Interp_Check);
        gtk_box_pack_start(GTK_BOX(vbox6), Interp_Check, TRUE, TRUE, 0);

        if (mod_cfg.interpolation == 1)
        {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(Interp_Check), TRUE);
        }

        pansep_label = gtk_label_new(_("Default panning separation"));
        gtk_widget_show(pansep_label);
        gtk_box_pack_start(GTK_BOX(vbox6), pansep_label, TRUE, TRUE, 0);

        pansep_adj    = gtk_adjustment_new(mod_cfg.def_pansep, 0.0, 129.0, 1.0, 8.0, 1.0);
        pansep_hscale = gtk_hscale_new(GTK_ADJUSTMENT(pansep_adj));
        gtk_scale_set_digits(GTK_SCALE(pansep_hscale), 0);
        gtk_scale_set_draw_value(GTK_SCALE(pansep_hscale), TRUE);
        gtk_scale_set_value_pos(GTK_SCALE(pansep_hscale), GTK_POS_BOTTOM);
        gtk_widget_show(pansep_hscale);
        gtk_box_pack_start(GTK_BOX(vbox6), pansep_hscale, TRUE, TRUE, 0);

        Quality_Label = gtk_label_new(_("Quality"));
        g_object_set_data(G_OBJECT(mod_conf_window), "Quality_Label", Quality_Label);
        gtk_widget_show(Quality_Label);
        gtk_notebook_append_page(GTK_NOTEBOOK(notebook1), vbox1, Quality_Label);

        Options_Label = gtk_label_new(_("Options"));
        g_object_set_data(G_OBJECT(mod_conf_window), "Options_Label", Options_Label);
        gtk_widget_show(Options_Label);
        gtk_notebook_append_page(GTK_NOTEBOOK(notebook1), vbox6, Options_Label);

        bbox = gtk_hbutton_box_new();
        gtk_button_box_set_layout(GTK_BUTTON_BOX(bbox), GTK_BUTTONBOX_END);
        gtk_box_set_spacing(GTK_BOX(bbox), 5);
        gtk_box_pack_start(GTK_BOX(vbox), bbox, FALSE, FALSE, 0);

        ok = gtk_button_new_with_label(_("Ok"));
        g_signal_connect(G_OBJECT(ok), "clicked", G_CALLBACK(config_ok), NULL);
        gtk_widget_set_can_default(ok, TRUE);
        gtk_box_pack_start(GTK_BOX(bbox), ok, TRUE, TRUE, 0);
        gtk_widget_show(ok);
        gtk_widget_grab_default(ok);

        cancel = gtk_button_new_with_label(_("Cancel"));
        g_signal_connect_swapped(G_OBJECT(cancel), "clicked", G_CALLBACK(gtk_widget_destroy),
                                 G_OBJECT(mod_conf_window));
        gtk_widget_set_can_default(cancel, TRUE);
        gtk_box_pack_start(GTK_BOX(bbox), cancel, TRUE, TRUE, 0);
        gtk_widget_show(cancel);

        gtk_widget_show(bbox);

        gtk_widget_show(vbox);
        gtk_widget_show(mod_conf_window);
    }
    else
    {
        gtk_window_present(GTK_WINDOW(mod_conf_window));
    }
}

static void config_ok(GtkWidget* widget, gpointer data)
{
    (void) widget;
    (void) data;
    ConfigFile* cfg;
    gchar*      filename;

    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(Res_8)))
    {
        mod_cfg.force8bit = 1;
    }
    else
    {
        mod_cfg.force8bit = 0;
    }

    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(Chan_MO)))
    {
        mod_cfg.force_mono = 1;
    }
    else
    {
        mod_cfg.force_mono = 0;
    }

    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(Sample_22)))
    {
        mod_cfg.mixing_freq = SAMPLE_FREQ_22;
    }
    else if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(Sample_11)))
    {
        mod_cfg.mixing_freq = SAMPLE_FREQ_11;
    }
    else
    {
        mod_cfg.mixing_freq = SAMPLE_FREQ_44;
    }

    mod_cfg.hidden_patterns = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(Curious_Check));
    mod_cfg.surround        = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(Surrond_Check));
    mod_cfg.volumefadeout   = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(Fadeout_Check));
    mod_cfg.interpolation   = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(Interp_Check));

    mod_cfg.def_pansep      = (guchar)gtk_adjustment_get_value(GTK_ADJUSTMENT(pansep_adj));
    md_pansep               = mod_cfg.def_pansep;

    filename                = g_strconcat(g_get_home_dir(), "/.xmms/config", NULL);
    cfg                     = xmms_cfg_open_file(filename);

    if (!cfg)
    {
        cfg = xmms_cfg_new();
    }

    xmms_cfg_write_int(cfg, "MIKMOD", "mixing_freq", mod_cfg.mixing_freq);
    xmms_cfg_write_int(cfg, "MIKMOD", "volumefadeout", mod_cfg.volumefadeout);
    xmms_cfg_write_int(cfg, "MIKMOD", "surround", mod_cfg.surround);
    xmms_cfg_write_int(cfg, "MIKMOD", "force8bit", mod_cfg.force8bit);
    xmms_cfg_write_int(cfg, "MIKMOD", "hidden_patterns", mod_cfg.hidden_patterns);
    xmms_cfg_write_int(cfg, "MIKMOD", "force_mono", mod_cfg.force_mono);
    xmms_cfg_write_int(cfg, "MIKMOD", "interpolation", mod_cfg.interpolation);
    xmms_cfg_write_int(cfg, "MIKMOD", "default_panning", mod_cfg.def_pansep);

    xmms_cfg_write_file(cfg, filename);
    xmms_cfg_free(cfg);
    g_free(filename);
    gtk_widget_destroy(mod_conf_window);
}

InputPlugin mod_ip =
{
    NULL,
    NULL,
    NULL,     /* Description */
    init,
    aboutbox,
    configure,
    is_our_file,
    NULL,
    play_file,
    stop,
    mod_pause,
    seek,
    NULL,
    get_time,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    get_song_info,
    NULL,                       /* file_info_box */
    NULL
};
