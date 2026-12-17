dnl Process this file with autoreconf -fi to produce a configure script.
AC_INIT([xmms],[1.3.0])
AC_CONFIG_SRCDIR([xmms/main.c])
AC_CONFIG_MACRO_DIR([m4])
AC_CANONICAL_HOST

AC_CONFIG_HEADERS([config.h xmms/i18n.h])

AM_INIT_AUTOMAKE([foreign subdir-objects -Wno-portability])
AM_MAINTAINER_MODE([enable])

dnl libxmms libtool version:
LIBXMMS_MAJOR_VERSION=0
LIBXMMS_MINOR_VERSION=0
LIBXMMS_MICRO_VERSION=0
AC_SUBST(LIBXMMS_MAJOR_VERSION)
AC_SUBST(LIBXMMS_MINOR_VERSION)
AC_SUBST(LIBXMMS_MICRO_VERSION)

AC_ARG_ENABLE( one-plugin-dir,
[  --enable-one-plugin-dir  use a single plugin dir @<:@default=no@:>@],,
		enable_one_plugin_dir="no")

AC_ARG_ENABLE( user-plugin-dir,
[  --disable-user-plugin-dir disable per-user plugin dir],,
		enable_user_plugin_dir="yes")

AC_ARG_WITH(dev-dsp,
  [  --with-dev-dsp=path     Path to OSS DSP data pipe, default is /dev/dsp.],
	dev_dsp="$withval", dev_dsp="/dev/dsp")
AC_DEFINE_UNQUOTED(DEV_DSP,"$dev_dsp", [Path to OSS DSP, really just a data pipe, default is /dev/dsp.])

AC_ARG_WITH(dev-mixer,
  [  --with-dev-mixer=path   Path to OSS sound mixer, default is /dev/mixer.],
	dev_mixer="$withval", dev_mixer="/dev/mixer")
AC_DEFINE_UNQUOTED(DEV_MIXER,"$dev_mixer", [Path to OSS mixer, default is /dev/mixer.])

AC_ARG_WITH(cdda-device,
  [  --with-cdda-device=path Path to default cdaudio device.],
  AC_DEFINE_UNQUOTED(CDDA_DEVICE,"$withval", [Path to default cdaudio device.]))

AC_ARG_WITH(cdda-dir,
  [  --with-cdda-dir=path    Path to default cdaudio directory.],
  AC_DEFINE_UNQUOTED(CDDA_DIRECTORY,"$withval", [Path to default cdaudio directory.]))

dnl 32-bit build on x86_64: off unless asked for.  -m32 is added to CC
dnl (not CFLAGS) so every compile, link, libtool and assembler step and
dnl every configure test below uses it.  Needs a multilib compiler
dnl (gcc-multilib) and the 32-bit (i386) development packages of all
dnl libraries used.
AC_ARG_ENABLE(32bit,
  [  --enable-32bit          on x86_64, build 32-bit executable and libraries @<:@default=disabled@:>@],,
  enable_32bit=no)

if test "x$enable_32bit" = "xyes"; then
  case "$host_cpu" in
    x86_64) ;;
    *) AC_MSG_ERROR([*** --enable-32bit is only supported on x86_64 hosts (host is $host_cpu) ***]) ;;
  esac
  CC="${CC:-gcc} -m32"
  dnl Use the 32-bit pkg-config files unless the user chose a search path.
  if test -z "$PKG_CONFIG_LIBDIR" && test -z "$PKG_CONFIG_PATH"; then
    PKG_CONFIG_LIBDIR="/usr/lib/i386-linux-gnu/pkgconfig:/usr/lib32/pkgconfig:/usr/lib/pkgconfig:/usr/share/pkgconfig"
    export PKG_CONFIG_LIBDIR
  fi
else
  enable_32bit=no
fi

dnl Various compiler setup.
AC_PROG_CC
AC_C_BIGENDIAN
AC_C_INLINE
AC_C_CONST
AM_PROG_AS

AC_SYS_LARGEFILE
if test "x$ac_cv_sys_file_offset_bits" != xno && test "x$ac_cv_sys_file_offset_bits" != xunknown; then
	CPPFLAGS="$CPPFLAGS -D_FILE_OFFSET_BITS=$ac_cv_sys_file_offset_bits"
fi

AC_PROG_INSTALL
AC_PROG_LN_S
AC_PROG_MAKE_SET

LT_INIT([disable-static])
PKG_PROG_PKG_CONFIG

