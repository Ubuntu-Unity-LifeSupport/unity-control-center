/*
 * cc-startup-panel.c - what starts when a person logs in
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

#include <glib/gi18n-lib.h>
#include <gio/gdesktopappinfo.h>

#include "cc-startup-panel.h"
#include "startup-entries.h"

CC_PANEL_REGISTER (CcStartupPanel, cc_startup_panel)

#define STARTUP_PANEL_PRIVATE(o) \
  (G_TYPE_INSTANCE_GET_PRIVATE ((o), CC_TYPE_STARTUP_PANEL, CcStartupPanelPrivate))

#define ICON_SIZE 32

struct _CcStartupPanelPrivate
{
  StartupDirs  *dirs;
  GPtrArray    *entries;
  GFileMonitor *monitor;
  GHashTable   *seen;   /* protected entries that were listed since the page was opened */
  guint         reload_id;
  gchar        *shown;  /* file of the entry to bring into view */
  guint         show_id;
  GList        *dialogs; /* open ones, the uppermost first */

  GtkWidget    *list;
  GtkWidget    *remove;
  GtkWidget    *edit;
  GtkWidget    *hidden_label;
};

static void reload (CcStartupPanel *self);

static GtkWindow *
get_window (CcStartupPanel *self)
{
  return GTK_WINDOW (gtk_widget_get_toplevel (GTK_WIDGET (self)));
}

/* The page can go while its dialog is open: another one can be asked for from
 * outside. dispose () closes the dialog then. Whoever calls this holds a
 * reference to the page and looks at is_open () afterwards. */
static gint
run_and_destroy (CcStartupPanel *self,
                 GtkWidget      *dialog,
                 gboolean        destroy)
{
  gint response;

  g_object_ref (dialog);
  self->priv->dialogs = g_list_prepend (self->priv->dialogs, dialog);
  response = gtk_dialog_run (GTK_DIALOG (dialog));
  self->priv->dialogs = g_list_remove (self->priv->dialogs, dialog);
  if (destroy)
    gtk_widget_destroy (dialog);
  g_object_unref (dialog);

  return response;
}

static gboolean
is_open (CcStartupPanel *self)
{
  return self->priv->list != NULL;
}

static void
show_error (CcStartupPanel *self,
            GtkWindow      *parent,
            const gchar    *text,
            GError         *error)
{
  GtkWidget *dialog = gtk_message_dialog_new (parent, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
                                              GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "%s", text);

  gtk_message_dialog_format_secondary_text (GTK_MESSAGE_DIALOG (dialog), "%s", error->message);
  run_and_destroy (self, dialog, TRUE);
  g_error_free (error);
}

typedef struct
{
  CcStartupPanel *self;
  GError         *error;
} SwitchError;

/* not from within the switch, which is in the middle of its movement */
static gboolean
on_switch_error (gpointer data)
{
  SwitchError *e = data;

  if (is_open (e->self))
    show_error (e->self, get_window (e->self), _("This could not be changed."), e->error);
  else
    g_error_free (e->error);
  reload (e->self);
  g_object_unref (e->self);
  g_free (e);
  return G_SOURCE_REMOVE;
}

static StartupEntry *
get_entry (GtkListBoxRow *row)
{
  return row ? g_object_get_data (G_OBJECT (row), "entry") : NULL;
}

static gboolean
can_edit (StartupEntry *entry)
{
  return entry && entry->kind == STARTUP_PERSON
         && (entry->problem == STARTUP_FINE || entry->problem == STARTUP_NOT_INSTALLED);
}

/* The switch of a system entry that is off belongs to our own file: that one
 * goes with the switch, not with "-". */
static gboolean
can_remove (StartupEntry *entry)
{
  return entry && (entry->kind == STARTUP_PERSON
                   || (entry->kind == STARTUP_MARKED && entry->problem != STARTUP_FINE));
}

static void
on_row_selected (GtkListBox     *list,
                 GtkListBoxRow  *row,
                 CcStartupPanel *self)
{
  StartupEntry *entry = get_entry (row);

  gtk_widget_set_sensitive (self->priv->remove, can_remove (entry));
  gtk_widget_set_sensitive (self->priv->edit, can_edit (entry));
}

static gboolean
on_switch (GtkSwitch      *widget,
           gboolean        on,
           CcStartupPanel *self)
{
  StartupEntry *entry = g_object_get_data (G_OBJECT (widget), "entry");
  SwitchError  *e;
  GError       *error = NULL;

  if (startup_entry_switch (self->priv->dirs, entry->file, on, &error))
    return FALSE;

  e = g_new (SwitchError, 1);
  e->self = g_object_ref (self);
  e->error = error;
  g_idle_add (on_switch_error, e);
  return TRUE;
}

