/*
 * test-startup-entries.c - tests on directories made for each of them
 *
 * Copyright 2026 Ubuntu Unity Life Support
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <config.h>

#include <string.h>
#include <unistd.h>

#include <glib/gstdio.h>

#include "startup-entries.h"

#define HEAD "[Desktop Entry]\nType=Application\n"
#define GOOD HEAD "Name=Good\nExec=true\n"

typedef struct
{
  gchar       *top;
  gchar       *system; /* the last of the system directories */
  StartupDirs  dirs;
} Fixture;

static void
set_up (Fixture      *f,
        gconstpointer data G_GNUC_UNUSED)
{
  gchar *gnome;

  f->top = g_dir_make_tmp ("startup-XXXXXX", NULL);
  g_assert_nonnull (f->top);
  gnome = g_build_filename (f->top, "share", NULL);
  f->system = g_build_filename (f->top, "xdg", NULL);
  g_assert_cmpint (g_mkdir (gnome, 0700), ==, 0);
  g_assert_cmpint (g_mkdir (f->system, 0700), ==, 0);
  f->dirs.person = g_build_filename (f->top, "home", "autostart", NULL);
  f->dirs.system = g_new0 (gchar *, 3);
  f->dirs.system[0] = gnome;
  f->dirs.system[1] = g_strdup (f->system);
  f->dirs.desktops = g_strsplit ("Unity:Unity7:ubuntu", ":", -1);
}

static void
empty_directory (const gchar *path)
{
  GDir        *dir = g_dir_open (path, 0, NULL);
  const gchar *name;

  while (dir && (name = g_dir_read_name (dir)))
    {
      gchar *file = g_build_filename (path, name, NULL);

      g_unlink (file);
      g_free (file);
    }
  if (dir)
    g_dir_close (dir);
  g_rmdir (path);
}

static void
tear_down (Fixture      *f,
           gconstpointer data G_GNUC_UNUSED)
{
  gchar *home = g_path_get_dirname (f->dirs.person);

  empty_directory (f->dirs.person);
  g_rmdir (home);
  empty_directory (f->dirs.system[0]);
  empty_directory (f->dirs.system[1]);
  empty_directory (f->top);
  g_free (home);
  g_free (f->top);
  g_free (f->system);
  g_free (f->dirs.person);
  g_strfreev (f->dirs.system);
  g_strfreev (f->dirs.desktops);
}

static void
put (const gchar *directory,
     const gchar *file,
     const gchar *text)
{
  gchar *path = g_build_filename (directory, file, NULL);

  g_assert_cmpint (g_mkdir_with_parents (directory, 0700), ==, 0);
  g_assert_true (g_file_set_contents (path, text, -1, NULL));
  g_free (path);
}

static gchar *
get (const gchar *directory,
     const gchar *file)
{
  gchar *path = g_build_filename (directory, file, NULL);
  gchar *text = NULL;

  g_file_get_contents (path, &text, NULL, NULL);
  g_free (path);
  return text;
}

/* "on", "off", "counted", "none" or the problem; "+" after it: protected */
static const gchar *
look (Fixture     *f,
      const gchar *file)
{
  static gchar *result = NULL;
  const gchar  *problems[] = { "", "unreadable", "other desktop", "cannot start", "not installed" };
  GPtrArray    *entries = startup_entries_load (&f->dirs);
  guint         i;

  g_free (result);
  result = g_strdup ("none");
  for (i = 0; i < entries->len; i++)
    {
      StartupEntry *entry = g_ptr_array_index (entries, i);

      if (!g_str_equal (entry->file, file))
        continue;
      g_free (result);
      result = g_strconcat (!entry->listed ? "counted" :
                            entry->problem ? problems[entry->problem] :
                            entry->on ? "on" : "off",
                            entry->protected && entry->listed ? "+" : "", NULL);
    }
  g_ptr_array_unref (entries);
  return result;
}

