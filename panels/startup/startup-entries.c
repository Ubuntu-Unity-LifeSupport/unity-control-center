/*
 * startup-entries.c - the files of ~/.config/autostart and its system directories
 *
 * Part of the entries is started by systemd (systemd-xdg-autostart-generator),
 * part by the session manager. Both take the person's file in place of the
 * system's one of the same name, and neither starts a file with Hidden=true.
 *
 * Copyright 2026 Ubuntu Unity Life Support
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <config.h>

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#include <glib/gi18n-lib.h>
#include <glib/gstdio.h>

#include "startup-entries.h"

#define GROUP     G_KEY_FILE_DESKTOP_GROUP
#define MARK      "X-Unity-Autostart-Off"
#define SKIP      "X-systemd-skip"
#define HIDDEN    "X-GNOME-HiddenUnderSystemd"
#define PROTECTED "X-Unity-Autostart-Protected"
#define ENABLED   "X-GNOME-Autostart-enabled"

/* Parts of the desktop: they are not listed while they are on. */
static const gchar * const protected_files[] =
{
  /* without them something is lost, and nobody would guess why */
  "light-locker-unity.desktop",                  /* the screen does not lock */
  "light-locker.desktop",
  "polkit-gnome-authentication-agent-1.desktop", /* no question for a password */
  "unity-settings-daemon.desktop",
  "notify-osd-unity.desktop",                    /* no notifications */
  "notify-osd.desktop",
  "nm-applet.desktop",                           /* no network icon */
  "indicator-application.desktop",               /* no icons of programs in the panel */
  "xapp-sn-watcher.desktop",
  "ayatana-indicator-messages.desktop",
  "unity-indicator-appearance.desktop",
  "nemo-unity-autostart.desktop",                /* no icons on the desktop */
  "unity-fallback-mount-helper.desktop",         /* disks do not open */
  "pulseaudio.desktop",
  "snap-userd-autostart.desktop",                /* what snaps start at login */
  "spice-vdagent.desktop",                       /* the clipboard of a virtual machine */
  "xdg-user-dirs.desktop",
  "user-dirs-update-gtk.desktop",
  /* they have a switch of their own, or there is nothing to win */
  "orca-autostart.desktop",
  "onboard-autostart.desktop",
  "a11y-profile-manager-indicator-autostart.desktop",
  "im-launch.desktop",
  "fcitx-qimpanel-autostart.desktop",
  "at-spi-dbus-bus.desktop",
  "gnome-keyring-pkcs11.desktop",
  "gnome-keyring-secrets.desktop",
  "gnome-keyring-ssh.desktop",
  NULL
};

/* where the entry's own comment does not say what is lost */
static const struct
{
  const gchar *file;
  const gchar *comment;
} comments[] =
{
  { "update-notifier.desktop", N_("Shows notices about updates, also security updates") },
  { "zeitgeist-datahub.desktop", N_("Remembers used files for the Dash; nothing is recorded while this is off") },
};

GQuark
startup_error_quark (void)
{
  return g_quark_from_static_string ("startup-error");
}

static gchar **
get_dirs (const gchar *variable,
          const gchar *fallback)
{
  const gchar *value = g_getenv (variable);

  return g_strsplit (value && *value ? value : fallback, ":", -1);
}

StartupDirs *
startup_dirs_new (void)
{
  StartupDirs *dirs = g_new0 (StartupDirs, 1);
  GPtrArray   *system = g_ptr_array_new ();
  gchar      **list;
  gint         i;

  dirs->person = g_build_filename (g_get_user_config_dir (), "autostart", NULL);

  /* the order of the session manager */
  list = get_dirs ("XDG_DATA_DIRS", "/usr/local/share:/usr/share");
  for (i = 0; list[i]; i++)
    if (g_path_is_absolute (list[i]))
      g_ptr_array_add (system, g_build_filename (list[i], "gnome", "autostart", NULL));
  g_strfreev (list);

  list = get_dirs ("XDG_CONFIG_DIRS", "/etc/xdg");
  for (i = 0; list[i]; i++)
    if (g_path_is_absolute (list[i]))
      g_ptr_array_add (system, g_build_filename (list[i], "autostart", NULL));
  g_strfreev (list);

  g_ptr_array_add (system, NULL);
  dirs->system = (gchar **) g_ptr_array_free (system, FALSE);
  dirs->desktops = get_dirs ("XDG_CURRENT_DESKTOP", "Unity");

  return dirs;
}