static const gchar *
get_reason (StartupEntry *entry)
{
  switch (entry->problem)
    {
    case STARTUP_UNREADABLE:
      return _("Can't be read");
    case STARTUP_OTHER_DESKTOP:
      return _("Not for this desktop");
    case STARTUP_CANNOT_START:
      return _("Can't be started");
    case STARTUP_NOT_INSTALLED:
      return _("Not installed");
    case STARTUP_FINE:
    default:
      return entry->protected ? _("Part of the desktop") : NULL;
    }
}

static GtkWidget *
new_icon (const gchar *name)
{
  GtkWidget *image;

  if (name && g_path_is_absolute (name))
    {
      GFile *file = g_file_new_for_path (name);
      GIcon *icon = g_file_icon_new (file);

      image = gtk_image_new_from_gicon (icon, GTK_ICON_SIZE_DND);
      g_object_unref (icon);
      g_object_unref (file);
    }
  else if (name && gtk_icon_theme_has_icon (gtk_icon_theme_get_default (), name))
    image = gtk_image_new_from_icon_name (name, GTK_ICON_SIZE_DND);
  else
    image = gtk_image_new_from_icon_name ("application-x-executable", GTK_ICON_SIZE_DND);

  gtk_image_set_pixel_size (GTK_IMAGE (image), ICON_SIZE);
  return image;
}

/* the whole text, if a part of it is cut off */
static gboolean
on_query_tooltip (GtkWidget  *label,
                  gint        x,
                  gint        y,
                  gboolean    keyboard,
                  GtkTooltip *tooltip,
                  gpointer    data)
{
  if (!pango_layout_is_ellipsized (gtk_label_get_layout (GTK_LABEL (label))))
    return FALSE;

  gtk_tooltip_set_text (tooltip, gtk_label_get_text (GTK_LABEL (label)));
  return TRUE;
}

static GtkWidget *
new_label (const gchar *text,
           gboolean     dim)
{
  GtkWidget *label = gtk_label_new (text);

  gtk_label_set_xalign (GTK_LABEL (label), 0.0);
  gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_END);
  gtk_widget_set_has_tooltip (label, TRUE);
  g_signal_connect (label, "query-tooltip", G_CALLBACK (on_query_tooltip), NULL);
  if (dim)
    gtk_style_context_add_class (gtk_widget_get_style_context (label), "dim-label");
  return label;
}

/* icon, name, a dim second line */
static GtkWidget *
new_line (const gchar *icon,
          const gchar *name,
          const gchar *comment)
{
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
  GtkWidget *texts = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);

  g_object_set (box, "margin", 6, "margin-start", 12, "margin-end", 12, NULL);
  gtk_box_pack_start (GTK_BOX (box), new_icon (icon), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (texts), new_label (name, FALSE), TRUE, TRUE, 0);
  if (comment && *comment)
    gtk_box_pack_start (GTK_BOX (texts), new_label (comment, TRUE), FALSE, FALSE, 0);
  gtk_widget_set_valign (texts, GTK_ALIGN_CENTER);
  gtk_box_pack_start (GTK_BOX (box), texts, TRUE, TRUE, 0);

  return box;
}

static GtkWidget *
new_row (CcStartupPanel *self,
         StartupEntry   *entry)
{
  GtkWidget   *row = gtk_list_box_row_new ();
  GtkWidget   *line = new_line (entry->icon, entry->name,
                                entry->comment && *entry->comment ? entry->comment : entry->command);
  const gchar *reason = get_reason (entry);
  const gchar *comment;
  gchar       *description;
  AtkObject   *accessible;
  GtkWidget   *toggle = NULL;
  GtkWidget   *widget;

  if (entry->problem == STARTUP_FINE)
    {
      widget = toggle = gtk_switch_new ();
      gtk_switch_set_active (GTK_SWITCH (widget), entry->on);
      gtk_widget_set_valign (widget, GTK_ALIGN_CENTER);
      atk_object_set_name (gtk_widget_get_accessible (widget), entry->name);
      g_object_set_data (G_OBJECT (widget), "entry", entry);
      g_signal_connect (widget, "state-set", G_CALLBACK (on_switch), self);
      gtk_box_pack_end (GTK_BOX (line), widget, FALSE, FALSE, 0);
    }
  if (reason)
    gtk_box_pack_end (GTK_BOX (line), new_label (reason, TRUE), FALSE, FALSE, 0);

  gtk_container_add (GTK_CONTAINER (row), line);
  accessible = gtk_widget_get_accessible (row);
  atk_object_set_name (accessible, entry->name);
  comment = entry->comment && *entry->comment ? entry->comment : entry->command;
  description = g_strjoin (". ", reason ? reason : (comment ? comment : ""), reason ? comment : NULL, NULL);
  atk_object_set_description (accessible, description);
  g_free (description);
  g_object_set_data (G_OBJECT (row), "entry", entry);
  g_object_set_data (G_OBJECT (row), "switch", toggle);
  gtk_widget_show_all (row);

  return row;
}