static void
test_system (Fixture      *f,
             gconstpointer data G_GNUC_UNUSED)
{
  static const struct { const gchar *text; const gchar *result; } cases[] =
  {
    { GOOD, "on" },
    { GOOD "NoDisplay=true\n", "on" },
    { GOOD "OnlyShowIn=GNOME;Unity;\n", "on" },
    { GOOD "OnlyShowIn=GNOME;\n", "none" },
    { GOOD "NotShowIn=Unity7;\n", "none" },
    { GOOD "NotShowIn=ubuntu;\n", "none" },
    { GOOD "NotShowIn=KDE;\n", "on" },
    { GOOD "Hidden=true\n", "none" },
    { GOOD "X-GNOME-Autostart-enabled=false\n", "none" },
    { GOOD "X-GNOME-Autostart-enabled=true\n", "on" },
    { GOOD "TryExec=no-such-program\n", "none" },
    { GOOD "X-systemd-skip=true\n", "on" },
    { GOOD "X-systemd-skip=true\nX-GNOME-HiddenUnderSystemd=true\n", "none" },
    { GOOD "X-Unity-Autostart-Protected=true\n", "counted" },
    { HEAD "Name=x\nExec=no-such-program\n", "none" },
    { HEAD "Name=x\n", "none" },
    { "[Desktop Entry]\nType=Link\nName=x\nExec=true\n", "none" },
    { "no key file", "none" },
  };
  guint i;

  for (i = 0; i < G_N_ELEMENTS (cases); i++)
    {
      g_test_message ("case %u", i);
      put (f->system, "a.desktop", cases[i].text);
      g_assert_cmpstr (look (f, "a.desktop"), ==, cases[i].result);
    }

  put (f->system, "nm-applet.desktop", GOOD);
  g_assert_cmpstr (look (f, "nm-applet.desktop"), ==, "counted");
  put (f->dirs.system[0], "gnome.desktop", GOOD);
  g_assert_cmpstr (look (f, "gnome.desktop"), ==, "on");

  /* looking writes nothing */
  g_assert_false (g_file_test (f->dirs.person, G_FILE_TEST_EXISTS));
}

static void
test_person (Fixture      *f,
             gconstpointer data G_GNUC_UNUSED)
{
  static const struct { const gchar *text; const gchar *result; const gchar *protected; } cases[] =
  {
    { GOOD, "on", "counted" },
    { GOOD "Hidden=true\n", "off", "off+" },
    { GOOD "Hidden=yes\n", "off", "off+" },
    { GOOD "Hidden=On\n", "off", "off+" },
    { GOOD "Hidden=false\n", "on", "counted" },
    { GOOD "X-GNOME-Autostart-enabled=false\n", "off", "off+" },
    { GOOD "OnlyShowIn=GNOME;\n", "other desktop", "other desktop+" },
    { GOOD "NotShowIn=Unity;\n", "other desktop", "other desktop+" },
    { GOOD "TryExec=no-such-program\n", "not installed", "not installed+" },
    { HEAD "Name=x\nExec=no-such-program\n", "not installed", "not installed+" },
    { HEAD "Name=x\nExec=./true\n", "not installed", "not installed+" },
    { HEAD "Name=x\n", "cannot start", "cannot start+" },
    { "[Desktop Entry]\nType=Link\nName=x\nExec=true\n", "cannot start", "cannot start+" },
    { GOOD "X-systemd-skip=true\nX-GNOME-HiddenUnderSystemd=true\n", "cannot start", "cannot start+" },
    { GOOD "one bad line\n", "unreadable", "unreadable+" },
    /* marked, but no longer off */
    { GOOD "X-Unity-Autostart-Off=true\n", "on", "counted" },
  };
  guint i;

  for (i = 0; i < G_N_ELEMENTS (cases); i++)
    {
      g_test_message ("case %u", i);
      put (f->dirs.person, "a.desktop", cases[i].text);
      put (f->dirs.person, "nm-applet.desktop", cases[i].text);
      g_assert_cmpstr (look (f, "a.desktop"), ==, cases[i].result);
      g_assert_cmpstr (look (f, "nm-applet.desktop"), ==, cases[i].protected);

      /* the person's file counts, whatever the system's says */
      put (f->system, "a.desktop", GOOD "OnlyShowIn=GNOME;\n");
      g_assert_cmpstr (look (f, "a.desktop"), ==, cases[i].result);
    }
}