AC_CHECK_HEADER(pthread.h,,AC_MSG_ERROR([*** POSIX thread support not installed - please install first ***]))

PKG_CHECK_MODULES(GTK, [gtk+-3.0 >= 3.10 gthread-2.0 gmodule-2.0])
PKG_CHECK_MODULES(X11, [x11])
AC_PATH_PROG(XMMS_PATH,xmms,no)

SM_LIBS=""
PKG_CHECK_MODULES(SM, [sm ice], [
	AC_DEFINE(WITH_SM, , [Define if building with support for X11R6 session management])], [SM_LIBS=""])
AC_SUBST(SM_LIBS)

AM_ICONV

PTHREAD_LIBS=error
AC_CHECK_LIB(pthread, pthread_attr_init, PTHREAD_LIBS="-lpthread")
if test "x$PTHREAD_LIBS" = xerror; then
	AC_CHECK_FUNC(pthread_attr_init, PTHREAD_LIBS="")
fi
if test "x$PTHREAD_LIBS" = xerror; then
	AC_MSG_ERROR(*** Unable to locate working posix thread library ***)
fi
AC_SUBST(PTHREAD_LIBS)

dnl *** OpenGL
AC_ARG_ENABLE( opengl,
[  --disable-opengl        Disable OpenGL plugin(s) @<:@default=enabled@:>@],,
		enable_opengl="yes")

if test "x$enable_opengl" = xyes; then
	PKG_CHECK_MODULES(OPENGL, [gl], [have_opengl=yes], [have_opengl=no])
	if test "x$have_opengl" = xyes; then
		AC_CHECK_HEADERS(GL/gl.h GL/glx.h,,have_opengl=no)
	fi
else
	AC_MSG_RESULT([*** Disabling OpenGL plugins per user request ***])
	have_opengl=no
fi
AM_CONDITIONAL(HAVE_OPENGL, test "x$have_opengl" = xyes)

dnl *** zlib
Z_LIBS=""
AC_CHECK_LIB(z, inflate, [Z_LIBS="-lz"
                          AC_DEFINE(HAVE_LIBZ,,[Define if zlib is available])])
AC_SUBST(Z_LIBS)

dnl *** esound
AC_ARG_ENABLE( esd,
[  --disable-esd           Disable esound output plugin @<:@default=enabled@:>@],,
		enable_esd="yes")

if test "x$enable_esd" = xyes; then
	PKG_CHECK_MODULES(ESD, [esound >= 0.2.8], [have_esd=yes
		LIBS_save=$LIBS
		LIBS="$LIBS $ESD_LIBS"
		AC_CHECK_FUNC(esd_get_latency,
		  AC_DEFINE(HAVE_ESD_GET_LATENCY,,
			[Define if libesd has the esd_get_latency function]))
		LIBS=$LIBS_save], [have_esd=no])
else
	AC_MSG_RESULT([*** esound plugin disabled per user request ***])
	have_esd=no
fi
AM_CONDITIONAL(HAVE_ESD,test "x$have_esd" = xyes)

dnl *** mod (uses libmikmod)
AC_ARG_ENABLE( mod,
[  --disable-mod           Disable mod input plugin (libmikmod) @<:@default=enabled@:>@],,
		enable_mod="yes")

if test "x$enable_mod" = xyes; then
	PKG_CHECK_MODULES(LIBMIKMOD, [libmikmod >= 3.2.0], [have_mod=yes], [have_mod=no])
else
	AC_MSG_RESULT([*** mod plugin disabled per user request ***])
	have_mod=no
fi
AM_CONDITIONAL(HAVE_MOD,test "x$have_mod" = xyes)

AM_GNU_GETTEXT([external])
AM_GNU_GETTEXT_VERSION([0.19.8])

localedir=${datadir}/locale
AC_SUBST(localedir)

dnl If {type}_PLUGINS is defined, it should be a comma or space separated
dnl list of plugins that should be built, e.g.,
dnl INPUT_PLUGINS="ffmpeg,cdaudio wav".  If variable is not defined, all
dnl buildable plugins are compiled.

for class in EFFECT GENERAL INPUT OUTPUT VISUALIZATION; do
    value=`eval echo "\\$${class}_PLUGINS"`
    if test "x${value}" = x; then
       eval ${class}_PLUGINS="\$\(ALL_PLUGINS\)"
    else
       value=`echo ${value} | sed -e 's/,/ /g'`
       eval ${class}_PLUGINS="\${value}"
    fi