/* TRUE if the row looks as a new one for this entry would */
static gboolean
shows (GtkListBoxRow *row,
       StartupEntry  *entry)
{
  StartupEntry *old = get_entry (row);
  GtkWidget    *toggle = row ? g_object_get_data (G_OBJECT (row), "switch") : NULL;

  return old
         && g_strcmp0 (old->file, entry->file) == 0
         && g_strcmp0 (old->name, entry->name) == 0
         && g_strcmp0 (old->comment, entry->comment) == 0
         && g_strcmp0 (old->command, entry->command) == 0
         && g_strcmp0 (old->icon, entry->icon) == 0
         && old->problem == entry->problem
         && old->protected == entry->protected
         && (!toggle || gtk_switch_get_active (GTK_SWITCH (toggle)) == entry->on);
}

static GtkListBoxRow *
find_row (GtkListBox  *list,
          const gchar *file)
{
  GtkListBoxRow *row;
  gint           i;

  for (i = 0; (row = gtk_list_box_get_row_at_index (list, i)); i++)
    if (g_strcmp0 (get_entry (row)->file, file) == 0)
      return row;
  return NULL;
}

static gboolean
is_in (GPtrArray   *listed,
       const gchar *file)
{
  guint i;

  for (i = 0; i < listed->len; i++)
    if (g_strcmp0 (((StartupEntry *) g_ptr_array_index (listed, i))->file, file) == 0)
      return TRUE;
  return FALSE;
}

/* A row stays if it shows the same entry at the same place: the list does not
 * jump, a click or the focus is not lost, and a screen reader does not read
 * everything again. */
static void
update_rows (CcStartupPanel *self,
             GPtrArray      *listed)
{
  GtkListBox    *list = GTK_LIST_BOX (self->priv->list);
  StartupEntry  *selected = get_entry (gtk_list_box_get_selected_row (list));
  GtkWidget     *focus = gtk_container_get_focus_child (GTK_CONTAINER (list));
  StartupEntry  *focused = focus ? get_entry (GTK_LIST_BOX_ROW (focus)) : NULL;
  gint           index = focus ? gtk_list_box_row_get_index (GTK_LIST_BOX_ROW (focus)) : -1;
  gboolean       on_the_switch = focus && gtk_container_get_focus_child (GTK_CONTAINER (focus));
  gboolean       focus_gone = focused && !is_in (listed, focused->file);
  GtkAdjustment *place = gtk_list_box_get_adjustment (list);
  gdouble        value = gtk_adjustment_get_value (place);
  GtkWidget     *target = NULL;
  GtkListBoxRow *row;
  guint          i;

  for (i = 0; (row = gtk_list_box_get_row_at_index (list, i)); )
    if (is_in (listed, get_entry (row)->file))
      i++;
    else
      gtk_widget_destroy (GTK_WIDGET (row));

  for (i = 0; i < listed->len; i++)
    {
      StartupEntry *entry = g_ptr_array_index (listed, i);
      GtkWidget    *new;

      row = gtk_list_box_get_row_at_index (list, i);
      if (shows (row, entry))
        {
          g_object_set_data (G_OBJECT (row), "entry", entry);
          if (g_object_get_data (G_OBJECT (row), "switch"))
            g_object_set_data (g_object_get_data (G_OBJECT (row), "switch"), "entry", entry);
          continue;
        }

      row = find_row (list, entry->file);
      new = new_row (self, entry);
      gtk_list_box_insert (list, new, i);
      if (selected && g_strcmp0 (selected->file, entry->file) == 0)
        gtk_list_box_select_row (list, GTK_LIST_BOX_ROW (new));
      if (focused && g_strcmp0 (focused->file, entry->file) == 0)
        target = new;
      if (row)
        gtk_widget_destroy (GTK_WIDGET (row));
    }

  if (target)
    {
      gtk_widget_grab_focus (target);
      if (on_the_switch)
        gtk_widget_child_focus (target, GTK_DIR_TAB_FORWARD);
    }
  else if (focus_gone && listed->len > 0)
    /* its row has gone: the next one, not its switch */
    gtk_widget_grab_focus (GTK_WIDGET (gtk_list_box_get_row_at_index (list, MIN (index, (gint) listed->len - 1))));

  /* a new row has no place yet: the focus on it moves the list to the top */
  gtk_adjustment_set_value (place, value);
}