static void
test_links (Fixture      *f,
            gconstpointer data G_GNUC_UNUSED)
{
  gchar *link = g_build_filename (f->dirs.person, "a.desktop", NULL);
  gchar *target = g_build_filename (f->top, "target", NULL);
  gchar *text;

  put (f->system, "a.desktop", GOOD);
  g_assert_cmpint (g_mkdir_with_parents (f->dirs.person, 0700), ==, 0);

  g_assert_cmpint (symlink ("/dev/null", link), ==, 0);
  g_assert_cmpstr (look (f, "a.desktop"), ==, "on");
  g_unlink (link);
  g_assert_cmpint (symlink ("/no/such/file", link), ==, 0);
  g_assert_cmpstr (look (f, "a.desktop"), ==, "on");
  g_assert_true (startup_entry_switch (&f->dirs, "a.desktop", FALSE, NULL));
  g_assert_cmpstr (look (f, "a.desktop"), ==, "off");
  g_unlink (link);

  /* the target of a link stays as it is */
  g_assert_true (g_file_set_contents (target, GOOD, -1, NULL));
  g_assert_cmpint (symlink (target, link), ==, 0);
  g_assert_cmpstr (look (f, "a.desktop"), ==, "on");
  g_assert_true (startup_entry_switch (&f->dirs, "a.desktop", FALSE, NULL));
  g_assert_cmpstr (look (f, "a.desktop"), ==, "off");
  g_assert_true (g_file_get_contents (target, &text, NULL, NULL));
  g_assert_cmpstr (text, ==, GOOD);
  g_free (text);

  g_free (link);
  g_free (target);
}

static void
test_switch_system (Fixture      *f,
                    gconstpointer data G_GNUC_UNUSED)
{
  gchar *text;

  put (f->system, "a.desktop", GOOD "Name[ru]=x\n");
  g_assert_true (startup_entry_switch (&f->dirs, "a.desktop", FALSE, NULL));
  text = get (f->dirs.person, "a.desktop");
  g_assert_cmpstr (text, ==, HEAD "Name=Good\nHidden=true\nX-Unity-Autostart-Off=true\n");
  g_free (text);
  g_assert_cmpstr (look (f, "a.desktop"), ==, "off");

  /* a second window of the page: off already */
  g_assert_true (startup_entry_switch (&f->dirs, "a.desktop", FALSE, NULL));
  text = get (f->dirs.person, "a.desktop");
  g_assert_cmpstr (text, ==, HEAD "Name=Good\nHidden=true\nX-Unity-Autostart-Off=true\n");
  g_free (text);

  g_assert_true (startup_entry_switch (&f->dirs, "a.desktop", TRUE, NULL));
  g_assert_null (get (f->dirs.person, "a.desktop"));
  g_assert_cmpstr (look (f, "a.desktop"), ==, "on");
  g_assert_true (startup_entry_switch (&f->dirs, "a.desktop", TRUE, NULL));

  /* protected and off: listed, so that one sees why something is missing */
  put (f->system, "nm-applet.desktop", GOOD);
  g_assert_true (startup_entry_switch (&f->dirs, "nm-applet.desktop", FALSE, NULL));
  g_assert_cmpstr (look (f, "nm-applet.desktop"), ==, "off+");

  /* the package has gone */
  g_assert_true (startup_entry_switch (&f->dirs, "a.desktop", FALSE, NULL));
  text = g_build_filename (f->system, "a.desktop", NULL);
  g_unlink (text);
  g_free (text);
  g_assert_cmpstr (look (f, "a.desktop"), ==, "not installed");

  /* ... or its entry is not for Unity any more */
  put (f->system, "a.desktop", GOOD "OnlyShowIn=GNOME;\n");
  g_assert_cmpstr (look (f, "a.desktop"), ==, "none");

  g_assert_false (startup_entry_switch (&f->dirs, "no-such.desktop", FALSE, NULL));
}

static void
test_switch_edited (Fixture      *f,
                    gconstpointer data G_GNUC_UNUSED)
{
  gchar *text;

  /* our file, to which somebody has given a command */
  put (f->system, "a.desktop", GOOD);
  put (f->dirs.person, "a.desktop",
       GOOD "Hidden=true\nX-Unity-Autostart-Off=true\nX-GNOME-Autostart-enabled=false\n");
  g_assert_cmpstr (look (f, "a.desktop"), ==, "off");
  g_assert_true (startup_entry_switch (&f->dirs, "a.desktop", TRUE, NULL));
  text = get (f->dirs.person, "a.desktop");
  g_assert_cmpstr (text, ==, GOOD);
  g_free (text);
  g_assert_cmpstr (look (f, "a.desktop"), ==, "on");

  /* with the mark left in it and off again, it is the person's */
  put (f->dirs.person, "b.desktop", GOOD "X-Unity-Autostart-Off=true\n");
  g_assert_true (startup_entry_switch (&f->dirs, "b.desktop", FALSE, NULL));
  g_assert_cmpstr (look (f, "b.desktop"), ==, "off");
}

