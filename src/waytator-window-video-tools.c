#include "waytator-window-private.h"

#include <string.h>

#include "waytator-annotate.h"
#include "waytator-key-hint.h"
#include "waytator-stroke.h"
#include "waytator-tool-behaviour.h"
#include "waytator-video-editor.h"

//the image editor's tools and their options, lent to the video editor while a video is annotated. an image and a video
//keep a set of their own of which tool is picked and how each draws, and which of the two is in use goes along with the
//tools. everything is put back the way it was once the window shows an image again

//set on a button that takes the keyboard when it is clicked, for as long as it doesn't
#define WAYTATOR_FOCUS_ON_CLICK "waytator-focus-on-click"

static WaytatorVideoAnnotateStyle
waytator_window_get_tool_options(WaytatorWindow *self)
{
  return (WaytatorVideoAnnotateStyle) {
    .tool = self->active_tool,
    .size = self->tool_widths[self->active_tool],
    .color = self->tool_colors[self->active_tool],
    .fill_color = self->tool_fill_colors[self->active_tool],
    .blur_type = self->blur_type,
  };
}

void
waytator_window_get_options(WaytatorWindow             *self,
                            WaytatorVideoAnnotateStyle *options)
{
  if (self->tools_lent
      && waytator_video_editor_get_selected_style(WAYTATOR_VIDEO_EDITOR(self->video_editor), options))
    return;

  *options = waytator_window_get_tool_options(self);
}

//the next thing drawn on the video looks like this. nothing for an image, which goes by the window's own options
static void
waytator_window_update_video_style(WaytatorWindow *self)
{
  const WaytatorVideoAnnotateStyle style = waytator_window_get_tool_options(self);

  if (self->tools_lent)
    waytator_video_editor_set_style(WAYTATOR_VIDEO_EDITOR(self->video_editor), &style);
}

void
waytator_window_show_options(WaytatorWindow *self)
{
  WaytatorVideoAnnotateStyle options;

  waytator_window_get_options(self, &options);
  self->updating_ui = TRUE;
  waytator_window_palette_sync(self);
  gtk_color_dialog_button_set_rgba(self->fill_color_button, &options.fill_color);
  if (options.tool == WAYTATOR_TOOL_BLUR)
    gtk_drop_down_set_selected(self->blur_type_dropdown, options.blur_type);
  self->updating_ui = FALSE;

  waytator_window_update_size_controls(self);
  self->shown_options = options;
}

void
waytator_window_change_options(WaytatorWindow                   *self,
                               const WaytatorVideoAnnotateStyle *options,
                               WaytatorVideoAnnotateField        fields,
                               gboolean                          more_to_come)
{
  WaytatorVideoAnnotateStyle selected;
  const gboolean on_selection = self->tools_lent
    && waytator_video_editor_get_selected_style(WAYTATOR_VIDEO_EDITOR(self->video_editor), &selected);

  //what is selected was as a rule just drawn, and the next one is meant to look like it. with another tool in hand only
  //what is selected changes
  if (!on_selection || options->tool == self->active_tool) {
    if ((fields & WAYTATOR_VIDEO_ANNOTATE_FIELD_SIZE) != 0)
      self->tool_widths[options->tool] = options->size;
    if ((fields & WAYTATOR_VIDEO_ANNOTATE_FIELD_COLOR) != 0) {
      for (int tool = 0; tool < WAYTATOR_N_TOOLS; tool++) {
        if (tool == (int) options->tool
            || (waytator_tool_shares_color(options->tool, self->tools_lent)
                && waytator_tool_shares_color(tool, self->tools_lent)))
          self->tool_colors[tool] = options->color;
      }
    }
    //the shapes share their fill as the drawing tools share their color, and a text on a video has one of its own
    if ((fields & WAYTATOR_VIDEO_ANNOTATE_FIELD_FILL_COLOR) != 0) {
      for (int tool = 0; tool < WAYTATOR_N_TOOLS; tool++) {
        if (!self->tools_lent || (tool == WAYTATOR_TOOL_TEXT) == (options->tool == WAYTATOR_TOOL_TEXT))
          self->tool_fill_colors[tool] = options->fill_color;
      }
    }
    if ((fields & WAYTATOR_VIDEO_ANNOTATE_FIELD_BLUR_TYPE) != 0)
      self->blur_type = options->blur_type;
    waytator_window_update_video_style(self);
  }
  if (on_selection)
    waytator_video_editor_restyle(WAYTATOR_VIDEO_EDITOR(self->video_editor), options, fields, more_to_come);

  waytator_window_show_options(self);
  gtk_widget_queue_draw(GTK_WIDGET(self->drawing_area));
}