static void
reload (CcStartupPanel *self)
{
  CcStartupPanelPrivate *priv = self->priv;
  GPtrArray             *entries;
  GPtrArray             *listed;
  gint                   n_hidden = 0;
  guint                  i;

  if (!is_open (self))
    return;

  entries = startup_entries_load (priv->dirs);
  listed = g_ptr_array_new ();
  for (i = 0; i < entries->len; i++)
    {
      StartupEntry *entry = g_ptr_array_index (entries, i);

      if (entry->listed && entry->protected)
        g_hash_table_add (priv->seen, g_strdup (entry->file));
      if (!entry->listed && !g_hash_table_contains (priv->seen, entry->file))
        n_hidden++;
      else
        g_ptr_array_add (listed, entry);
    }

  update_rows (self, listed);
  g_ptr_array_unref (listed);
  if (priv->entries)
    g_ptr_array_unref (priv->entries);
  priv->entries = entries;
  on_row_selected (GTK_LIST_BOX (priv->list), gtk_list_box_get_selected_row (GTK_LIST_BOX (priv->list)), self);

  gtk_widget_set_visible (priv->hidden_label, n_hidden > 0);
  if (n_hidden > 0)
    {
      gchar *text = g_strdup_printf (ngettext ("%d part of the desktop is not listed here.",
                                               "%d parts of the desktop are not listed here.", n_hidden), n_hidden);

      gtk_label_set_text (GTK_LABEL (priv->hidden_label), text);
      g_free (text);
    }
}

static gboolean
on_show_timer (gpointer data)
{
  CcStartupPanelPrivate *priv = CC_STARTUP_PANEL (data)->priv;
  GtkListBoxRow         *row = find_row (GTK_LIST_BOX (priv->list), priv->shown);
  gint                   y;

  priv->show_id = 0;
  if (row && gtk_widget_translate_coordinates (GTK_WIDGET (row), priv->list, 0, 0, NULL, &y))
    gtk_adjustment_clamp_page (gtk_list_box_get_adjustment (GTK_LIST_BOX (priv->list)),
                               y, y + gtk_widget_get_allocated_height (GTK_WIDGET (row)));
  return G_SOURCE_REMOVE;
}

/* a new row gets its place a moment later */
static void
show_entry (CcStartupPanel *self,
            const gchar    *file)
{
  CcStartupPanelPrivate *priv = self->priv;

  if (!is_open (self))
    return;

  g_free (priv->shown);
  priv->shown = g_strdup (file);
  if (!priv->show_id)
    priv->show_id = g_timeout_add (100, on_show_timer, self);
}

static gboolean
on_reload_timer (gpointer data)
{
  CcStartupPanel *self = data;

  self->priv->reload_id = 0;
  reload (self);
  return G_SOURCE_REMOVE;
}

/* also after our own writes: there may be one of another program among them */
static void
on_directory_changed (GFileMonitor      *monitor,
                      GFile             *file,
                      GFile             *other,
                      GFileMonitorEvent  event,
                      CcStartupPanel    *self)
{
  if (!self->priv->reload_id)
    self->priv->reload_id = g_timeout_add (300, on_reload_timer, self);
}

static gboolean
ask (CcStartupPanel *self,
     const gchar    *question,
     const gchar    *text,
     const gchar    *button)
{
  GtkWidget *dialog = gtk_message_dialog_new (get_window (self), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
                                              GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "%s", question);

  if (text)
    gtk_message_dialog_format_secondary_text (GTK_MESSAGE_DIALOG (dialog), "%s", text);
  gtk_dialog_add_buttons (GTK_DIALOG (dialog), _("_Cancel"), GTK_RESPONSE_CANCEL,
                          button, GTK_RESPONSE_ACCEPT, NULL);
  gtk_dialog_set_default_response (GTK_DIALOG (dialog), GTK_RESPONSE_CANCEL);

  return run_and_destroy (self, dialog, TRUE) == GTK_RESPONSE_ACCEPT && is_open (self);
}

static void
on_remove (GtkToolButton  *button,
           CcStartupPanel *self)
{
  StartupEntry *entry = get_entry (gtk_list_box_get_selected_row (GTK_LIST_BOX (self->priv->list)));
  GError       *error = NULL;
  gchar        *file;

  if (!can_remove (entry))
    return;

  /* the list may be loaded anew while a question is open */
  file = g_strdup (entry->file);
  g_object_ref (self);
  if (entry->kind == STARTUP_PERSON && entry->system_on)
    {
      gchar   *question = g_strdup_printf (_("Remove \"%s\"?"), entry->name);
      gboolean yes = ask (self, question,
                          _("The system has an entry of the same name. It will start again at the next login."),
                          _("_Remove"));

      g_free (question);
      if (!yes)
        goto out;
    }

  if (!startup_entry_remove (self->priv->dirs, file, FALSE, &error))
    {
      if (!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)
          && ask (self, _("The entry can't be moved to the trash. Delete it for good?"),
                  error->message, _("_Delete")))
        {
          g_clear_error (&error);
          startup_entry_remove (self->priv->dirs, file, TRUE, &error);
          if (error)
            {
              show_error (self, get_window (self), _("This could not be removed."), error);
              error = NULL;
            }
        }
      g_clear_error (&error);
    }
  reload (self);