void
startup_dirs_free (StartupDirs *dirs)
{
  g_free (dirs->person);
  g_strfreev (dirs->system);
  g_strfreev (dirs->desktops);
  g_free (dirs);
}

/* The path of the file that counts. A link to nothing or to /dev/null does
 * not hide a file in a later directory. */
static gchar *
find_file (gchar      **directories,
           const gchar *file)
{
  gint i;

  for (i = 0; directories[i]; i++)
    {
      gchar *path = g_build_filename (directories[i], file, NULL);

      if (g_file_test (path, G_FILE_TEST_IS_REGULAR))
        return path;
      g_free (path);
    }

  return NULL;
}

static GKeyFile *
load_file (const gchar *path,
           GError     **error)
{
  GKeyFile *key_file = g_key_file_new ();

  if (g_key_file_load_from_file (key_file, path,
                                 G_KEY_FILE_KEEP_COMMENTS | G_KEY_FILE_KEEP_TRANSLATIONS,
                                 error))
    {
      if (g_key_file_has_group (key_file, GROUP))
        return key_file;
      g_set_error_literal (error, STARTUP_ERROR, 0, _("This file is not a startup entry."));
    }

  g_key_file_free (key_file);
  return NULL;
}

/* as systemd reads it, which takes more words than GKeyFile */
static gboolean
is_true (GKeyFile    *key_file,
         const gchar *key)
{
  static const gchar * const words[] = { "1", "yes", "y", "true", "t", "on", NULL };
  gchar   *value = g_key_file_get_value (key_file, GROUP, key, NULL);
  gboolean result = FALSE;
  gint     i;

  if (value)
    g_strstrip (value);
  for (i = 0; value && words[i] && !result; i++)
    result = g_ascii_strcasecmp (value, words[i]) == 0;
  g_free (value);

  return result;
}

static gboolean
is_switched_off (GKeyFile *key_file)
{
  return is_true (key_file, "Hidden")
         || (g_key_file_has_key (key_file, GROUP, ENABLED, NULL) && !is_true (key_file, ENABLED));
}

static gboolean
names_desktop (GKeyFile    *key_file,
               const gchar *key,
               gchar      **desktops)
{
  gchar  **list = g_key_file_get_string_list (key_file, GROUP, key, NULL, NULL);
  gboolean result = FALSE;
  gint     i;

  for (i = 0; list && desktops[i] && !result; i++)
    result = g_strv_contains ((const gchar * const *) list, desktops[i]);
  g_strfreev (list);

  return result;
}

/* the absolute path of a program, or NULL; "./program" is none */
static gchar *
find_program (const gchar *program)
{
  if (!*program || (strchr (program, '/') && !g_path_is_absolute (program)))
    return NULL;

  return g_find_program_in_path (program);
}

static gboolean
is_missing (const gchar *program)
{
  gchar   *path = find_program (program);
  gboolean result = path == NULL;

  g_free (path);
  return result;
}

static gboolean
starts (GKeyFile *key_file,
        gchar   **desktops);

static StartupProblem
get_problem (GKeyFile *key_file,
             gchar   **desktops)
{
  gchar         *type = g_key_file_get_string (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_TYPE, NULL);
  gchar         *exec = g_key_file_get_string (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_EXEC, NULL);
  gchar         *try_exec = g_key_file_get_string (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_TRY_EXEC, NULL);
  gchar        **argv = NULL;
  StartupProblem problem = STARTUP_FINE;

  if (g_strcmp0 (type, G_KEY_FILE_DESKTOP_TYPE_APPLICATION) != 0
      || !exec || !g_shell_parse_argv (exec, NULL, &argv, NULL)
      /* neither starter takes such an entry; a service does its work */
      || (is_true (key_file, SKIP) && is_true (key_file, HIDDEN)))
    problem = STARTUP_CANNOT_START;
  else if ((g_key_file_has_key (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_ONLY_SHOW_IN, NULL)
            && !names_desktop (key_file, G_KEY_FILE_DESKTOP_KEY_ONLY_SHOW_IN, desktops))
           || names_desktop (key_file, G_KEY_FILE_DESKTOP_KEY_NOT_SHOW_IN, desktops))
    problem = STARTUP_OTHER_DESKTOP;
  else if (is_missing (argv[0]) || (try_exec && *try_exec && is_missing (try_exec)))
    problem = STARTUP_NOT_INSTALLED;

  g_strfreev (argv);
  g_free (type);
  g_free (exec);
  g_free (try_exec);
  return problem;
}