void
waytator_window_focus_picture(WaytatorWindow *self)
{
  gtk_widget_grab_focus(waytator_window_is_video(self) ? self->video_editor : GTK_WIDGET(self->drawing_area));
}

//in a video Space plays and the arrows move the playhead, so a click on a button leaves the keyboard with the video. the
//image editor's go back to taking it
static void
waytator_window_keep_focus_from(GtkWidget *widget,
                                gboolean   keep)
{
  if (keep && GTK_IS_BUTTON(widget) && gtk_widget_get_focus_on_click(widget)) {
    gtk_widget_set_focus_on_click(widget, FALSE);
    g_object_set_data(G_OBJECT(widget), WAYTATOR_FOCUS_ON_CLICK, GINT_TO_POINTER(TRUE));
  } else if (!keep && g_object_get_data(G_OBJECT(widget), WAYTATOR_FOCUS_ON_CLICK) != NULL) {
    gtk_widget_set_focus_on_click(widget, TRUE);
    g_object_set_data(G_OBJECT(widget), WAYTATOR_FOCUS_ON_CLICK, NULL);
  }

  for (GtkWidget *child = gtk_widget_get_first_child(widget); child != NULL; child = gtk_widget_get_next_sibling(child))
    waytator_window_keep_focus_from(child, keep);
}

static gboolean
waytator_window_list_closed_idle(gpointer user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  if (self->tools_lent && !self->disposed)
    waytator_window_focus_picture(self);
  return G_SOURCE_REMOVE;
}

//a list gives the keyboard back to its button, where Space opens it again instead of playing. not before it has
static void
waytator_window_list_closed(GtkPopover *popover,
                            gpointer    user_data)
{
  (void) popover;

  g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, waytator_window_list_closed_idle, g_object_ref(user_data), g_object_unref);
}

static void
waytator_window_watch_list(WaytatorWindow *self,
                           GtkWidget      *dropdown)
{
  for (GtkWidget *child = gtk_widget_get_first_child(dropdown); child != NULL; child = gtk_widget_get_next_sibling(child)) {
    if (GTK_IS_POPOVER(child))
      g_signal_connect(child, "closed", G_CALLBACK(waytator_window_list_closed), self);
  }
}

//only videos have it, so it is made for the first one that is annotated
static void
waytator_window_make_keys_button(WaytatorWindow *self)
{
  GtkWidget *button = gtk_toggle_button_new();
  GtkWidget *icon = gtk_image_new_from_icon_name(waytator_annotate_get_icon_name(WAYTATOR_TOOL_KEYS));

  gtk_button_set_child(GTK_BUTTON(button),
                       waytator_key_hint_wrap(icon, &self->tool_shortcut_hints[WAYTATOR_TOOL_KEYS]));
  gtk_widget_add_css_class(button, "flat");
  gtk_widget_add_css_class(button, "image-button");
  gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(button), self->brush_tool_button);
  gtk_box_insert_child_after(GTK_BOX(self->tool_group), button, GTK_WIDGET(self->blur_tool_button));
  self->keys_tool_button = GTK_TOGGLE_BUTTON(button);
  waytator_window_connect_tool_toggle(self, self->keys_tool_button);
}

static void
waytator_window_show_tools_for(WaytatorWindow *self,
                               gboolean        video)
{
  const WaytatorToolPlaces place = video ? WAYTATOR_TOOL_PLACE_VIDEOS : WAYTATOR_TOOL_PLACE_IMAGES;

  for (int tool = 0; tool < WAYTATOR_N_TOOLS; tool++) {
    GtkToggleButton *button = waytator_window_tool_button(self, tool);

    if (button != NULL)
      gtk_widget_set_visible(GTK_WIDGET(button),
                             (waytator_tool_get_places(tool) & place) != 0);
  }
}

