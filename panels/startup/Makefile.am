cappletname = startup

INCLUDES = 						\
	$(PANEL_CFLAGS)					\
	$(STARTUP_PANEL_CFLAGS)				\
	-DGNOMELOCALEDIR="\"$(datadir)/locale\""	\
	$(NULL)

ccpanelsdir = $(PANELS_DIR)
ccpanels_LTLIBRARIES = libstartup.la

libstartup_la_SOURCES =		\
	startup-module.c	\
	startup-entries.c	\
	startup-entries.h	\
	cc-startup-panel.c	\
	cc-startup-panel.h

libstartup_la_LIBADD = $(PANEL_LIBS) $(STARTUP_PANEL_LIBS)
libstartup_la_LDFLAGS = $(PANEL_LDFLAGS)

check_PROGRAMS = test-startup-entries
TESTS = $(check_PROGRAMS)

test_startup_entries_SOURCES =	\
	startup-entries.c	\
	startup-entries.h	\
	test-startup-entries.c
# flags of its own: automake then builds startup-entries.o a second time, without libtool
test_startup_entries_CFLAGS = $(AM_CFLAGS)
test_startup_entries_LDADD = $(STARTUP_PANEL_LIBS)

@INTLTOOL_DESKTOP_RULE@

desktopdir = $(datadir)/applications
desktop_in_files = unity-startup-panel.desktop.in
desktop_DATA = $(desktop_in_files:.desktop.in=.desktop)

CLEANFILES = $(desktop_in_files) $(desktop_DATA)

-include $(top_srcdir)/git.mk