static void
test_switch_person (Fixture      *f,
                    gconstpointer data G_GNUC_UNUSED)
{
  static const gchar before[] =
    "# my file\n[Desktop Entry]\nType=Application\nName=Good\nName[ru]=\320\257\n# why\nExec=true\nX-Mine=1\n\n[Other]\na=b\n";
  gchar   *text;
  gchar   *path;
  GStatBuf info;

  put (f->dirs.person, "a.desktop", before);
  g_assert_true (startup_entry_switch (&f->dirs, "a.desktop", FALSE, NULL));
  g_assert_cmpstr (look (f, "a.desktop"), ==, "off");
  text = get (f->dirs.person, "a.desktop");
  g_assert_nonnull (strstr (text, "# my file\n"));
  g_assert_nonnull (strstr (text, "# why\nExec=true\nX-Mine=1\n"));
  g_assert_nonnull (strstr (text, "[Other]\na=b\n"));
  g_free (text);
  g_assert_true (startup_entry_switch (&f->dirs, "a.desktop", TRUE, NULL));
  text = get (f->dirs.person, "a.desktop");
  g_assert_cmpstr (text, ==, before);
  g_free (text);

  /* changed by its program since the page was opened */
  put (f->dirs.person, "a.desktop", GOOD "X-New=1\n");
  g_assert_true (startup_entry_switch (&f->dirs, "a.desktop", FALSE, NULL));
  text = get (f->dirs.person, "a.desktop");
  g_assert_nonnull (strstr (text, "X-New=1\n"));
  g_free (text);

  /* the mode stays */
  path = g_build_filename (f->dirs.person, "a.desktop", NULL);
  g_assert_cmpint (g_chmod (path, 0600), ==, 0);
  g_assert_true (startup_entry_switch (&f->dirs, "a.desktop", TRUE, NULL));
  g_assert_cmpint (g_stat (path, &info), ==, 0);
  g_assert_cmpint (info.st_mode & 0777, ==, 0600);
  g_free (path);

  /* a file that can't be read is not touched */
  put (f->dirs.person, "a.desktop", GOOD "one bad line\n");
  g_assert_false (startup_entry_switch (&f->dirs, "a.desktop", FALSE, NULL));
  text = get (f->dirs.person, "a.desktop");
  g_assert_cmpstr (text, ==, GOOD "one bad line\n");
  g_free (text);

  g_assert_true (startup_entry_remove (&f->dirs, "a.desktop", TRUE, NULL));
  g_assert_cmpstr (look (f, "a.desktop"), ==, "none");
}

static void
test_read_only (Fixture      *f,
                gconstpointer data G_GNUC_UNUSED)
{
  GError *error = NULL;
  gchar  *home = g_path_get_dirname (f->dirs.person);

  if (geteuid () == 0)
    {
      g_test_skip ("root can write everywhere");
      g_free (home);
      return;
    }
  put (f->system, "a.desktop", GOOD);
  g_assert_cmpint (g_mkdir (home, 0500), ==, 0);
  g_assert_false (startup_entry_switch (&f->dirs, "a.desktop", FALSE, &error));
  g_assert_error (error, G_FILE_ERROR, G_FILE_ERROR_ACCES);
  g_clear_error (&error);
  g_assert_null (startup_add_command (&f->dirs, "x", "true", &error));
  g_assert_error (error, G_FILE_ERROR, G_FILE_ERROR_ACCES);
  g_clear_error (&error);
  g_assert_cmpstr (look (f, "a.desktop"), ==, "on");
  g_free (home);
}