done

AC_SUBST(EFFECT_PLUGINS)
AC_SUBST(GENERAL_PLUGINS)
AC_SUBST(INPUT_PLUGINS)
AC_SUBST(OUTPUT_PLUGINS)
AC_SUBST(VISUALIZATION_PLUGINS)

dnl IPv6 support
AC_ARG_ENABLE(ipv6,
	[  --enable-ipv6           enable IPv6 support (default=yes)],
			enable_ipv6=$enableval, enable_ipv6=yes)
if test "x$enable_ipv6" = xyes; then
    AC_DEFINE(USE_IPV6, , [Define if building with ipv6 support])
fi
AM_CONDITIONAL(USE_IPV6,test "x$enable_ipv6" = xyes)

AC_CHECK_TYPE(socklen_t,,[AC_DEFINE(socklen_t, int, [Define to int if the socklen_t type is missing])],
[#include <sys/types.h>
#include <sys/socket.h>])

AC_ARG_ENABLE(oss, [  --disable-oss           disable the OSS output plugin],
	      have_oss=$enableval, have_oss=auto)

if test "$have_oss" != "no"; then
    AC_CHECK_HEADERS(sys/soundcard.h machine/soundcard.h)
    if test "${ac_cv_header_sys_soundcard_h}" = "yes" || test "${ac_cv_header_machine_soundcard_h}" = "yes"; then
        have_oss=yes
    else
        have_oss=no
    fi
fi
if test "$have_oss" = "yes"; then
    AC_DEFINE(HAVE_OSS, 1, [Define if the OSS output plugin should be built])
fi
AM_CONDITIONAL(HAVE_OSS, test "$have_oss" = "yes")

dnl *** ALSA
AC_ARG_ENABLE( alsa,
[  --disable-alsa          Disable ALSA output plugin @<:@default=enabled@:>@],,
		enable_alsa="yes")

if test "x$enable_alsa" = xyes; then
	PKG_CHECK_MODULES(ALSA, [alsa >= 1.0.0], [have_alsa=yes], [have_alsa=no])
else
	AC_MSG_RESULT([*** ALSA plugin disabled per user request ***])
	have_alsa=no
fi
AM_CONDITIONAL(HAVE_ALSA, test "x$have_alsa" = xyes)

dnl *** FFmpeg: MP3, Ogg Vorbis, FLAC and all other compressed formats.
dnl *** Required unless disabled on purpose: without it XMMS only plays
dnl *** WAV, modules, CD audio and test tones.
AC_ARG_ENABLE( ffmpeg,
[  --disable-ffmpeg        Disable FFmpeg input plugin @<:@default=enabled@:>@],,
		enable_ffmpeg="yes")

if test "x$enable_ffmpeg" = xyes; then
	PKG_CHECK_MODULES(FFMPEG, [libavformat >= 59.27.100 libavcodec >= 59.37.100 libavutil >= 57.28.100],
		[have_ffmpeg=yes],
		[AC_MSG_ERROR([FFmpeg (libavformat, libavcodec, libavutil) not found.
It plays MP3, Ogg Vorbis, FLAC and most other formats.  Install its
development files, or use --disable-ffmpeg to build without it.])])
else
	AC_MSG_RESULT([*** FFmpeg plugin disabled per user request ***])
	have_ffmpeg=no
fi
AM_CONDITIONAL(HAVE_FFMPEG, test "x$have_ffmpeg" = xyes)

dnl *** WAV: the FFmpeg plugin plays WAV files too, so this plugin is only
dnl *** built by default as the no-dependency fallback without FFmpeg.
AC_ARG_ENABLE( wav,
[  --enable-wav            Build WAV input plugin @<:@default=only with --disable-ffmpeg@:>@],,
		enable_wav="auto")

if test "x$enable_wav" = xauto; then
	if test "x$have_ffmpeg" = xyes; then
		have_wav=no
	else
		have_wav=yes
	fi
elif test "x$enable_wav" = xno; then
	have_wav=no
else
	have_wav=yes
fi
AM_CONDITIONAL(HAVE_WAV, test "x$have_wav" = xyes)

dnl *** wmxmms, the Window Maker dock applet
AC_ARG_ENABLE( wmxmms,
[  --enable-wmxmms         Build wmxmms, a dock applet for Window Maker @<:@default=disabled@:>@],,
		enable_wmxmms="no")
AM_CONDITIONAL(BUILD_WMXMMS, test "x$enable_wmxmms" = xyes)

dnl *** PulseAudio
AC_ARG_ENABLE( pulse,
[  --disable-pulse         Disable PulseAudio output plugin @<:@default=enabled@:>@],,
		enable_pulse="yes")

if test "x$enable_pulse" = xyes; then
	PKG_CHECK_MODULES(PULSE, [libpulse >= 0.9.11], [have_pulse=yes], [have_pulse=no])
else
	AC_MSG_RESULT([*** PulseAudio plugin disabled per user request ***])
	have_pulse=no
fi
AM_CONDITIONAL(HAVE_PULSE, test "x$have_pulse" = xyes)

dnl *** PipeWire
AC_ARG_ENABLE( pipewire,
[  --disable-pipewire      Disable PipeWire output plugin @<:@default=enabled@:>@],,
		enable_pipewire="yes")

if test "x$enable_pipewire" = xyes; then
	PKG_CHECK_MODULES(PIPEWIRE, [libpipewire-0.3 >= 0.3.30], [have_pipewire=yes], [have_pipewire=no])
else
	AC_MSG_RESULT([*** PipeWire plugin disabled per user request ***])
	have_pipewire=no
fi
AM_CONDITIONAL(HAVE_PIPEWIRE, test "x$have_pipewire" = xyes)

AC_ARG_ENABLE( samplerate,
[  --disable-samplerate    Don't resample with libsamplerate, use the built-in
                          linear resampler @<:@default=enabled if found@:>@],,
		enable_samplerate="yes")

if test "x$enable_samplerate" = xyes; then
	PKG_CHECK_MODULES(SAMPLERATE, [samplerate >= 0.1.9], [have_samplerate=yes], [have_samplerate=no])
else
	AC_MSG_RESULT([*** libsamplerate disabled per user request ***])
	have_samplerate=no
fi
AM_CONDITIONAL(USE_SAMPLERATE, test "x$have_samplerate" = xyes)

AC_ARG_ENABLE( mpris,
[  --enable-mpris@<:@=NAME@:>@   Enable D-Bus (MPRIS2) control with NAME as
                          registered application name, @<:@default=enabled, NAME=xmms@:>@],,
		enable_mpris="yes")

if test "x$enable_mpris" = xno; then
	have_mpris=no
else
	if test "x$enable_mpris" = xyes; then
		mpris_name=xmms
	else
		mpris_name="$enable_mpris"
	fi
	if echo "$mpris_name" | grep -Eq '^[[A-Za-z_-]][[A-Za-z0-9_-]]*(\.[[A-Za-z_-]][[A-Za-z0-9_-]]*)*$'; then
		have_mpris=yes
		AC_DEFINE(HAVE_MPRIS, 1, [Define to control XMMS over D-Bus (MPRIS2)])
		AC_DEFINE_UNQUOTED(MPRIS_BUS_NAME, "org.mpris.MediaPlayer2.$mpris_name", [MPRIS2 D-Bus name])
	else
		AC_MSG_ERROR([--enable-mpris=$mpris_name: not a valid D-Bus name element (letters, digits, '_' and '-', separated by '.', no element starting with a digit)])
	fi
fi
AM_CONDITIONAL(HAVE_MPRIS, test "x$have_mpris" = xyes)

AC_CHECK_HEADERS(linux/cdrom.h sys/cdrio.h sys/cdio.h linux/joystick.h)
AC_CHECK_HEADERS(unistd.h fcntl.h sys/ioctl.h fnmatch.h limits.h sched.h sys/sched.h)
AC_CHECK_HEADERS(wchar.h fts.h sys/select.h)

AH_TEMPLATE([HAVE_SCHED_SETSCHEDULER], [Define if you have the sched_setscheduler function.])
AH_TEMPLATE([HAVE_NANOSLEEP], [Define if you have the nanosleep function.])
AH_BOTTOM([#define g_free_func g_free])
XMMS_FUNC_POSIX(sched_setscheduler nanosleep)

AC_CHECK_FUNCS(mkdtemp getmntinfo sched_get_priority_max srandomdev getpeereid)

AC_CACHE_CHECK([for nl_langinfo(CODESET)], xmms_cv_func_langinfo, [
AC_COMPILE_IFELSE([AC_LANG_PROGRAM([[#include <langinfo.h>]],
        [[char *codeset = nl_langinfo (CODESET);]])],
   xmms_cv_func_langinfo=yes,
   xmms_cv_func_langinfo=no)])
if test "x$xmms_cv_func_langinfo" = "xyes"; then
  AC_DEFINE(HAVE_CODESET,,[Define if nl_langinfo(CODESET) is available.])
fi

if test "${ac_cv_header_linux_cdrom_h}" = "yes" || test "${ac_cv_header_sys_cdio_h}" = "yes"
then
    case "$host" in
	*-*-sunos* | *-*-solaris* | *-*-linux*)
	    AC_DEFINE(XMMS_CDROM_SOLARIS,, [Define if cdrom access is in Solaris style])
	;;
	*-*-freebsd*)
	    AC_DEFINE(XMMS_CDROM_BSD,, [Define if cdrom access is in BSD style])
	;;
	*-*-netbsd* | *-*-openbsd*)
	    AC_DEFINE(XMMS_CDROM_BSD,, [Define if cdrom access is in BSD style])
	    AC_DEFINE(XMMS_CDROM_BSD_NETBSD,, [Define if cdrom access uses NetBSD variant])
	;;
	*-*darwin*)
	    AC_DEFINE(XMMS_CDROM_BSD,, [Define if cdrom access is in BSD style])
	    AC_DEFINE(XMMS_CDROM_BSD_DARWIN,, [Define if cdrom access uses Darwin variant])
	;;
    esac
fi

AM_CONDITIONAL(HAVE_CDROM, test "${ac_cv_header_linux_cdrom_h}" = "yes" || test "${ac_cv_header_sys_cdio_h}" = "yes")
AM_CONDITIONAL(HAVE_LINUX_JOYSTICK,test "${ac_cv_header_linux_joystick_h}" = "yes")

AC_CHECK_SIZEOF(long)

if test -n "$GCC"
then
  CFLAGS="$CFLAGS -Wall -Wextra -Wpointer-arith -Wno-deprecated-declarations -fcommon"
fi

have_solaris=no
have_sun=no
ARCH_DEFINES=""
case "$host" in
	*-*-openbsd* | *-*-netbsd*)
		have_sun=yes
	;;
	*-*-darwin*)
		AC_DEFINE(SYMBOL_PREFIX, "_", [Define to symbol prefix, if any])
	;;
	*-hpux-*)
		ARCH_DEFINES="-DHPUX"
	;;
	*-*-solaris* | *-*-sunos*)
		have_solaris=yes
	;;
