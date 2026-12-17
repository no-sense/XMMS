AUTOMAKE_OPTIONS = foreign
xmmsincludedir = $(includedir)/xmms

lib_LTLIBRARIES = libxmms.la

libxmms_la_LDFLAGS = -export-dynamic -version-info $(LIBXMMS_MAJOR_VERSION):$(LIBXMMS_MINOR_VERSION):$(LIBXMMS_MICRO_VERSION)
libxmms_la_LIBADD = @GTK_LIBS@ @POSIX_LIBS@
AM_CPPFLAGS = @GTK_CFLAGS@ -I$(top_srcdir)

libxmms_la_SOURCES = \
configfile.c configfile.h \
xmmsctrl.c xmmsctrl.h \
dirbrowser.c dirbrowser.h \
util.c util.h \
formatter.c formatter.h \
titlestring.c titlestring.h \
xconvert.c xconvert.h \
resampler.h

# xmms_convert_resample(): libsamplerate (resampler_lsr.c) or built in (resampler.c)
if USE_SAMPLERATE
libxmms_la_SOURCES += resampler_lsr.c
libxmms_la_LIBADD  += @SAMPLERATE_LIBS@
AM_CPPFLAGS        += @SAMPLERATE_CFLAGS@
else
libxmms_la_SOURCES += resampler.c
endif

xmmsinclude_HEADERS = configfile.h xmmsctrl.h dirbrowser.h util.h formatter.h titlestring.h