out:
  g_free (file);
  g_object_unref (self);
}

/* ---- "+" and the fields of an entry ---- */

typedef struct
{
  CcStartupPanel *self;
  gchar          *file;     /* the entry that is edited, or NULL */
  gchar          *old_name;
  gchar          *command;  /* its command as it was */
  GtkWidget      *dialog;
  GtkWidget      *stack;
  GtkWidget      *search;
  GtkWidget      *programs;
  GtkWidget      *name;
  GtkWidget      *line;
  GtkWidget      *hint;
} AddDialog;

static gboolean
is_command_page (AddDialog *add)
{
  return !add->stack || g_strcmp0 (gtk_stack_get_visible_child_name (GTK_STACK (add->stack)), "command") == 0;
}

static void
update_dialog (AddDialog *add)
{
  const gchar *command;
  gchar       *name;
  gboolean     ready;

  /* a list loses its selection while it goes */
  if (gtk_widget_in_destruction (add->dialog))
    return;

  command = gtk_entry_get_text (GTK_ENTRY (add->line));
  name = g_strstrip (g_strdup (gtk_entry_get_text (GTK_ENTRY (add->name))));

  if (is_command_page (add))
    {
      GError  *error = NULL;
      gboolean shell = FALSE;
      gchar   *exec;

      if (g_strcmp0 (command, add->command) == 0)
        exec = g_strdup (command);
      else
        exec = startup_command_to_exec (command, FALSE, &shell, &error);

      ready = exec && *name;
      gtk_label_set_text (GTK_LABEL (add->hint),
                          !*command ? "" : error ? error->message :
                          shell ? _("This is a shell command. It will be run with sh.") : "");
      atk_object_set_description (gtk_widget_get_accessible (add->line),
                                  gtk_label_get_text (GTK_LABEL (add->hint)));
      g_clear_error (&error);
      g_free (exec);
    }
  else
    ready = gtk_list_box_get_selected_row (GTK_LIST_BOX (add->programs)) != NULL;

  gtk_dialog_set_response_sensitive (GTK_DIALOG (add->dialog), GTK_RESPONSE_ACCEPT, ready);
  g_free (name);
}

static gboolean
filter_program (GtkListBoxRow *row,
                gpointer       data)
{
  AddDialog *add = data;
  gchar     *text = g_strstrip (g_utf8_casefold (gtk_entry_get_text (GTK_ENTRY (add->search)), -1));
  gboolean   result = strstr (g_object_get_data (G_OBJECT (row), "words"), text) != NULL;

  g_free (text);
  return result;
}

static void
on_search_changed (AddDialog *add)
{
  gtk_list_box_unselect_all (GTK_LIST_BOX (add->programs));
  gtk_list_box_invalidate_filter (GTK_LIST_BOX (add->programs));
}

static void
on_program_activated (AddDialog *add)
{
  gtk_dialog_response (GTK_DIALOG (add->dialog), GTK_RESPONSE_ACCEPT);
}

static gint
compare_programs (gconstpointer a,
                  gconstpointer b)
{
  return g_utf8_collate (g_app_info_get_display_name (G_APP_INFO ((gpointer) a)),
                         g_app_info_get_display_name (G_APP_INFO ((gpointer) b)));
}

/* a program under its own name is in the list already */
static gboolean
is_listed (CcStartupPanel *self,
           const gchar    *path)
{
  gchar   *file = g_path_get_basename (path ? path : "");
  gboolean result = FALSE;
  guint    i;

  for (i = 0; i < self->priv->entries->len && !result; i++)
    result = g_strcmp0 (((StartupEntry *) g_ptr_array_index (self->priv->entries, i))->file, file) == 0;
  g_free (file);
  return result;
}

static void
fill_programs (AddDialog *add)
{
  GList *programs = g_list_sort (g_app_info_get_all (), compare_programs);
  GList *l;

  for (l = programs; l; l = l->next)
    {
      GDesktopAppInfo *info = G_DESKTOP_APP_INFO (l->data);
      GAppInfo        *app = G_APP_INFO (l->data);
      GIcon           *icon = g_app_info_get_icon (app);
      gchar           *icon_name = icon ? g_icon_to_string (icon) : NULL;
      GtkWidget       *row;
      gchar           *words;

      if (g_app_info_should_show (app) && g_app_info_get_commandline (app)
          && !g_desktop_app_info_get_boolean (info, "Terminal")
          && !is_listed (add->self, g_desktop_app_info_get_filename (info)))
        {
          row = gtk_list_box_row_new ();
          gtk_container_add (GTK_CONTAINER (row), new_line (icon_name, g_app_info_get_display_name (app),
                                                            g_app_info_get_description (app)));
          words = g_strjoin (" ", g_app_info_get_display_name (app), g_app_info_get_name (app),
                             g_app_info_get_executable (app), NULL);
          g_object_set_data_full (G_OBJECT (row), "words", g_utf8_casefold (words, -1), g_free);
          g_object_set_data_full (G_OBJECT (row), "path",
                                  g_strdup (g_desktop_app_info_get_filename (info)), g_free);
          atk_object_set_name (gtk_widget_get_accessible (row), g_app_info_get_display_name (app));
          gtk_container_add (GTK_CONTAINER (add->programs), row);
          g_free (words);
        }
      g_free (icon_name);
    }
  g_list_free_full (programs, g_object_unref);
}

