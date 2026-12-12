SUBDIRS = data

# This is used in PANEL_CFLAGS
cappletname = sound
NULL =

ccpanelsdir = $(PANELS_DIR)
ccpanels_LTLIBRARIES = libsound.la

AM_CPPFLAGS =					\
	$(PANEL_CFLAGS) 			\
	$(SOUND_PANEL_CFLAGS)			\
	-DLOCALE_DIR=\""$(datadir)/locale"\"	\
	-DLIBEXECDIR=\"$(libexecdir)\"		\
	-DGLADEDIR=\""$(pkgdatadir)"\"		\
        -DSOUND_DATA_DIR="\"$(datadir)/sounds\""	\
        -DSOUND_SET_DIR="\"$(pkgdatadir)/sounds\""	\
	-DICON_DATA_DIR="\"$(pkgdatadir)/icons\"" \
	$(NULL)

gvc_enum_headers =				\
	gvc-channel-map.h			\
	gvc-mixer-card.h			\
	gvc-mixer-control.h			\
	gvc-mixer-event-role.h			\
	gvc-mixer-sink.h			\
	gvc-mixer-sink-input.h			\
	gvc-mixer-source.h			\
	gvc-mixer-source-output.h		\
	gvc-mixer-stream.h			\
	gvc-mixer-ui-device.h			\
	$(NULL)

gvc-enum-types.h: $(gvc_enum_headers) Makefile
	$(AM_V_GEN) (cd $(srcdir) && $(GLIB_MKENUMS) \
		--fhead "#pragma once\n\n#include <glib-object.h>\n\nG_BEGIN_DECLS\n" \
		--fprod "\n/* enumerations from \"@basename@\" */\n" \
		--vhead "GType @enum_name@_get_type (void) G_GNUC_CONST;\n#define @ENUMPREFIX@_TYPE_@ENUMSHORT@ (@enum_name@_get_type ())\n" \
		--ftail "G_END_DECLS\n" \
		$(gvc_enum_headers)) > $@

gvc-enum-types.c: $(gvc_enum_headers) Makefile gvc-enum-types.h
	$(AM_V_GEN) (cd $(srcdir) && $(GLIB_MKENUMS) \
		--fhead "#include \"gvc-enum-types.h\"\n\n#define C_ENUM(v) ((gint) v)\n#define C_FLAGS(v) ((guint) v)\n" \
		--fprod "\n/* enumerations from \"@basename@\" */\n#include \"@basename@\"\n" \
		--vhead "GType\n@enum_name@_get_type (void)\n{\n  static gsize gtype_id = 0;\n  static const G@Type@Value values[] = {" \
		--vprod "    { C_@TYPE@ (@VALUENAME@), \"@VALUENAME@\", \"@valuenick@\" }," \
		--vtail "    { 0, NULL, NULL }\n  };\n  if (g_once_init_enter (&gtype_id)) {\n    GType new_type = g_@type@_register_static (g_intern_static_string (\"@EnumName@\"), values);\n    g_once_init_leave (&gtype_id, new_type);\n  }\n  return (GType) gtype_id;\n}\n" \
		$(gvc_enum_headers)) > $@

noinst_LTLIBRARIES = libgnomevolumecontrol.la
nodist_libgnomevolumecontrol_la_SOURCES =	\
	gvc-enum-types.h			\
	gvc-enum-types.c			\
	$(NULL)
libgnomevolumecontrol_la_SOURCES =		\
	gvc-mixer-card.h			\
	gvc-mixer-card.c			\
	gvc-mixer-card-private.h		\
	gvc-mixer-stream.h			\
	gvc-mixer-stream.c			\
	gvc-mixer-stream-private.h		\
	gvc-channel-map.h			\
	gvc-channel-map.c			\
	gvc-channel-map-private.h		\
	gvc-mixer-ui-device.h			\
	gvc-mixer-ui-device.c			\
	gvc-mixer-sink.h			\
	gvc-mixer-sink.c			\
	gvc-mixer-source.h			\
	gvc-mixer-source.c			\
	gvc-mixer-sink-input.h			\
	gvc-mixer-sink-input.c			\
	gvc-mixer-source-output.h		\
	gvc-mixer-source-output.c		\
	gvc-mixer-event-role.h			\
	gvc-mixer-event-role.c			\
	gvc-mixer-control.h			\
	gvc-mixer-control.c			\
	gvc-mixer-control-private.h		\
	gvc-channel-bar.h			\
	gvc-channel-bar.c			\
	gvc-pulseaudio-fake.h			\
	$(NULL)

libsound_la_LIBADD =				\
	-lm					\
	libgnomevolumecontrol.la		\
	$(PANEL_LIBS)				\
	$(SOUND_PANEL_LIBS)			\
	$(NULL)

libsound_la_LDFLAGS =				\
	$(PANEL_LDFLAGS)			\
	$(NULL)

libsound_la_SOURCES =				\
	gvc-balance-bar.h			\
	gvc-balance-bar.c			\
	gvc-mixer-dialog.h			\
	gvc-mixer-dialog.c			\
	gvc-level-bar.h				\
	gvc-level-bar.c				\
	gvc-combo-box.h				\
	gvc-combo-box.c				\
	gvc-speaker-test.h			\
	gvc-speaker-test.c			\
	gvc-sound-theme-chooser.c		\
	gvc-sound-theme-chooser.h		\
	sound-theme-file-utils.c		\
	sound-theme-file-utils.h		\
	cc-sound-panel.c			\
	cc-sound-panel.h			\
	$(NULL)

BUILT_SOURCES =				\
	gvc-enum-types.h			\
	gvc-enum-types.c			\
	$(NULL)

CLEANFILES =				\
	$(BUILT_SOURCES)		\
	$(NULL)

MAINTAINERCLEANFILES =                  \
        *~                              \
        Makefile.in

-include $(top_srcdir)/git.mk
