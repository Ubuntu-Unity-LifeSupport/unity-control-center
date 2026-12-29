/*
 * startup-entries.h - the files of ~/.config/autostart and its system directories
 *
 * Copyright 2026 Ubuntu Unity Life Support
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef _STARTUP_ENTRIES_H
#define _STARTUP_ENTRIES_H

#include <gio/gio.h>

G_BEGIN_DECLS

typedef enum
{
  STARTUP_PERSON, /* a file in the person's directory */
  STARTUP_MARKED, /* ours in the person's directory, which switches a system entry off */
  STARTUP_SYSTEM
} StartupKind;

typedef enum
{
  STARTUP_FINE,
  STARTUP_UNREADABLE,
  STARTUP_OTHER_DESKTOP,
  STARTUP_CANNOT_START,
  STARTUP_NOT_INSTALLED
} StartupProblem;

typedef struct
{
  gchar  *person;   /* the person's directory; need not exist */
  gchar **system;   /* the others, the first one wins */
  gchar **desktops;
} StartupDirs;

typedef struct
{
  gchar          *file; /* "name.desktop", the same in all directories */
  gchar          *name;
  gchar          *comment;
  gchar          *icon;
  gchar          *command; /* as a person types it, or NULL */
  StartupKind     kind;
  StartupProblem  problem;
  gboolean        on;
  gboolean        protected;
  gboolean        listed;     /* FALSE: protected and on */
  gboolean        has_system; /* a system entry of this name exists */
  gboolean        system_on;  /* ... and would start without the person's file */
} StartupEntry;

#define STARTUP_ERROR (startup_error_quark ())
GQuark        startup_error_quark    (void);

StartupDirs  *startup_dirs_new       (void);
void          startup_dirs_free      (StartupDirs *dirs);

GPtrArray    *startup_entries_load   (StartupDirs *dirs);

gboolean      startup_entry_switch   (StartupDirs *dirs,
                                      const gchar *file,
                                      gboolean     on,
                                      GError     **error);
gboolean      startup_entry_remove   (StartupDirs *dirs,
                                      const gchar *file,
                                      gboolean     for_good,
                                      GError     **error);
gboolean      startup_entry_edit     (StartupDirs *dirs,
                                      const gchar *file,
                                      const gchar *name,
                                      const gchar *command,
                                      GError     **error);
gchar        *startup_add_command    (StartupDirs *dirs,
                                      const gchar *name,
                                      const gchar *command,
                                      GError     **error);
gchar        *startup_add_program    (StartupDirs *dirs,
                                      const gchar *path,
                                      GError     **error);

gchar        *startup_command_to_exec (const gchar *command,
                                       gboolean     keep_codes,
                                       gboolean    *shell,
                                       GError     **error);
gchar        *startup_exec_to_command (const gchar *exec);

G_END_DECLS

#endif