//how a video's tools start out: like an image's, with bigger words
static void
waytator_window_first_video_tools(WaytatorWindow   *self,
                                  WaytatorLastTool *tools)
{
  tools->tool = WAYTATOR_TOOL_BRUSH;
  tools->blur_type = 0;
  for (int tool = 0; tool < WAYTATOR_N_TOOLS; tool++)
    tools->widths[tool] = waytator_tool_width(tool);
  tools->widths[WAYTATOR_TOOL_TEXT] = WAYTATOR_ANNOTATE_VIDEO_WORDS_SIZE;
  tools->widths[WAYTATOR_TOOL_KEYS] = WAYTATOR_ANNOTATE_VIDEO_WORDS_SIZE;
  waytator_window_default_tool_colors(self, TRUE, tools->colors, tools->fill_colors);
  if (self->remember_last_tool)
    waytator_last_tool_load(tools, WAYTATOR_LAST_VIDEO_TOOL_GROUP);
  if ((waytator_tool_get_places(tools->tool) & WAYTATOR_TOOL_PLACE_VIDEOS) == 0)
    tools->tool = WAYTATOR_TOOL_BRUSH;
}

//an image's set for a video's or the other way round. nothing is done to what is open, though another tool is picked
static void
waytator_window_swap_tools(WaytatorWindow *self)
{
  WaytatorLastTool now = { .tool = self->active_tool, .blur_type = self->blur_type };
  GtkToggleButton *button = waytator_window_tool_button(self, self->other_tools.tool);

  memcpy(now.widths, self->tool_widths, sizeof now.widths);
  memcpy(now.colors, self->tool_colors, sizeof now.colors);
  memcpy(now.fill_colors, self->tool_fill_colors, sizeof now.fill_colors);
  memcpy(self->tool_widths, self->other_tools.widths, sizeof now.widths);
  memcpy(self->tool_colors, self->other_tools.colors, sizeof now.colors);
  memcpy(self->tool_fill_colors, self->other_tools.fill_colors, sizeof now.fill_colors);
  self->blur_type = self->other_tools.blur_type;
  self->active_tool = self->other_tools.tool;
  self->other_tools = now;

  self->swapping_tools = TRUE;
  gtk_toggle_button_set_active(button, TRUE);
  self->swapping_tools = FALSE;
}

void
waytator_window_update_video_input(WaytatorWindow *self)
{
  waytator_video_editor_set_input(WAYTATOR_VIDEO_EDITOR(self->video_editor),
                                  self->angle_snap_modifiers,
                                  self->disposed ? NULL : &self->palm_rejection);
}

static void
waytator_window_lend_tools(WaytatorWindow *self)
{
  if (self->keys_tool_button == NULL) {
    waytator_window_make_keys_button(self);
    waytator_window_watch_list(self, GTK_WIDGET(self->blur_type_dropdown));
    waytator_window_first_video_tools(self, &self->other_tools);
  }

  self->tools_lent = TRUE;
  waytator_window_swap_tools(self);
  waytator_window_share_tool_colors(self);
  waytator_window_show_tools_for(self, TRUE);

  g_object_ref(self->tool_group);
  g_object_ref(self->options_row);
  gtk_box_remove(GTK_BOX(self->dock_box), self->tool_group);
  gtk_box_remove(GTK_BOX(self->dock_box), self->options_row);
  //the strip they go in is a pill itself
  gtk_widget_remove_css_class(self->tool_group, "overlay-pill");
  gtk_widget_remove_css_class(self->tool_group, "tight");
  waytator_window_keep_focus_from(self->tool_group, TRUE);
  waytator_window_keep_focus_from(self->options_row, TRUE);
  gtk_widget_set_sensitive(self->tool_group, TRUE);
  gtk_widget_set_sensitive(self->settings_group, TRUE);
  waytator_video_editor_lend_tools(WAYTATOR_VIDEO_EDITOR(self->video_editor), self->tool_group, self->options_row);
  g_object_unref(self->tool_group);
  g_object_unref(self->options_row);

  waytator_window_update_video_input(self);
  waytator_window_update_tool_shortcut_hints(self);
}