static GtkWidget *
new_field (GtkGrid     *grid,
           gint         row,
           const gchar *text)
{
  GtkWidget *label = gtk_label_new_with_mnemonic (text);
  GtkWidget *entry = gtk_entry_new ();

  gtk_widget_set_halign (label, GTK_ALIGN_END);
  gtk_label_set_mnemonic_widget (GTK_LABEL (label), entry);
  gtk_widget_set_hexpand (entry, TRUE);
  gtk_entry_set_activates_default (GTK_ENTRY (entry), TRUE);
  gtk_grid_attach (grid, label, 0, row, 1, 1);
  gtk_grid_attach (grid, entry, 1, row, 1, 1);
  return entry;
}

static void
run_dialog (CcStartupPanel *self,
            StartupEntry   *entry)
{
  AddDialog  add = { self, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL };
  GtkWidget *content, *grid, *box, *scrolled, *switcher;
  gchar     *name = NULL;
  gboolean   saved = FALSE;

  g_object_ref (self);
  add.dialog = gtk_dialog_new_with_buttons (entry ? _("Startup Entry") : _("Add a Startup Application"),
                                            get_window (self),
                                            GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
                                            _("_Cancel"), GTK_RESPONSE_CANCEL,
                                            entry ? _("_Save") : _("_Add"), GTK_RESPONSE_ACCEPT, NULL);
  gtk_dialog_set_default_response (GTK_DIALOG (add.dialog), GTK_RESPONSE_ACCEPT);
  gtk_window_set_default_size (GTK_WINDOW (add.dialog), 460, entry ? -1 : 440);
  content = gtk_dialog_get_content_area (GTK_DIALOG (add.dialog));
  g_object_set (content, "margin", 12, "spacing", 12, NULL);

  grid = gtk_grid_new ();
  g_object_set (grid, "row-spacing", 6, "column-spacing", 12, NULL);
  add.name = new_field (GTK_GRID (grid), 0, _("_Name:"));
  add.line = new_field (GTK_GRID (grid), 1, _("Co_mmand:"));
  add.hint = new_label (NULL, TRUE);
  gtk_label_set_line_wrap (GTK_LABEL (add.hint), TRUE);
  gtk_label_set_ellipsize (GTK_LABEL (add.hint), PANGO_ELLIPSIZE_NONE);
  gtk_label_set_max_width_chars (GTK_LABEL (add.hint), 40);
  gtk_grid_attach (GTK_GRID (grid), add.hint, 1, 2, 1, 1);

  if (entry)
    {
      add.file = g_strdup (entry->file);
      add.old_name = g_strdup (entry->name);
      add.command = g_strdup (entry->command ? entry->command : "");
      gtk_entry_set_text (GTK_ENTRY (add.name), entry->name);
      gtk_entry_set_text (GTK_ENTRY (add.line), add.command);
      gtk_box_pack_start (GTK_BOX (content), grid, TRUE, TRUE, 0);
    }
  else
    {
      add.stack = gtk_stack_new ();
      add.search = gtk_search_entry_new ();
      atk_object_set_name (gtk_widget_get_accessible (add.search), _("Search"));
      add.programs = gtk_list_box_new ();
      switcher = gtk_stack_switcher_new ();
      gtk_stack_switcher_set_stack (GTK_STACK_SWITCHER (switcher), GTK_STACK (add.stack));
      gtk_widget_set_halign (switcher, GTK_ALIGN_CENTER);
      gtk_box_pack_start (GTK_BOX (content), switcher, FALSE, FALSE, 0);
      gtk_box_pack_start (GTK_BOX (content), add.stack, TRUE, TRUE, 0);

      box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
      scrolled = gtk_scrolled_window_new (NULL, NULL);
      gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
      gtk_scrolled_window_set_shadow_type (GTK_SCROLLED_WINDOW (scrolled), GTK_SHADOW_IN);
      gtk_container_add (GTK_CONTAINER (scrolled), add.programs);
      gtk_box_pack_start (GTK_BOX (box), add.search, FALSE, FALSE, 0);
      gtk_box_pack_start (GTK_BOX (box), scrolled, TRUE, TRUE, 0);
      gtk_stack_add_titled (GTK_STACK (add.stack), box, "programs", _("Installed Programs"));
      gtk_stack_add_titled (GTK_STACK (add.stack), grid, "command", _("Other Command"));

      fill_programs (&add);
      gtk_list_box_set_activate_on_single_click (GTK_LIST_BOX (add.programs), FALSE);
      gtk_list_box_set_filter_func (GTK_LIST_BOX (add.programs), filter_program, &add, NULL);
      atk_object_set_name (gtk_widget_get_accessible (add.programs), _("Installed Programs"));
      g_signal_connect_swapped (add.search, "search-changed", G_CALLBACK (on_search_changed), &add);
      g_signal_connect_swapped (add.programs, "selected-rows-changed", G_CALLBACK (update_dialog), &add);
      g_signal_connect_swapped (add.programs, "row-activated", G_CALLBACK (on_program_activated), &add);
      g_signal_connect_swapped (add.stack, "notify::visible-child", G_CALLBACK (update_dialog), &add);
    }

  g_signal_connect_swapped (add.name, "changed", G_CALLBACK (update_dialog), &add);
  g_signal_connect_swapped (add.line, "changed", G_CALLBACK (update_dialog), &add);
  gtk_widget_show_all (content);
  if (add.search)
    gtk_widget_grab_focus (add.search);
  update_dialog (&add);

  g_object_ref (add.dialog);
  while (run_and_destroy (self, add.dialog, FALSE) == GTK_RESPONSE_ACCEPT && is_open (self))
    {
      const gchar *command = gtk_entry_get_text (GTK_ENTRY (add.line));
      GError      *error = NULL;

      g_free (name);
      name = g_strstrip (g_strdup (gtk_entry_get_text (GTK_ENTRY (add.name))));
      if (add.file)
        startup_entry_edit (self->priv->dirs, add.file,
                            g_strcmp0 (name, add.old_name) ? name : NULL,
                            g_strcmp0 (command, add.command) ? command : NULL, &error);
      else if (is_command_page (&add))
        add.file = startup_add_command (self->priv->dirs, name, command, &error);
      else
        {
          GtkListBoxRow *row = gtk_list_box_get_selected_row (GTK_LIST_BOX (add.programs));

          if (!row)
            continue;
          add.file = startup_add_program (self->priv->dirs, g_object_get_data (G_OBJECT (row), "path"), &error);
        }
      saved = !error;
      if (saved)
        break;
      show_error (self, GTK_WINDOW (add.dialog), _("This could not be saved."), error);
      if (!is_open (self))
        break;
    }

  gtk_widget_destroy (add.dialog);
  g_object_unref (add.dialog);
  reload (self);
  if (saved)
    show_entry (self, add.file);
  g_free (add.file);
  g_free (add.old_name);
  g_free (add.command);
  g_free (name);
  g_object_unref (self);
}