static void
test_command (void)
{
  static const struct { const gchar *text; const gchar *exec; gboolean shell; } cases[] =
  {
    { "true", "@", FALSE },
    { "  true a  b ", "@ a b", FALSE },
    { "true 'a b' \"c d\"", "@ 'a b' 'c d'", FALSE },
    { "true 100%", "@ 100%%", FALSE },
    { "true %U", "@ %%U", FALSE },
    { "true ''", "@ ''", FALSE },
    { "true '$HOME'", "@ '$HOME'", FALSE },
    { "true '~/x'", "@ '~/x'", FALSE },
    { "true --a=b", "@ --a=b", FALSE },
    { "true ~/x", "sh -c 'true ~/x'", TRUE },
    { "true $HOME", "sh -c 'true $HOME'", TRUE },
    { "true \"$HOME/x\"", "sh -c 'true \"$HOME/x\"'", TRUE },
    { "date +%H | cat", "sh -c 'date +%%H | cat'", TRUE },
    { "A=b true", "sh -c 'A=b true'", TRUE },
    { "a && b", "sh -c 'a && b'", TRUE },
    { "", NULL, FALSE },
    { "   ", NULL, FALSE },
    { "no-such-program", NULL, FALSE },
    { "./true", NULL, FALSE },
    { "~/no/such/program", NULL, FALSE },
    { "true a\\ b", NULL, FALSE },
    { "true 'a", NULL, FALSE },
    { "true \"a", NULL, FALSE },
    { "true\ntrue", NULL, FALSE },
  };
  gchar *program = g_find_program_in_path ("true");
  guint  i;

  for (i = 0; i < G_N_ELEMENTS (cases); i++)
    {
      GError  *error = NULL;
      gboolean shell;
      gchar   *exec = startup_command_to_exec (cases[i].text, FALSE, &shell, &error);
      gchar   *wanted = NULL;

      g_test_message ("case %u: %s", i, cases[i].text);
      if (cases[i].exec && cases[i].exec[0] == '@')
        wanted = g_strconcat (program, cases[i].exec + 1, NULL);
      else
        wanted = g_strdup (cases[i].exec);
      g_assert_cmpstr (exec, ==, wanted);
      g_assert_true ((error == NULL) == (wanted != NULL));
      if (exec)
        {
          gchar *back = startup_exec_to_command (exec);
          gchar *again;

          g_assert_cmpint (shell, ==, cases[i].shell);
          if (shell)
            g_assert_cmpstr (back, ==, cases[i].text);
          /* written again, it is the same */
          again = startup_command_to_exec (back, FALSE, NULL, NULL);
          g_assert_cmpstr (again, ==, exec);
          g_free (back);
          g_free (again);
        }
      g_clear_error (&error);
      g_free (exec);
      g_free (wanted);
    }
  g_free (program);
}

/* what a parser of Exec lines makes of a command for the shell */
static void
test_command_quoting (void)
{
  static const gchar * const commands[] =
  {
    "echo \"$HOME\" `id -u` | cat",
    "echo 'one two' && ls \"$HOME/a b\"",
    "cd ~/x && ./run --x='50%' \"it's\"",
    "echo '\320\257 \320\270 \321\202\321\213'\t;true",
  };
  guint i;

  for (i = 0; i < G_N_ELEMENTS (commands); i++)
    {
      gchar  *exec = startup_command_to_exec (commands[i], FALSE, NULL, NULL);
      gchar  *back;
      gchar **argv;
      gint    argc;

      g_assert_nonnull (exec);
      g_assert_true (g_shell_parse_argv (exec, &argc, &argv, NULL));
      g_assert_cmpint (argc, ==, 3);
      back = startup_exec_to_command (exec);
      g_assert_cmpstr (back, ==, commands[i]);
      g_strfreev (argv);
      g_free (back);
      g_free (exec);
    }
}