esac

AC_SUBST(ARCH_DEFINES)
AM_CONDITIONAL(HAVE_SOLARIS, test "x$have_solaris" = xyes)
AM_CONDITIONAL(HAVE_SUN, test "x$have_sun" = xyes)

plugindir=$libdir/xmms
AC_SUBST(plugindir)

if test "x$enable_one_plugin_dir" = "xyes"; then
  pluginsubs="\\\"Plugins\\\""
  INPUT_PLUGIN_DIR=Plugins
  OUTPUT_PLUGIN_DIR=Plugins
  EFFECT_PLUGIN_DIR=Plugins
  GENERAL_PLUGIN_DIR=Plugins
  VISUALIZATION_PLUGIN_DIR=Plugins
else
  pluginsubs="\\\"Output\\\",\\\"Input\\\",\\\"Effect\\\",\\\"General\\\",\\\"Visualization\\\""
  INPUT_PLUGIN_DIR=Input
  OUTPUT_PLUGIN_DIR=Output
  EFFECT_PLUGIN_DIR=Effect
  GENERAL_PLUGIN_DIR=General
  VISUALIZATION_PLUGIN_DIR=Visualization
fi

AC_SUBST(INPUT_PLUGIN_DIR)
AC_SUBST(OUTPUT_PLUGIN_DIR)
AC_SUBST(EFFECT_PLUGIN_DIR)
AC_SUBST(GENERAL_PLUGIN_DIR)
AC_SUBST(VISUALIZATION_PLUGIN_DIR)
AC_SUBST(pluginsubs)