static gboolean
starts (GKeyFile *key_file,
        gchar   **desktops)
{
  return get_problem (key_file, desktops) == STARTUP_FINE && !is_switched_off (key_file);
}

static void
startup_entry_free (gpointer data)
{
  StartupEntry *entry = data;

  g_free (entry->file);
  g_free (entry->name);
  g_free (entry->comment);
  g_free (entry->icon);
  g_free (entry->command);
  g_free (entry);
}

static void
set_texts (StartupEntry *entry,
           GKeyFile     *key_file)
{
  gchar *exec;
  guint  i;

  if (key_file)
    {
      entry->name = g_key_file_get_locale_string (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_NAME, NULL, NULL);
      entry->icon = g_key_file_get_locale_string (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_ICON, NULL, NULL);
      exec = g_key_file_get_string (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_EXEC, NULL);
      if (exec)
        entry->command = startup_exec_to_command (exec);
      g_free (exec);

      for (i = 0; i < G_N_ELEMENTS (comments) && entry->has_system && entry->kind != STARTUP_PERSON; i++)
        if (g_str_equal (comments[i].file, entry->file))
          entry->comment = g_strdup (_(comments[i].comment));
      if (!entry->comment)
        entry->comment = g_key_file_get_locale_string (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_COMMENT, NULL, NULL);
    }

  if (!entry->name || !*entry->name)
    {
      g_free (entry->name);
      entry->name = g_filename_display_name (entry->file);
      if (g_str_has_suffix (entry->name, ".desktop"))
        entry->name[strlen (entry->name) - strlen (".desktop")] = '\0';
    }
}

/* NULL if the entry has no place in the list and is no part of the desktop */
static StartupEntry *
load_entry (StartupDirs *dirs,
            const gchar *file)
{
  gchar        *own_dirs[] = { dirs->person, NULL };
  gchar        *own_path = find_file (own_dirs, file);
  gchar        *system_path = find_file (dirs->system, file);
  GKeyFile     *own = own_path ? load_file (own_path, NULL) : NULL;
  GKeyFile     *system = system_path ? load_file (system_path, NULL) : NULL;
  GKeyFile     *shown;
  StartupEntry *entry = g_new0 (StartupEntry, 1);
  gboolean      wanted = TRUE;

  entry->file = g_strdup (file);
  entry->has_system = system_path != NULL;
  entry->system_on = system && starts (system, dirs->desktops);
  entry->protected = g_strv_contains (protected_files, file)
                     || (system && is_true (system, PROTECTED));

  if (!own_path)
    entry->kind = STARTUP_SYSTEM;
  else if (own && is_true (own, MARK) && is_true (own, "Hidden"))
    entry->kind = STARTUP_MARKED;
  else
    entry->kind = STARTUP_PERSON;

  shown = entry->kind == STARTUP_PERSON || !system_path ? own : system;

  if (entry->kind == STARTUP_MARKED && !system_path)
    entry->problem = STARTUP_NOT_INSTALLED;
  else if (!shown)
    entry->problem = STARTUP_UNREADABLE;
  else
    entry->problem = get_problem (shown, dirs->desktops);

  if (entry->kind != STARTUP_PERSON && system_path)
    wanted = entry->problem == STARTUP_FINE && !is_switched_off (system);

  entry->on = entry->problem == STARTUP_FINE && entry->kind != STARTUP_MARKED && !is_switched_off (shown);
  entry->listed = !(entry->protected && entry->on);
  set_texts (entry, shown);

  if (own)
    g_key_file_free (own);
  if (system)
    g_key_file_free (system);
  g_free (own_path);
  g_free (system_path);

  if (!wanted)
    {
      startup_entry_free (entry);
      return NULL;
    }
  return entry;
}

static void
add_names (GHashTable  *names,
           const gchar *directory)
{
  GDir        *dir = g_dir_open (directory, 0, NULL);
  const gchar *file;

  if (!dir)
    return;
  while ((file = g_dir_read_name (dir)))
    if (g_str_has_suffix (file, ".desktop") && file[0] != '.')
      g_hash_table_add (names, g_strdup (file));
  g_dir_close (dir);
}