static void
test_add (Fixture      *f,
          gconstpointer data G_GNUC_UNUSED)
{
  GError *error = NULL;
  gchar  *path = g_build_filename (f->top, "nm-applet.desktop", NULL);
  gchar  *program = g_find_program_in_path ("true");
  gchar  *file;
  gchar  *text;
  gchar  *wanted;

  /* the name of a part of the desktop is never taken */
  g_assert_true (g_file_set_contents (path,
    HEAD "Name=App\nExec=true --new %U\nIcon=app\nOnlyShowIn=GNOME;\nNoDisplay=true\nTryExec=x\n"
    "DBusActivatable=true\nActions=a;\nX-GNOME-Autostart-Delay=5\nX-systemd-skip=true\n\n[Desktop Action a]\nName=A\nExec=true\n",
    -1, NULL));
  file = startup_add_program (&f->dirs, path, &error);
  g_assert_no_error (error);
  g_assert_cmpstr (file, ==, "nm-applet-1.desktop");
  text = get (f->dirs.person, file);
  wanted = g_strdup_printf (HEAD "Name=App\nExec=%s --new %%U\nIcon=app\n", program);
  g_assert_cmpstr (g_strchomp (text), ==, g_strchomp (wanted));
  g_free (text);
  g_free (wanted);
  g_assert_cmpstr (look (f, file), ==, "on");

  /* an unchanged command stays; a changed one keeps its field codes, but not
   * for the shell */
  g_assert_true (startup_entry_edit (&f->dirs, file, "Other", NULL, &error));
  text = get (f->dirs.person, file);
  g_assert_nonnull (strstr (text, "--new %U\n"));
  g_assert_nonnull (strstr (text, "Name=Other\n"));
  g_free (text);
  g_assert_true (startup_entry_edit (&f->dirs, file, "Other", "true --old %U 5%", &error));
  text = get (f->dirs.person, file);
  g_assert_nonnull (strstr (text, "true --old %U 5%%\n"));
  g_free (text);
  g_assert_true (startup_entry_edit (&f->dirs, file, NULL, "A=b true --old %U", &error));
  text = get (f->dirs.person, file);
  g_assert_nonnull (strstr (text, "Name=Other\n"));
  g_assert_nonnull (strstr (text, "Exec=sh -c 'A=b true --old'\n"));
  g_free (text);

  /* letters after a percent sign inside a word are no field codes */
  put (f->dirs.person, "codes.desktop", HEAD "Name=Codes\nExec=true %u\n");
  g_assert_true (startup_entry_edit (&f->dirs, "codes.desktop", NULL, "true a%F0 +%k %u", &error));
  text = get (f->dirs.person, "codes.desktop");
  g_assert_nonnull (strstr (text, "true a%%F0 +%%k %u\n"));
  g_free (text);
  g_assert_true (startup_entry_edit (&f->dirs, "codes.desktop", NULL, "true $(date +%F_%H%k) %u", &error));
  text = get (f->dirs.person, "codes.desktop");
  g_assert_cmpstr (text, ==, HEAD "Name=Codes\nExec=sh -c 'true $(date +%%F_%%H%%k)'\nX-systemd-skip=true\n");
  g_free (text);

  /* a field code in quotation marks is one too */
  put (f->dirs.person, "codes.desktop", HEAD "Name=Codes\nExec=true \"%u\"\n");
  g_assert_true (startup_entry_edit (&f->dirs, "codes.desktop", NULL, "true -a \"%u\" \"%F0\"", &error));
  text = get (f->dirs.person, "codes.desktop");
  g_assert_nonnull (strstr (text, "true -a %u %%F0\n"));
  g_free (text);
  g_assert_true (startup_entry_edit (&f->dirs, "codes.desktop", NULL, "true \"%F0\" \"%u\" x\"%u\" '%k' | cat '%U'", &error));
  text = get (f->dirs.person, "codes.desktop");
  g_assert_nonnull (strstr (text, "Exec=sh -c 'true \"%%F0\"  x\"%%u\"  | cat'\n"));
  g_free (text);

  /* "$" and "`" are not for systemd */
  g_assert_true (startup_entry_edit (&f->dirs, "codes.desktop", NULL, "true | cat", &error));
  text = get (f->dirs.person, "codes.desktop");
  g_assert_cmpstr (text, ==, HEAD "Name=Codes\nExec=sh -c 'true | cat'\n");
  g_free (text);
  put (f->dirs.person, "hidden.desktop", GOOD "X-GNOME-HiddenUnderSystemd=true\n");
  g_assert_true (startup_entry_edit (&f->dirs, "hidden.desktop", NULL, "true $HOME", &error));
  g_assert_cmpstr (look (f, "hidden.desktop"), ==, "on");
  g_free (startup_add_command (&f->dirs, "Dollar", "true '$HOME'", &error));
  text = get (f->dirs.person, "Dollar.desktop");
  g_assert_nonnull (strstr (text, "X-systemd-skip=true\n"));
  g_free (text);
  g_assert_cmpstr (look (f, "Dollar.desktop"), ==, "on");
  g_free (file);

  g_free (path);
  path = g_build_filename (f->top, "wine.desktop", NULL);
  g_assert_true (g_file_set_contents (path, HEAD "Name=Wine\nExec=true \"C:\\\\\\\\x.exe\"\n", -1, NULL));
  g_free (startup_add_program (&f->dirs, path, &error));
  g_assert_no_error (error);
  text = get (f->dirs.person, "wine.desktop");
  g_assert_nonnull (strstr (text, "true \"C:\\\\\\\\x.exe\"\nX-systemd-skip=true\n"));
  g_free (text);

  /* a name of a system entry, one that is taken, one without letters */
  put (f->system, "Mail.desktop", GOOD);
  file = startup_add_command (&f->dirs, "Mail", "true", &error);
  g_assert_cmpstr (file, ==, "Mail-1.desktop");
  g_free (file);
  file = startup_add_command (&f->dirs, "Mail", "true | cat", &error);
  g_assert_cmpstr (file, ==, "Mail-2.desktop");
  g_assert_true (startup_entry_edit (&f->dirs, file, NULL, "true | cat -n; date +%H", &error));
  g_assert_true (startup_entry_edit (&f->dirs, file, "Mail 2", NULL, &error));
  text = get (f->dirs.person, file);
  g_assert_nonnull (strstr (text, "Exec=sh -c 'true | cat -n; date +%%H'\n"));
  g_free (text);
  g_free (file);
  file = startup_add_command (&f->dirs, "../..", "true", &error);
  g_assert_cmpstr (file, ==, "startup-command.desktop");
  g_free (file);
  g_assert_no_error (error);

  g_assert_null (startup_add_command (&f->dirs, "x", "no-such-program", &error));
  g_assert_nonnull (error);
  g_clear_error (&error);

  g_free (path);
  g_free (program);
}

