lib_LTLIBRARIES = libsurround.la

libdir = $(plugindir)/$(EFFECT_PLUGIN_DIR)

libsurround_la_LDFLAGS = @PLUGIN_LDFLAGS@
libsurround_la_LIBADD = @GTK_LIBS@ -lm

libsurround_la_SOURCES = surround.c

AM_CPPFLAGS = @GTK_CFLAGS@ -I$(top_srcdir)