static gint
compare_entries (gconstpointer a,
                 gconstpointer b)
{
  const StartupEntry *first = *(StartupEntry * const *) a;
  const StartupEntry *second = *(StartupEntry * const *) b;
  gint                result = g_utf8_collate (first->name, second->name);

  return result ? result : strcmp (first->file, second->file);
}

GPtrArray *
startup_entries_load (StartupDirs *dirs)
{
  GPtrArray     *entries = g_ptr_array_new_with_free_func (startup_entry_free);
  GHashTable    *names = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  GHashTableIter iter;
  gpointer       file;
  gint           i;

  add_names (names, dirs->person);
  for (i = 0; dirs->system[i]; i++)
    add_names (names, dirs->system[i]);

  g_hash_table_iter_init (&iter, names);
  while (g_hash_table_iter_next (&iter, &file, NULL))
    {
      gchar        *own_path = g_build_filename (dirs->person, file, NULL);
      gchar        *system_path = find_file (dirs->system, file);
      StartupEntry *entry = NULL;

      if (system_path || g_file_test (own_path, G_FILE_TEST_IS_REGULAR))
        entry = load_entry (dirs, file);
      if (entry)
        g_ptr_array_add (entries, entry);
      g_free (own_path);
      g_free (system_path);
    }
  g_hash_table_destroy (names);

  g_ptr_array_sort (entries, compare_entries);
  return entries;
}

static gboolean
make_person_dir (StartupDirs *dirs,
                 GError     **error)
{
  if (g_mkdir_with_parents (dirs->person, 0700) == 0)
    return TRUE;

  g_set_error_literal (error, G_FILE_ERROR, g_file_error_from_errno (errno), g_strerror (errno));
  return FALSE;
}

/* A link is replaced by a file, never written through. */
static gboolean
save_file (GKeyFile    *key_file,
           const gchar *path,
           GError     **error)
{
  return g_key_file_save_to_file (key_file, path, error);
}

static gboolean
move_away (const gchar *path,
           gboolean     for_good,
           GError     **error)
{
  GFile   *file = g_file_new_for_path (path);
  gboolean result = for_good ? g_file_delete (file, NULL, error)
                             : g_file_trash (file, NULL, error);

  g_object_unref (file);
  return result;
}

static gboolean
has_only_our_keys (GKeyFile *key_file)
{
  static const gchar * const ours[] = { "Type", "Name", "Hidden", MARK, NULL };
  gsize    n_groups;
  gchar  **groups = g_key_file_get_groups (key_file, &n_groups);
  gchar  **keys = g_key_file_get_keys (key_file, GROUP, NULL, NULL);
  gboolean result = n_groups == 1;
  gint     i;

  for (i = 0; keys && keys[i] && result; i++)
    result = g_strv_contains (ours, keys[i]);
  g_strfreev (groups);
  g_strfreev (keys);

  return result;
}

/* Reads the file again before it writes: the page may be open for long. */
gboolean
startup_entry_switch (StartupDirs *dirs,
                      const gchar *file,
                      gboolean     on,
                      GError     **error)
{
  gchar    *path = g_build_filename (dirs->person, file, NULL);
  GKeyFile *key_file = NULL;
  gboolean  result = FALSE;

  if (g_file_test (path, G_FILE_TEST_IS_REGULAR))
    {
      key_file = load_file (path, error);
      if (!key_file)
        goto out;

      if (!on && is_true (key_file, MARK) && is_true (key_file, "Hidden"))
        {
          result = TRUE; /* somebody else has switched it off */
          goto out;
        }
      else if (!on)
        {
          g_key_file_set_boolean (key_file, GROUP, "Hidden", TRUE);
          g_key_file_remove_key (key_file, GROUP, MARK, NULL);
        }
      else if (is_true (key_file, MARK) && has_only_our_keys (key_file))
        {
          result = move_away (path, TRUE, error);
          goto out;
        }
      else if (is_true (key_file, MARK)
               && !g_key_file_has_key (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_EXEC, NULL))
        {
          result = move_away (path, FALSE, error);
          goto out;
        }
      else
        {
          g_key_file_remove_key (key_file, GROUP, "Hidden", NULL);
          g_key_file_remove_key (key_file, GROUP, MARK, NULL);
          if (!is_true (key_file, ENABLED))
            g_key_file_remove_key (key_file, GROUP, ENABLED, NULL);
        }
    }
  else if (on)
    {
      result = TRUE; /* somebody else has removed it: the system's entry is on */
      goto out;
    }
  else
    {
      gchar    *system_path = find_file (dirs->system, file);
      GKeyFile *system = system_path ? load_file (system_path, error) : NULL;
      gchar    *name;

      g_free (system_path);
      if (!system)
        {
          if (error && !*error)
            g_set_error_literal (error, STARTUP_ERROR, 0, _("This startup entry is no longer there."));
          goto out;
        }

      name = g_key_file_get_string (system, GROUP, G_KEY_FILE_DESKTOP_KEY_NAME, NULL);
      g_key_file_free (system);

      /* Not a copy of the entry: that would grow old when its package is updated. */
      key_file = g_key_file_new ();
      g_key_file_set_string (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_TYPE, G_KEY_FILE_DESKTOP_TYPE_APPLICATION);
      g_key_file_set_string (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_NAME, name ? name : file);
      g_key_file_set_boolean (key_file, GROUP, "Hidden", TRUE);
      g_key_file_set_boolean (key_file, GROUP, MARK, TRUE);
      g_free (name);

      if (!make_person_dir (dirs, error))
        goto out;
    }

  result = save_file (key_file, path, error);

out:
  if (key_file)
    g_key_file_free (key_file);
  g_free (path);
  return result;
}