static void
on_add (GtkToolButton  *button,
        CcStartupPanel *self)
{
  run_dialog (self, NULL);
}

static void
on_edit (GtkToolButton  *button,
         CcStartupPanel *self)
{
  StartupEntry *entry = get_entry (gtk_list_box_get_selected_row (GTK_LIST_BOX (self->priv->list)));

  if (can_edit (entry))
    run_dialog (self, entry);
}

static void
on_row_activated (GtkListBox     *list,
                  GtkListBoxRow  *row,
                  CcStartupPanel *self)
{
  StartupEntry *entry = get_entry (row);

  if (can_edit (entry))
    run_dialog (self, entry);
}

static GtkWidget *
add_tool (GtkWidget      *toolbar,
          const gchar    *icon,
          const gchar    *name,
          GCallback       callback,
          CcStartupPanel *self)
{
  GtkToolItem *item = gtk_tool_button_new (NULL, name);

  gtk_tool_button_set_icon_name (GTK_TOOL_BUTTON (item), icon);
  gtk_widget_set_tooltip_text (GTK_WIDGET (item), name);
  atk_object_set_name (gtk_widget_get_accessible (gtk_bin_get_child (GTK_BIN (item))), name);
  gtk_toolbar_insert (GTK_TOOLBAR (toolbar), item, -1);
  g_signal_connect (item, "clicked", callback, self);
  return GTK_WIDGET (item);
}

static void
cc_startup_panel_dispose (GObject *object)
{
  CcStartupPanelPrivate *priv = CC_STARTUP_PANEL (object)->priv;

  priv->list = NULL;
  if (priv->reload_id)
    g_source_remove (priv->reload_id);
  priv->reload_id = 0;
  if (priv->show_id)
    g_source_remove (priv->show_id);
  priv->show_id = 0;
  if (priv->monitor)
    g_signal_handlers_disconnect_by_data (priv->monitor, object);
  g_clear_object (&priv->monitor);
  while (priv->dialogs)
    {
      GtkWidget *dialog = priv->dialogs->data;

      priv->dialogs = g_list_delete_link (priv->dialogs, priv->dialogs);
      gtk_widget_destroy (dialog);
    }

  G_OBJECT_CLASS (cc_startup_panel_parent_class)->dispose (object);
}

