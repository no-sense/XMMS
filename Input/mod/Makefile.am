if HAVE_MOD

lib_LTLIBRARIES = libmod.la

endif

libdir = $(plugindir)/$(INPUT_PLUGIN_DIR)

AM_CPPFLAGS = @GTK_CFLAGS@ @LIBMIKMOD_CFLAGS@ -I$(top_srcdir)
libmod_la_LDFLAGS = @PLUGIN_LDFLAGS@
libmod_la_LIBADD = @GTK_LIBS@ @PTHREAD_LIBS@ \
@LIBMIKMOD_LIBS@ 

libmod_la_SOURCES = drv_xmms.c mod-plugin.h plugin.c mod.xpm