gboolean
startup_entry_remove (StartupDirs *dirs,
                      const gchar *file,
                      gboolean     for_good,
                      GError     **error)
{
  gchar   *path = g_build_filename (dirs->person, file, NULL);
  gboolean result = move_away (path, for_good, error);

  g_free (path);
  return result;
}

typedef enum { PLAIN, NEEDS_SHELL, REFUSED } CommandKind;

static CommandKind
look_at_command (const gchar *command,
                 GError     **error)
{
  CommandKind  kind = PLAIN;
  gchar        quote = 0;
  gboolean     word_start = TRUE;
  gboolean     first_word = TRUE;
  const gchar *p;

  for (p = command; *p; p++)
    {
      if (*p == '\\')
        {
          /* systemd's generator loses it */
          g_set_error_literal (error, STARTUP_ERROR, 0,
                               _("A backslash can't be used here. Put the command into a script and add the script."));
          return REFUSED;
        }
      if (*p == '\n' || *p == '\r')
        {
          g_set_error_literal (error, STARTUP_ERROR, 0,
                               _("The command must be a single line. Put it into a script and add the script."));
          return REFUSED;
        }

      if (quote)
        {
          if (*p == quote)
            quote = 0;
          else if (quote == '"' && strchr ("$`", *p))
            kind = NEEDS_SHELL;
          word_start = FALSE;
          continue;
        }

      if (*p == ' ' || *p == '\t')
        {
          first_word = first_word && word_start;
          word_start = TRUE;
          continue;
        }

      if (*p == '"' || *p == '\'')
        quote = *p;
      else if (strchr ("|&;<>()$`*?[{#!", *p)
               || (*p == '=' && first_word)
               || (*p == '~' && word_start && !(first_word && p[1] == '/')))
        kind = NEEDS_SHELL;
      word_start = FALSE;
    }

  if (quote)
    {
      g_set_error_literal (error, STARTUP_ERROR, 0, _("A quotation mark is not closed."));
      return REFUSED;
    }
  return kind;
}

/* A field code only counts as a word of its own: "+%F" is an argument for date. */
static gboolean
is_code (const gchar *text,
         const gchar *p)
{
  return *p == '%' && p[1] && strchr ("fFuUick", p[1])
         && (p == text || g_ascii_isspace (p[-1]))
         && (!p[2] || g_ascii_isspace (p[2]));
}

/* "%" starts a field code in a file. keep_codes: "%U" and the like are meant. */
static gchar *
double_percent (const gchar *text,
                gboolean     keep_codes)
{
  GString     *result = g_string_new (NULL);
  const gchar *p;

  for (p = text; *p; p++)
    {
      g_string_append_c (result, *p);
      if (*p == '%' && !(keep_codes && is_code (text, p)))
        g_string_append_c (result, '%');
    }
  return g_string_free (result, FALSE);
}