void
waytator_window_take_back_tools(WaytatorWindow *self)
{
  if (!self->tools_lent)
    return;

  g_object_ref(self->tool_group);
  g_object_ref(self->options_row);
  waytator_video_editor_lend_tools(WAYTATOR_VIDEO_EDITOR(self->video_editor), NULL, NULL);
  gtk_widget_add_css_class(self->tool_group, "overlay-pill");
  waytator_window_keep_focus_from(self->tool_group, FALSE);
  waytator_window_keep_focus_from(self->options_row, FALSE);
  gtk_box_append(GTK_BOX(self->dock_box), self->options_row);
  gtk_box_append(GTK_BOX(self->dock_box), self->tool_group);
  g_object_unref(self->tool_group);
  g_object_unref(self->options_row);

  self->tools_lent = FALSE;
  waytator_window_show_tools_for(self, FALSE);
  waytator_window_swap_tools(self);
  waytator_window_show_options(self);
  waytator_window_update_tool_shortcut_hints(self);
}

void
waytator_window_pick_video_tool(WaytatorWindow *self,
                                WaytatorTool    tool)
{
  WaytatorVideoEditor *editor = WAYTATOR_VIDEO_EDITOR(self->video_editor);

  if ((waytator_tool_get_places(tool) & WAYTATOR_TOOL_PLACE_VIDEOS) == 0)
    return;

  waytator_video_editor_set_annotating(editor, TRUE);
  if (waytator_video_editor_get_annotating(editor))
    waytator_window_select_tool(self, tool);
}

//another tool, or another look for the one in hand
void
waytator_window_tool_changed(WaytatorWindow *self)
{
  waytator_window_update_video_style(self);
  waytator_window_show_options(self);
}

static void
waytator_window_annotating_changed(GObject    *object,
                                   GParamSpec *pspec,
                                   gpointer    user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);

  (void) pspec;

  if (!waytator_video_editor_get_annotating(WAYTATOR_VIDEO_EDITOR(object)) || self->disposed)
    return;

  if (!self->tools_lent)
    waytator_window_lend_tools(self);
  waytator_window_tool_changed(self);
  waytator_window_update_tool_ui(self);
}

static void
waytator_window_video_options_changed(WaytatorVideoEditor *editor,
                                      gpointer             user_data)
{
  WaytatorWindow *self = WAYTATOR_WINDOW(user_data);
  WaytatorVideoAnnotateStyle options;
  gboolean other_tool;

  (void) editor;

  if (!self->tools_lent)
    return;

  //a drag of a chip comes by here for every step of it
  waytator_window_get_options(self, &options);
  other_tool = options.tool != self->shown_options.tool;
  if (!other_tool
      && options.size == self->shown_options.size
      && options.blur_type == self->shown_options.blur_type
      && gdk_rgba_equal(&options.color, &self->shown_options.color)
      && gdk_rgba_equal(&options.fill_color, &self->shown_options.fill_color))
    return;

  waytator_window_show_options(self);
  //which of the controls there are goes by the tool
  if (other_tool)
    waytator_window_update_tool_ui(self);
}

static void
waytator_window_video_pick_tool(WaytatorVideoEditor *editor,
                                int                  tool,
                                gpointer             user_data)
{
  (void) editor;

  waytator_window_pick_video_tool(WAYTATOR_WINDOW(user_data), tool);
}

void
waytator_window_setup_video_tools(WaytatorWindow *self)
{
  g_signal_connect(self->video_editor, "notify::annotating", G_CALLBACK(waytator_window_annotating_changed), self);
  g_signal_connect(self->video_editor, "options-changed", G_CALLBACK(waytator_window_video_options_changed), self);
  g_signal_connect(self->video_editor, "pick-tool", G_CALLBACK(waytator_window_video_pick_tool), self);
}
