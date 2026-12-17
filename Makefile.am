ACLOCAL_AMFLAGS = -I m4

if BUILD_WMXMMS
WMXMMS_DIR = wmxmms
WMXMMS_MAN = wmxmms.1
endif

SUBDIRS = libxmms xmms Output Input Effect General Visualization $(WMXMMS_DIR) po
DIST_SUBDIRS = libxmms xmms Output Input Effect General Visualization wmxmms po

bin_SCRIPTS = xmms-config

EXTRA_DIST = bootstrap xmms.spec xmms.spec.in LICENSE README.md xmms.m4 doc/manual.txt \
	debian/changelog debian/control debian/copyright debian/rules \
	debian/source/format debian/xmms.install debian/xmms-dev.install \
	debian/libxmms.install debian/xmms.docs

m4datadir = $(datadir)/aclocal
m4data_DATA = xmms.m4

man_MANS = xmms.1 $(WMXMMS_MAN)

# Build Debian packages (xmms and xmms-dev) from a fresh distribution
# tarball, so the packaging's clean step doesn't touch this build
# tree.  The packages end up in deb-build/.
DEB_BUILD_DIR = deb-build

deb: dist
	@deb_version=`sed -n '1s/^[^(]*(\([^)]*\)).*/\1/p' $(srcdir)/debian/changelog`; \
	if test "$$deb_version" != "$(VERSION)"; then \
		echo "debian/changelog has version $$deb_version but configure.ac has $(VERSION)."; \
		echo "Add a debian/changelog entry for $(VERSION) first (e.g. with dch -v $(VERSION))."; \
		exit 1; \
	fi
	rm -rf $(DEB_BUILD_DIR)
	mkdir $(DEB_BUILD_DIR)
	tar -C $(DEB_BUILD_DIR) -xzf $(distdir).tar.gz
	cd $(DEB_BUILD_DIR)/$(distdir) && dpkg-buildpackage -us -uc -b
	@echo
	@echo "Debian packages:"
	@ls -1 $(DEB_BUILD_DIR)/*.deb

clean-local:
	rm -rf $(DEB_BUILD_DIR)

# Translations: refresh po/xmms.pot and merge it into all .po files
update-po:
	cd po && $(MAKE) $(AM_MAKEFLAGS) update-po

mrproper: maintainer-clean
	cd $(srcdir) && rm -rf autom4te.cache aclocal.m4 configure configure~ \
		config.h.in config.h.in~ compile config.guess config.sub \
		config.rpath depcomp install-sh ltmain.sh missing ABOUT-NLS
	cd $(srcdir)/m4 && for f in *; do test "$$f" = xmms.m4 || rm -f "$$f"; done
	cd $(srcdir)/po && rm -f Makefile.in.in Makefile.in.in~ Makevars.template \
		Rules-quot Rules-quot~ boldquot.sed en@boldquot.header \
		en@quot.header insert-header.sin quot.sed remove-potcdate.sin \
		xmms.pot
	cd $(srcdir) && find . -name '.?*' -prune -o -name Makefile.am -print | \
		sed 's/\.am$$/.in/' | xargs rm -f

.PHONY: deb update-po mrproper