/* At a login the field codes stand for nothing, also in quotation marks. */
static gchar *
drop_codes (const gchar *text)
{
  GString     *result = g_string_new (NULL);
  const gchar *p;

  for (p = text; *p; p++)
    if (is_code (text, p))
      p++;
    else if ((*p == '"' || *p == '\'') && (p == text || g_ascii_isspace (p[-1]))
             && p[1] == '%' && p[2] && strchr ("fFuUick", p[2])
             && p[3] == *p && (!p[4] || g_ascii_isspace (p[4])))
      p += 3;
    else
      g_string_append_c (result, *p);

  return g_strchomp (g_string_free (result, FALSE));
}

/* The Exec line for a command as a person types it, with the absolute path of
 * its program: the PATH at login can be another one. shell: it needs sh. */
gchar *
startup_command_to_exec (const gchar *command,
                         gboolean     keep_codes,
                         gboolean    *shell,
                         GError     **error)
{
  gchar      *text = g_strstrip (g_strdup (command));
  gchar      *result = NULL;
  gchar      *line = NULL;
  gchar      *path;
  gchar     **argv = NULL;
  gint        i;
  GString    *string;
  CommandKind kind;

  if (shell)
    *shell = FALSE;

  if (!*text)
    {
      g_set_error_literal (error, STARTUP_ERROR, 0, _("There is no command."));
      goto out;
    }

  kind = look_at_command (text, error);
  if (kind == REFUSED)
    goto out;

  if (kind == NEEDS_SHELL)
    {
      gchar *plain = keep_codes ? drop_codes (text) : g_strdup (text);
      gchar *quoted = g_shell_quote (plain);

      g_free (plain);
      if (shell)
        *shell = TRUE;
      line = g_strconcat ("sh -c ", quoted, NULL);
      g_free (quoted);
      result = double_percent (line, FALSE);
      goto out;
    }

  if (!g_shell_parse_argv (text, NULL, &argv, error))
    goto out;

  if (g_str_has_prefix (argv[0], "~/"))
    path = g_build_filename (g_get_home_dir (), argv[0] + 2, NULL);
  else
    path = g_strdup (argv[0]);
  g_free (argv[0]);
  argv[0] = find_program (path);
  if (!argv[0])
    {
      g_set_error (error, STARTUP_ERROR, 0, _("There is no program \"%s\"."), path);
      g_free (path);
      argv[0] = g_strdup ("");
      goto out;
    }
  g_free (path);
  if (strchr (argv[0], '%'))
    {
      g_set_error_literal (error, STARTUP_ERROR, 0,
                           _("The name of the program can't have a percent sign here. Put the command into a script and add the script."));
      goto out;
    }

  string = g_string_new (NULL);
  for (i = 0; argv[i]; i++)
    {
      gchar *quoted = *argv[i] && !strpbrk (argv[i], " \t\"'$`|&;<>()*?[#~")
                      ? g_strdup (argv[i]) : g_shell_quote (argv[i]);

      if (i)
        g_string_append_c (string, ' ');
      g_string_append (string, quoted);
      g_free (quoted);
    }
  result = double_percent (string->str, keep_codes);
  g_string_free (string, TRUE);

out:
  g_strfreev (argv);
  g_free (line);
  g_free (text);
  return result;
}

/* the other way round, for the fields of the page */
gchar *
startup_exec_to_command (const gchar *exec)
{
  gchar  **argv = NULL;
  gint     argc;
  gchar   *text;
  GString *result = g_string_new (NULL);
  gchar   *p;

  if (g_shell_parse_argv (exec, &argc, &argv, NULL) && argc == 3
      && g_str_equal (argv[1], "-c")
      && (g_str_equal (argv[0], "sh") || g_str_equal (argv[0], "/bin/sh") || g_str_equal (argv[0], "/usr/bin/sh")))
    text = g_strdup (argv[2]);
  else
    text = g_strdup (exec);
  g_strfreev (argv);

  for (p = text; *p; p++)
    {
      g_string_append_c (result, *p);
      if (p[0] == '%' && p[1] == '%')
        p++;
    }
  g_free (text);
  return g_string_free (result, FALSE);
}

static gboolean
has_field_codes (const gchar *exec)
{
  for (; *exec; exec++)
    if (*exec == '%')
      {
        if (exec[1] != '%')
          return TRUE;
        exec++;
      }
  return FALSE;
}