static void
cc_startup_panel_finalize (GObject *object)
{
  CcStartupPanelPrivate *priv = CC_STARTUP_PANEL (object)->priv;

  if (priv->entries)
    g_ptr_array_unref (priv->entries);
  g_hash_table_destroy (priv->seen);
  g_free (priv->shown);
  startup_dirs_free (priv->dirs);

  G_OBJECT_CLASS (cc_startup_panel_parent_class)->finalize (object);
}

static void
cc_startup_panel_class_init (CcStartupPanelClass *klass)
{
  g_type_class_add_private (klass, sizeof (CcStartupPanelPrivate));
  G_OBJECT_CLASS (klass)->dispose = cc_startup_panel_dispose;
  G_OBJECT_CLASS (klass)->finalize = cc_startup_panel_finalize;
}

static void
cc_startup_panel_init (CcStartupPanel *self)
{
  CcStartupPanelPrivate *priv = self->priv = STARTUP_PANEL_PRIVATE (self);
  GtkWidget             *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  GtkWidget             *scrolled = gtk_scrolled_window_new (NULL, NULL);
  GtkWidget             *toolbar = gtk_toolbar_new ();
  GtkWidget             *label;
  GtkWidget             *empty;
  GFile                 *directory;

  priv->dirs = startup_dirs_new ();
  priv->seen = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

  g_object_set (box, "margin", 20, NULL);

  priv->list = gtk_list_box_new ();
  gtk_list_box_set_activate_on_single_click (GTK_LIST_BOX (priv->list), FALSE);
  atk_object_set_name (gtk_widget_get_accessible (priv->list), _("Startup Applications"));
  empty = new_label (_("No startup applications"), TRUE);
  g_object_set (empty, "margin", 24, "visible", TRUE, NULL);
  gtk_list_box_set_placeholder (GTK_LIST_BOX (priv->list), empty);
  g_signal_connect (priv->list, "row-selected", G_CALLBACK (on_row_selected), self);
  g_signal_connect (priv->list, "row-activated", G_CALLBACK (on_row_activated), self);

  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_shadow_type (GTK_SCROLLED_WINDOW (scrolled), GTK_SHADOW_IN);
  gtk_scrolled_window_set_min_content_height (GTK_SCROLLED_WINDOW (scrolled), 314);
  gtk_container_add (GTK_CONTAINER (scrolled), priv->list);
  gtk_box_pack_start (GTK_BOX (box), scrolled, TRUE, TRUE, 0);

  gtk_toolbar_set_style (GTK_TOOLBAR (toolbar), GTK_TOOLBAR_ICONS);
  gtk_toolbar_set_icon_size (GTK_TOOLBAR (toolbar), GTK_ICON_SIZE_MENU);
  gtk_style_context_add_class (gtk_widget_get_style_context (toolbar), GTK_STYLE_CLASS_INLINE_TOOLBAR);
  gtk_style_context_set_junction_sides (gtk_widget_get_style_context (toolbar), GTK_JUNCTION_TOP);
  add_tool (toolbar, "list-add-symbolic", _("Add"), G_CALLBACK (on_add), self);
  priv->remove = add_tool (toolbar, "list-remove-symbolic", _("Remove"), G_CALLBACK (on_remove), self);
  priv->edit = add_tool (toolbar, "document-edit-symbolic", _("Edit"), G_CALLBACK (on_edit), self);
  gtk_box_pack_start (GTK_BOX (box), toolbar, FALSE, FALSE, 0);

  label = new_label (_("Changes take effect at the next login, in every desktop you use."), TRUE);
  gtk_widget_set_margin_top (label, 12);
  gtk_box_pack_start (GTK_BOX (box), label, FALSE, FALSE, 0);
  priv->hidden_label = new_label (NULL, TRUE);
  gtk_box_pack_start (GTK_BOX (box), priv->hidden_label, FALSE, FALSE, 0);

  gtk_widget_show_all (box);
  gtk_container_add (GTK_CONTAINER (self), box);

  /* works without the directory, too, and does not make it */
  directory = g_file_new_for_path (priv->dirs->person);
  priv->monitor = g_file_monitor_directory (directory, G_FILE_MONITOR_NONE, NULL, NULL);
  if (priv->monitor)
    g_signal_connect (priv->monitor, "changed", G_CALLBACK (on_directory_changed), self);
  g_object_unref (directory);

  reload (self);
}

void
cc_startup_panel_register (GIOModule *module)
{
  cc_startup_panel_register_type (G_TYPE_MODULE (module));
  g_io_extension_point_implement (CC_SHELL_PANEL_EXTENSION_POINT,
                                  CC_TYPE_STARTUP_PANEL,
                                  "startup", 0);
}