XMMS_DEFINES="-DDATA_DIR=\\\"$datadir/xmms\\\" -DPLUGIN_DIR=\\\"$plugindir\\\" -DPLUGINSUBS=$pluginsubs -DLOCALEDIR=\\\"$localedir\\\""

if test "x$enable_user_plugin_dir" = "xno"; then
	AC_DEFINE(DISABLE_USER_PLUGIN_DIR,, [Define to disable per user plugin directory])
fi

AC_SUBST(XMMS_DEFINES)

PLUGIN_LDFLAGS='-module -avoid-version -export-symbols-regex "get_.plugin_info"'
AC_SUBST(PLUGIN_LDFLAGS)

dnl AddressSanitizer (debugging aid, slows XMMS down): off unless asked for.
dnl Checked last, so the feature tests above run without it.
AC_ARG_ENABLE(asan,
  [  --enable-asan           build with AddressSanitizer @<:@default=disabled@:>@],,
  enable_asan=no)

if test "x$enable_asan" = "xyes"; then
  AC_MSG_CHECKING([whether $CC supports -fsanitize=address])
  CFLAGS="$CFLAGS -fsanitize=address -fno-omit-frame-pointer"
  LDFLAGS="$LDFLAGS -fsanitize=address"
  AC_LINK_IFELSE([AC_LANG_PROGRAM([[#include <stdlib.h>]],
                                  [[char *p = malloc(4); free(p);]])],
                 [AC_MSG_RESULT([yes])],
                 [AC_MSG_RESULT([no])
                  AC_MSG_ERROR([*** --enable-asan given, but $CC does not support -fsanitize=address ***])])
else
  enable_asan=no
fi

dnl Treat compiler warnings as errors: off unless asked for.  Added last,
dnl so a warning in a feature test above can't make the test fail.
AC_ARG_ENABLE(werror,
  [  --enable-werror         treat compiler warnings as errors @<:@default=disabled@:>@],,
  enable_werror=no)

if test "x$enable_werror" = "xyes"; then
  CFLAGS="$CFLAGS -Werror"
else
  enable_werror=no
fi

AC_CONFIG_FILES([
Makefile
xmms.1
wmxmms.1
xmms.spec
xmms-config
libxmms/Makefile
xmms/Makefile
xmms/defskin/Makefile
Output/Makefile
Output/OSS/Makefile
Output/esd/Makefile
Output/disk_writer/Makefile
Output/solaris/Makefile
Output/sun/Makefile
Output/alsa/Makefile
Output/pulse/Makefile
Output/pipewire/Makefile
Input/Makefile
Input/wav/Makefile
Input/mod/Makefile
Input/cdaudio/Makefile
Input/tonegen/Makefile
Input/ffmpeg/Makefile
Effect/Makefile
Effect/voice/Makefile
Effect/echo_plugin/Makefile
Effect/stereo_plugin/Makefile
Effect/surround/Makefile
General/Makefile
General/ir/Makefile
General/joystick/Makefile
General/song_change/Makefile
Visualization/Makefile
Visualization/blur_scope/Makefile
Visualization/sanalyzer/Makefile
Visualization/opengl_spectrum/Makefile
wmxmms/Makefile
po/Makefile.in
])
AC_CONFIG_COMMANDS([xmms-config-exec], [chmod +x xmms-config])
AC_OUTPUT

echo ""
echo "Configuration:"
echo "  Install path:               ${prefix}"
echo "  GUI toolkit:                GTK+ `$PKG_CONFIG --modversion gtk+-3.0`"
echo "  Build OSS plugin:           $have_oss"
echo "  Build esd plugin:           $have_esd"
echo "  Build Solaris plugin:       $have_solaris"
echo "  Build BSD Sun plugin:       $have_sun"
echo "  Build ALSA plugin:          $have_alsa"
echo "  Build PulseAudio plugin:    $have_pulse"
echo "  Build PipeWire plugin:      $have_pipewire"
echo "  Build mod plugin:           $have_mod"
echo "  Build FFmpeg plugin:        $have_ffmpeg"
echo "  Build WAV plugin:           $have_wav"
echo "  Build OpenGL plugins:       $have_opengl"
echo "  Use libsamplerate:          $have_samplerate"
if test "x$have_mpris" = xyes; then
    echo "  MPRIS2 D-Bus control:       yes (org.mpris.MediaPlayer2.$mpris_name)"
else
    echo "  MPRIS2 D-Bus control:       no"
fi
echo "  Build wmxmms dock applet:   $enable_wmxmms"
echo "  Pthread flag:               $PTHREAD_LIBS"
echo "  Use one plugin dir:         $enable_one_plugin_dir"
echo "  Allow user plugin dir:      $enable_user_plugin_dir"
echo "  AddressSanitizer:           $enable_asan"
echo "  Warnings as errors:         $enable_werror"
case "$host_cpu" in
  x86_64)
    echo "  32-bit build:               $enable_32bit"
    ;;
  *) ;;
esac
echo ""