/* a translated name would win over the new one */
static void
remove_translations (GKeyFile    *key_file,
                     const gchar *key)
{
  gchar **keys = g_key_file_get_keys (key_file, GROUP, NULL, NULL);
  gchar  *prefix = g_strconcat (key, "[", NULL);
  gint    i;

  for (i = 0; keys && keys[i]; i++)
    if (g_str_has_prefix (keys[i], prefix))
      g_key_file_remove_key (key_file, GROUP, keys[i], NULL);
  g_free (prefix);
  g_strfreev (keys);
}

/* systemd's generator writes "\\$" and "\\`" into its unit, and the backslash
 * stays there: the shell gets another command. The session manager reads both
 * signs right, and it starts the entries that systemd is told to skip. */
static void
set_exec (GKeyFile    *key_file,
          const gchar *exec)
{
  gchar *old = g_key_file_get_string (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_EXEC, NULL);

  if (strpbrk (exec, "$`"))
    {
      g_key_file_set_boolean (key_file, GROUP, SKIP, TRUE);
      g_key_file_remove_key (key_file, GROUP, HIDDEN, NULL); /* both: started by neither */
    }
  else if (old && strpbrk (old, "$`"))
    g_key_file_remove_key (key_file, GROUP, SKIP, NULL);
  g_key_file_set_string (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_EXEC, exec);
  g_free (old);
}

/* name, command: NULL for one that the person did not change. Its program may
 * have written another one since the dialog was opened. */
gboolean
startup_entry_edit (StartupDirs *dirs,
                    const gchar *file,
                    const gchar *name,
                    const gchar *command,
                    GError     **error)
{
  gchar    *path = g_build_filename (dirs->person, file, NULL);
  GKeyFile *key_file = load_file (path, error);
  gchar    *old_exec = NULL;
  gchar    *exec = NULL;
  gboolean  result = FALSE;

  if (!key_file)
    goto out;

  if (command)
    {
      old_exec = g_key_file_get_string (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_EXEC, NULL);
      exec = startup_command_to_exec (command, old_exec && has_field_codes (old_exec), NULL, error);
      if (!exec)
        goto out;
      set_exec (key_file, exec);
      g_key_file_remove_key (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_TRY_EXEC, NULL);
    }
  if (name)
    {
      remove_translations (key_file, G_KEY_FILE_DESKTOP_KEY_NAME);
      g_key_file_set_string (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_NAME, name);
    }

  result = save_file (key_file, path, error);

out:
  if (key_file)
    g_key_file_free (key_file);
  g_free (path);
  g_free (old_exec);
  g_free (exec);
  return result;
}

static gboolean
is_name_free (StartupDirs *dirs,
              const gchar *file)
{
  gchar   *own_path = g_build_filename (dirs->person, file, NULL);
  gchar   *system_path = find_file (dirs->system, file);
  gboolean result = !system_path
                    && !g_file_test (own_path, G_FILE_TEST_EXISTS)
                    && !g_file_test (own_path, G_FILE_TEST_IS_SYMLINK)
                    && !g_strv_contains (protected_files, file);

  g_free (own_path);
  g_free (system_path);
  return result;
}

/* Writes a new file; returns its name. Never over a file that is there, and
 * never under a name that would take the place of a system entry. */
static gchar *
create_file (StartupDirs *dirs,
             GKeyFile    *key_file,
             const gchar *base,
             GError     **error)
{
  gchar *data;
  gsize  length;
  gint   i;

  if (!make_person_dir (dirs, error))
    return NULL;

  data = g_key_file_to_data (key_file, &length, NULL);
  for (i = 0; i < 1000; i++)
    {
      gchar *file = i ? g_strdup_printf ("%s-%d.desktop", base, i) : g_strconcat (base, ".desktop", NULL);
      gchar *path = g_build_filename (dirs->person, file, NULL);
      gint   fd = is_name_free (dirs, file) ? g_open (path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644) : -2;

      if (fd >= 0)
        {
          gsize done = 0;
          gint  problem = 0;

          while (done < length && !problem)
            {
              gssize n = write (fd, data + done, length - done);

              if (n >= 0)
                done += n;
              else if (errno != EINTR)
                problem = errno;
            }
          if (close (fd) != 0 && !problem)
            problem = errno;
          g_free (data);
          if (!problem)
            {
              g_free (path);
              return file;
            }
          g_unlink (path);
          g_set_error_literal (error, G_FILE_ERROR, g_file_error_from_errno (problem), g_strerror (problem));
          g_free (path);
          g_free (file);
          return NULL;
        }
      if (fd == -1 && errno != EEXIST)
        {
          g_set_error_literal (error, G_FILE_ERROR, g_file_error_from_errno (errno), g_strerror (errno));
          g_free (path);
          g_free (file);
          break;
        }
      g_free (path);
      g_free (file);
    }

  if (error && !*error)
    g_set_error_literal (error, STARTUP_ERROR, 0, _("There is no free file name for this entry."));
  g_free (data);
  return NULL;
}