static void
test_names (Fixture      *f,
            gconstpointer data G_GNUC_UNUSED)
{
  GPtrArray *entries;
  guint      i;
  gchar     *path = g_build_filename (f->top, "a%b", NULL);
  GError    *error = NULL;

  /* our comment is for the system's entry, not for one's own */
  put (f->system, "update-notifier.desktop", GOOD "Comment=system\n");
  put (f->system, "zeitgeist-datahub.desktop", GOOD "Comment=system\n");
  put (f->dirs.person, "update-notifier.desktop", GOOD "Comment=mine\n");
  /* a file name that is not UTF-8, and no name in the file */
  put (f->dirs.person, "caf\xe9.desktop", HEAD "Exec=true\n");

  entries = startup_entries_load (&f->dirs);
  g_assert_cmpint (entries->len, ==, 3);
  for (i = 0; i < entries->len; i++)
    {
      StartupEntry *entry = g_ptr_array_index (entries, i);

      g_assert_true (g_utf8_validate (entry->name, -1, NULL));
      if (g_str_equal (entry->file, "update-notifier.desktop"))
        g_assert_cmpstr (entry->comment, ==, "mine");
      else if (g_str_equal (entry->file, "zeitgeist-datahub.desktop"))
        g_assert_cmpstr (entry->comment, !=, "system");
      else
        g_assert_true (g_str_has_prefix (entry->name, "caf"));
    }
  g_ptr_array_unref (entries);

  /* systemd makes no unit for such a program */
  g_assert_true (g_file_set_contents (path, "", -1, NULL));
  g_assert_cmpint (g_chmod (path, 0755), ==, 0);
  g_assert_null (startup_command_to_exec (path, FALSE, NULL, &error));
  g_assert_nonnull (error);
  g_error_free (error);
  g_unlink (path);
  g_free (path);
}

static void
test_edit_name (Fixture      *f,
                gconstpointer data G_GNUC_UNUSED)
{
  gchar *text;

  put (f->dirs.person, "a.desktop", GOOD "Name[ru]=x\nName[uk]=y\nComment[ru]=z\n");
  g_assert_true (startup_entry_edit (&f->dirs, "a.desktop", "New", NULL, NULL));
  text = get (f->dirs.person, "a.desktop");
  g_assert_cmpstr (text, ==, HEAD "Name=New\nExec=true\nComment[ru]=z\n");
  g_free (text);
}

int
main (int    argc,
      char **argv)
{
  g_test_init (&argc, &argv, NULL);

#define ADD(path, func) g_test_add (path, Fixture, NULL, set_up, func, tear_down)
  ADD ("/startup/system", test_system);
  ADD ("/startup/person", test_person);
  ADD ("/startup/links", test_links);
  ADD ("/startup/switch-system", test_switch_system);
  ADD ("/startup/switch-edited", test_switch_edited);
  ADD ("/startup/switch-person", test_switch_person);
  ADD ("/startup/read-only", test_read_only);
  ADD ("/startup/add", test_add);
  ADD ("/startup/names", test_names);
  ADD ("/startup/edit-name", test_edit_name);
  g_test_add_func ("/startup/command", test_command);
  g_test_add_func ("/startup/command-quoting", test_command_quoting);

  return g_test_run ();
}