gchar *
startup_add_command (StartupDirs *dirs,
                     const gchar *name,
                     const gchar *command,
                     GError     **error)
{
  gchar    *exec = startup_command_to_exec (command, FALSE, NULL, error);
  GKeyFile *key_file;
  gchar    *base;
  gchar    *result;

  if (!exec)
    return NULL;

  key_file = g_key_file_new ();
  g_key_file_set_string (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_TYPE, G_KEY_FILE_DESKTOP_TYPE_APPLICATION);
  g_key_file_set_string (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_NAME, name);
  set_exec (key_file, exec);
  g_key_file_set_string (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_ICON, "application-x-executable");

  base = g_str_to_ascii (name, "C");
  g_strcanon (base, G_CSET_a_2_z G_CSET_A_2_Z G_CSET_DIGITS "-_", '-');
  if (strlen (base) > 60)
    base[60] = '\0';
  if (strspn (base, "-_") == strlen (base))
    {
      g_free (base);
      base = g_strdup ("startup-command");
    }

  result = create_file (dirs, key_file, base, error);
  g_key_file_free (key_file);
  g_free (base);
  g_free (exec);
  return result;
}

/* path: the .desktop file of an installed program */
gchar *
startup_add_program (StartupDirs *dirs,
                     const gchar *path,
                     GError     **error)
{
  static const gchar * const dropped[] =
  {
    "OnlyShowIn", "NotShowIn", "NoDisplay", "Hidden", "TryExec", "DBusActivatable", "Actions",
    "AutostartCondition", "X-KDE-autostart-condition", SKIP, HIDDEN,
  };
  GKeyFile *key_file = load_file (path, error);
  gchar    *exec = NULL;
  gchar   **list = NULL;
  gchar    *program = NULL;
  gchar    *base = NULL;
  gchar    *result = NULL;
  gsize     length;
  guint     i;

  if (!key_file)
    return NULL;

  exec = g_key_file_get_string (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_EXEC, error);
  if (!exec || !g_shell_parse_argv (exec, NULL, &list, error))
    goto out;
  program = find_program (list[0]);
  if (!program)
    {
      g_set_error (error, STARTUP_ERROR, 0, _("There is no program \"%s\"."), list[0]);
      goto out;
    }
  /* a plain first word only; a quoted one is an absolute path as a rule */
  length = strlen (list[0]);
  if (strncmp (exec, list[0], length) == 0 && !strpbrk (program, " \t\"'$`\\"))
    {
      gchar *line = g_strconcat (program, exec + length, NULL);

      g_key_file_set_string (key_file, GROUP, G_KEY_FILE_DESKTOP_KEY_EXEC, line);
      g_free (line);
    }
  g_strfreev (list);

  for (i = 0; i < G_N_ELEMENTS (dropped); i++)
    g_key_file_remove_key (key_file, GROUP, dropped[i], NULL);
  if (strpbrk (exec, "$`\\")) /* as in set_exec (); a backslash gets lost there */
    g_key_file_set_boolean (key_file, GROUP, SKIP, TRUE);
  list = g_key_file_get_keys (key_file, GROUP, NULL, NULL);
  for (i = 0; list && list[i]; i++)
    if (g_str_has_prefix (list[i], "X-GNOME-Autostart-"))
      g_key_file_remove_key (key_file, GROUP, list[i], NULL);
  g_strfreev (list);
  list = g_key_file_get_groups (key_file, NULL);
  for (i = 0; list[i]; i++)
    if (!g_str_equal (list[i], GROUP))
      g_key_file_remove_group (key_file, list[i], NULL);

  base = g_path_get_basename (path);
  if (g_str_has_suffix (base, ".desktop"))
    base[strlen (base) - strlen (".desktop")] = '\0';
  result = create_file (dirs, key_file, base, error);

out:
  g_strfreev (list);
  g_key_file_free (key_file);
  g_free (exec);
  g_free (program);
  g_free (base);
  return result;
}
