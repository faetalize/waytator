#include "waytator-video-editor.h"

#include <errno.h>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <math.h>
#include <unistd.h>

#include <gio/gunixoutputstream.h>

#include "waytator-annotate.h"
#include "waytator-key-hint.h"
#include "waytator-keys.h"
#include "waytator-recorded-objects.h"
#include "waytator-video-audio.h"
#include "waytator-video-cache.h"
#include "waytator-video-copy.h"
#include "waytator-video-export.h"
#include "waytator-video-player.h"
#include "waytator-video-proxy.h"
#include "waytator-video-reach.h"
#include "waytator-settings.h"
#include "waytator-video-source.h"
#include "waytator-video-thumbnails.h"
#include "waytator-video-timeline.h"
#include "waytator-video-view.h"
#include "waytator-video-writer.h"

//how tall timeline thumbnails are made, enough for the rail on a screen at twice the scale
#define WAYTATOR_VIDEO_THUMBNAIL_HEIGHT 96
//the shorter side of the optimized copy, plenty to scrub by
#define WAYTATOR_VIDEO_PROXY_SIZE 540
#define WAYTATOR_VIDEO_MAX_SHUTTLE 8.0

//what the speed slider stops at, so dragging it lands on speeds people pick
static const double waytator_video_speed_steps[] = {
  0.25, 0.3, 0.4, 0.5, 0.6, 0.7, 0.75, 0.8, 0.9, 1.0, 1.1, 1.25, 1.5, 1.75, 2.0, 2.5, 3.0, 3.5, 4.0, 5.0, 6.0, 8.0,
  10.0, 12.0, 16.0,
};

//what is left free under the picture while annotating: the options are 42 high, with this above and below them
#define WAYTATOR_VIDEO_OPTIONS_MARGIN 8
#define WAYTATOR_VIDEO_OPTIONS_ROOM (42 + 2 * WAYTATOR_VIDEO_OPTIONS_MARGIN)
//lower than this a picture is hard to draw on, and the options don't get that room
#define WAYTATOR_VIDEO_LOW_PICTURE 120
//the options at their widest, for whether they fit beside the picture. the same for every tool, or they would jump from
//one place to another when another is picked
#define WAYTATOR_VIDEO_OPTIONS_WIDTH 372
//an editor lower than this keeps what it can for the picture: playback stays in the strip, what is selected is told on
//the picture rather than in a footer, and the timeline is as low as it goes
#define WAYTATOR_VIDEO_SHORT_HEIGHT 640
//a size changed with the keys, the wheel or + and - is one step to undo until this long without another change, in
//milliseconds
#define WAYTATOR_VIDEO_RESTYLE_PAUSE 600

//a tool in the strip, and what it closes up to in a narrow window
#define WAYTATOR_VIDEO_TOOL_WIDTH 32
#define WAYTATOR_VIDEO_TOOL_WIDTH_TIGHT 28
//how much smaller the time gets in a narrow window
#define WAYTATOR_VIDEO_SMALL_TIME 0.88
#define WAYTATOR_VIDEO_CONTROLS_GAP 10
//the panel's margins either side, which the controls fit inside
#define WAYTATOR_VIDEO_PANEL_MARGINS 32
//between the edge of the timeline's backdrop and what is in it
#define WAYTATOR_VIDEO_PANEL_PADDING 6
//between the strip and the timeline under it
#define WAYTATOR_VIDEO_STRIP_GAP 2

//the timeline under a strip of the tools on the left and its zoom on the right, with playback in the middle
//of the strip while it fits there, or else on a row of its own above, in the middle, and over a footer. the editor decides which,
//so this never holds the window wider than it is
#define WAYTATOR_TYPE_VIDEO_PANEL (waytator_video_panel_get_type())
G_DECLARE_FINAL_TYPE(WaytatorVideoPanel, waytator_video_panel, WAYTATOR, VIDEO_PANEL, GtkWidget)

struct _WaytatorVideoPanel {
  GtkWidget parent_instance;

  //playback has a row of its own above the strip
  gboolean apart;
  //the room kept for the tools, those showing or the wider ones that can take their place
  int tools_room;
  //the most height it asks for, though never less than it needs. below 0 for as much as the timeline likes
  int most_height;
};

G_DEFINE_FINAL_TYPE(WaytatorVideoPanel, waytator_video_panel, GTK_TYPE_WIDGET)

typedef struct {
  GtkWidget *backdrop;
  GtkWidget *transport;
  GtkWidget *tools;
  GtkWidget *zoom;
  GtkWidget *timeline;
  GtkWidget *footer;
} WaytatorVideoPanelChildren;

//in the order the template adds them
static gboolean
waytator_video_panel_children(GtkWidget                  *widget,
                              WaytatorVideoPanelChildren *children)
{
  GtkWidget **slots[] = {
    &children->backdrop, &children->transport, &children->tools, &children->zoom, &children->timeline,
    &children->footer,
  };
  GtkWidget *child = gtk_widget_get_first_child(widget);

  for (guint i = 0; i < G_N_ELEMENTS(slots); i++) {
    *slots[i] = child;
    if (child == NULL)
      return FALSE;
    child = gtk_widget_get_next_sibling(child);
  }

  return TRUE;
}

static void
waytator_video_controls_width(GtkWidget *widget,
                              int       *minimum,
                              int       *natural)
{
  gtk_widget_measure(widget, GTK_ORIENTATION_HORIZONTAL, -1, minimum, natural, NULL, NULL);
}

static int
waytator_video_controls_height(GtkWidget *widget)
{
  int height = 0;

  if (gtk_widget_get_visible(widget))
    gtk_widget_measure(widget, GTK_ORIENTATION_VERTICAL, -1, NULL, &height, NULL, NULL);
  return height;
}

static int
waytator_video_panel_strip_height(WaytatorVideoPanel               *self,
                                  const WaytatorVideoPanelChildren *children)
{
  const int height = MAX(waytator_video_controls_height(children->tools),
                         waytator_video_controls_height(children->zoom));

  return self->apart ? height : MAX(height, waytator_video_controls_height(children->transport));
}

static void
waytator_video_panel_measure(GtkWidget      *widget,
                             GtkOrientation  orientation,
                             int             for_size,
                             int            *minimum,
                             int            *natural,
                             int            *minimum_baseline,
                             int            *natural_baseline)
{
  WaytatorVideoPanel *self = WAYTATOR_VIDEO_PANEL(widget);
  WaytatorVideoPanelChildren children;

  (void) for_size;
  (void) minimum_baseline;
  (void) natural_baseline;

  *minimum = *natural = 0;
  if (!waytator_video_panel_children(widget, &children))
    return;

  if (orientation == GTK_ORIENTATION_HORIZONTAL) {
    int transport;
    int tools;
    int zoom;

    //no minimum of its own: the editor folds it to fit before anything has to give
    waytator_video_controls_width(children.transport, NULL, &transport);
    waytator_video_controls_width(children.tools, NULL, &tools);
    waytator_video_controls_width(children.zoom, NULL, &zoom);
    *natural = tools + transport + zoom + 2 * WAYTATOR_VIDEO_CONTROLS_GAP + 2 * WAYTATOR_VIDEO_PANEL_PADDING;
    return;
  }

  {
    const int above = self->apart
                    ? waytator_video_controls_height(children.transport) + WAYTATOR_VIDEO_CONTROLS_GAP - 2
                    : 0;
    const int frame = 2 * WAYTATOR_VIDEO_PANEL_PADDING
                    + waytator_video_panel_strip_height(self, &children)
                    + WAYTATOR_VIDEO_STRIP_GAP
                    + waytator_video_controls_height(children.footer);
    int timeline_minimum;
    int timeline_natural;

    gtk_widget_measure(children.timeline, GTK_ORIENTATION_VERTICAL, -1, &timeline_minimum, &timeline_natural, NULL, NULL);
    *minimum = above + frame + timeline_minimum;
    *natural = above + frame + timeline_natural;
    if (self->most_height >= 0)
      *natural = CLAMP(self->most_height, *minimum, *natural);
  }
}

//a child gets at least its own minimum, a squeeze only lasts until the editor folds the controls
static void
waytator_video_controls_place(GtkWidget *child,
                              int        x,
                              int        y,
                              int        width,
                              int        height)
{
  int minimum;

  if (!gtk_widget_get_visible(child))
    return;

  waytator_video_controls_width(child, &minimum, NULL);
  gtk_widget_size_allocate(child, &(GtkAllocation) { x, y, MAX(width, minimum), height }, -1);
}

static void
waytator_video_panel_size_allocate(GtkWidget *widget,
                                   int        width,
                                   int        height,
                                   int        baseline)
{
  WaytatorVideoPanel *self = WAYTATOR_VIDEO_PANEL(widget);
  const int padding = WAYTATOR_VIDEO_PANEL_PADDING;
  WaytatorVideoPanelChildren children;
  int transport;
  int tools;
  int zoom;
  int strip;
  int footer;
  int top = 0;

  (void) baseline;

  if (!waytator_video_panel_children(widget, &children))
    return;

  waytator_video_controls_width(children.transport, NULL, &transport);
  waytator_video_controls_width(children.tools, NULL, &tools);
  waytator_video_controls_width(children.zoom, NULL, &zoom);
  transport = MIN(transport, width);
  if (!gtk_widget_get_visible(children.zoom))
    zoom = 0;

  if (self->apart) {
    const int transport_height = waytator_video_controls_height(children.transport);

    waytator_video_controls_place(children.transport, (width - transport) / 2, 0, transport, transport_height);
    top = transport_height + WAYTATOR_VIDEO_CONTROLS_GAP - 2;
  }

  strip = waytator_video_panel_strip_height(self, &children);
  gtk_widget_size_allocate(children.backdrop, &(GtkAllocation) { 0, top, width, height - top }, -1);
  top += padding;
  waytator_video_controls_place(children.tools, padding, top, MIN(tools, width - 2 * padding), strip);
  waytator_video_controls_place(children.zoom, width - padding - zoom, top, zoom, strip);
  if (!self->apart) {
    //in the middle of the strip, or as near it as the tools and the zoom either side let it be
    const int room = MAX(tools, self->tools_room);
    const int x = CLAMP((width - transport) / 2,
                        padding + room + WAYTATOR_VIDEO_CONTROLS_GAP,
                        MAX(width - padding - zoom - WAYTATOR_VIDEO_CONTROLS_GAP - transport,
                            padding + room + WAYTATOR_VIDEO_CONTROLS_GAP));

    waytator_video_controls_place(children.transport, x, top, transport, strip);
  }
  top += strip + WAYTATOR_VIDEO_STRIP_GAP;
  footer = waytator_video_controls_height(children.footer);
  gtk_widget_size_allocate(children.timeline,
                           &(GtkAllocation) { padding, top, MAX(width - 2 * padding, 0), MAX(height - top - padding - footer, 0) },
                           -1);
  if (gtk_widget_get_visible(children.footer))
    gtk_widget_size_allocate(children.footer,
                             &(GtkAllocation) { padding, height - padding - footer, MAX(width - 2 * padding, 0), footer },
                             -1);
}

//playback alone on its row is a floating group of its own, in the strip it is part of the timeline's
static void
waytator_video_panel_set_apart(WaytatorVideoPanel *self,
                               GtkWidget          *transport,
                               gboolean            apart,
                               int                 tools_room)
{
  if (self->tools_room != tools_room) {
    self->tools_room = tools_room;
    gtk_widget_queue_allocate(GTK_WIDGET(self));
  }
  if (self->apart == apart)
    return;

  self->apart = apart;
  if (apart)
    gtk_widget_add_css_class(transport, "overlay-pill");
  else
    gtk_widget_remove_css_class(transport, "overlay-pill");
  //the group too, or it is measured without its new edge until the next frame
  gtk_widget_queue_resize(transport);
}

static void
waytator_video_panel_set_most_height(WaytatorVideoPanel *self,
                                     int                 height)
{
  if (self->most_height == height)
    return;

  self->most_height = height;
  gtk_widget_queue_resize(GTK_WIDGET(self));
}

static void
waytator_video_panel_dispose(GObject *object)
{
  GtkWidget *child;

  while ((child = gtk_widget_get_first_child(GTK_WIDGET(object))) != NULL)
    gtk_widget_unparent(child);

  G_OBJECT_CLASS(waytator_video_panel_parent_class)->dispose(object);
}

static void
waytator_video_panel_class_init(WaytatorVideoPanelClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS(klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);

  object_class->dispose = waytator_video_panel_dispose;
  widget_class->measure = waytator_video_panel_measure;
  widget_class->size_allocate = waytator_video_panel_size_allocate;
}

static void
waytator_video_panel_init(WaytatorVideoPanel *self)
{
  self->most_height = -1;
  gtk_widget_set_overflow(GTK_WIDGET(self), GTK_OVERFLOW_HIDDEN);
}

struct _WaytatorVideoEditor {
  GtkWidget parent_instance;

  GtkWidget *root;
  GtkWidget *picture_overlay;
  WaytatorVideoView *view;
  GtkWidget *loading_box;
  GtkLabel *loading_label;
  GtkWidget *crop_status;
  GtkLabel *transform_size_label;
  GtkWidget *export_bar;
  GtkLabel *optimize_label;
  GtkLabel *export_label;
  GtkProgressBar *export_progress;
  WaytatorVideoPanel *panel;
  GtkWidget *transport_group;
  GtkWidget *start_button;
  GtkWidget *end_button;
  GtkButton *play_button;
  GtkLabel *time_label;
  GtkLabel *rate_label;
  GtkWidget *tools_group;
  GtkToggleButton *annotate_button;
  GtkWidget *annotate_separator;
  GtkWidget *footage_tools;
  GtkWidget *tools_separator;
  GtkWidget *footer;
  GtkLabel *scope_label;
  GtkLabel *scope_pill;
  GtkButton *delete_button;
  GtkWidget *speed_button;
  GtkPopover *speed_popover;
  GtkLabel *speed_heading;
  GtkLabel *speed_value;
  GtkRange *speed_scale;
  GtkSwitch *pitch_follows_switch;
  GtkToggleButton *flip_horizontal_button;
  GtkToggleButton *flip_vertical_button;
  GtkMenuButton *sound_button;
  GtkPopover *sound_popover;
  GtkLabel *sound_heading;
  GtkRange *volume_scale;
  GtkLabel *volume_value;
  GtkRange *pitch_scale;
  GtkLabel *pitch_value;
  GtkSwitch *mute_switch;
  GtkToggleButton *transform_button;
  GtkWidget *rotate_button;
  GtkButton *split_button;
  //what these show, with the key in the corner over it
  GtkImage *sound_icon;
  GtkImage *split_icon;
  GtkWidget *split_hint;
  //the split button joins the two pieces that are selected, and so does S
  gboolean joins;
  GtkWidget *zoom_group;
  GtkWidget *zoom_buttons;
  GtkWidget *zoom_menu_button;
  WaytatorVideoTimeline *timeline;

  GFile *file;
  char *display_name;
  //where a piped video was put, deleted again with the editor, and held open so a sweep leaves it alone
  char *spool_path;
  int spool_fd;
  gboolean opening;
  //counts opens, so one that finishes after another started can tell it is no longer wanted
  guint open_serial;
  GCancellable *open_cancellable;
  WaytatorVideoSource *source;
  WaytatorVideoEdit *edit;
  WaytatorVideoPlayer *player;
  WaytatorVideoThumbnails *thumbnails;
  WaytatorVideoWaveform *waveform;
  WaytatorVideoProxy *proxy;
  gboolean cropping;

  //the tools to annotate with are in the strip. the rest of these are made the first time that happens, so a video that
  //is only cut costs nothing of them
  gboolean annotating;
  WaytatorVideoAnnotate *annotate;
  WaytatorVideoWriter *writer;
  //beside the selected objects
  GtkWidget *selection_actions;
  GtkWidget *selection_edit_button;
  //the window's, lent to this
  GtkWidget *tools;
  GtkWidget *options;
  //holds the options over the bottom of the picture
  GtkWidget *options_slot;
  //a finger or a button is down on the options, and what is changed until it comes up undoes as one
  gboolean options_held;
  //what is down is on a button, or on one that takes a size a step up or down
  gboolean options_button;
  gboolean options_step;
  guint restyle_id;
  //the pointer is a hand, over something a click would take up
  gboolean over_object;
  //what is under a click on the way to doing that, 0 for nothing
  guint pressed_object;
  //what the last click did that to, when and where on the window. the picture moves up for the options after it, so a
  //second one there is for this and not for what the pointer is on by then
  guint clicked_object;
  guint32 clicked_time;
  double clicked_x;
  double clicked_y;
  //that second click is on its way
  gboolean clicked_again;
  //where and when a button or finger was last let go of, for a click that the rail tells of
  double released_x;
  double released_y;
  guint32 released_time;
  //set while the rail is told what is selected on the video, so it isn't taken for a choice made on the rail
  gboolean telling_rail;
  //chips that brought no tools with them yet, since they are being dragged
  gboolean rail_waits;

  GCancellable *export_cancellable;
  //what Copy last made of the open video
  WaytatorVideoCopy *copy;
  //keeps the sweep off the open video when it is itself a copy, -1 otherwise
  int copy_hold;
  //set while the controls are brought up to date, so their signals don't edit anything
  gboolean updating;
  //the slider being dragged, its changes undo as one until another control is used or its popover closes
  GtkWidget *adjusting;
  int fold_width;
  int fold_height;
  //see WAYTATOR_VIDEO_SHORT_HEIGHT
  gboolean is_short;
  //how much of the bottom of the view the options are in the way of, also when none is kept free for them
  int options_room;
  guint fold_id;
};

G_DEFINE_FINAL_TYPE(WaytatorVideoEditor, waytator_video_editor, GTK_TYPE_WIDGET)

enum {
  PROP_0,
  PROP_CROPPING,
  PROP_ANNOTATING,
  N_PROPS,
};

enum {
  SIGNAL_CHANGED,
  SIGNAL_OPTIONS_CHANGED,
  SIGNAL_PICK_TOOL,
  N_SIGNALS,
};

static GParamSpec *waytator_video_editor_props[N_PROPS];
static guint waytator_video_editor_signals[N_SIGNALS];

static char *
waytator_video_format_time(gint64 time,
                           gint64 duration)
{
  const gint64 hundredths = MAX(time, 0) / 10000;
  const int centiseconds = hundredths % 100;
  const gint64 seconds = hundredths / 100;

  if (duration >= 3600 * WAYTATOR_VIDEO_SECOND)
    return g_strdup_printf("%d:%02d:%02d.%02d",
                           (int) (seconds / 3600),
                           (int) (seconds / 60 % 60),
                           (int) (seconds % 60),
                           centiseconds);

  return g_strdup_printf("%d:%02d.%02d", (int) (seconds / 60), (int) (seconds % 60), centiseconds);
}

//a speed or a rate as people say it, 2× or 0.5×
static char *
waytator_video_format_factor(double factor)
{
  char text[G_ASCII_DTOSTR_BUF_SIZE];

  g_ascii_formatd(text, sizeof text, "%.2f", fabs(factor));
  //trailing zeros say nothing
  while (strchr(text, '.') != NULL && (text[strlen(text) - 1] == '0' || text[strlen(text) - 1] == '.'))
    text[strlen(text) - 1] = '\0';

  return g_strdup_printf("%s%s×", factor < 0 ? "−" : "", text);
}

static WaytatorVideoState *
waytator_video_editor_state(WaytatorVideoEditor *self)
{
  return self->edit != NULL ? waytator_video_edit_get_state(self->edit) : NULL;
}

//a stretch of the timeline the segment tools act on
typedef struct {
  gint64 start;
  gint64 end;
} WaytatorVideoSpan;

//what the segment tools act on: each stretch selected, or the whole video when nothing is. TRUE when
//something is selected
static gboolean
waytator_video_editor_get_scope(WaytatorVideoEditor *self,
                                WaytatorVideoState  *state,
                                GArray             **spans)
{
  const gint64 duration = waytator_video_state_get_duration(state);
  const guint n = waytator_video_timeline_get_n_ranges(self->timeline);

  *spans = g_array_new(FALSE, FALSE, sizeof(WaytatorVideoSpan));
  for (guint i = 0; i < n; i++) {
    WaytatorVideoSpan span;

    waytator_video_timeline_get_range(self->timeline, i, &span.start, &span.end);
    span.end = MIN(span.end, duration);
    if (span.end > span.start)
      g_array_append_val(*spans, span);
  }
  if ((*spans)->len > 0)
    return TRUE;

  g_array_append_val(*spans, ((WaytatorVideoSpan) { 0, duration }));
  return FALSE;
}

//the cut between two selected pieces that touch, the index of the segment after it, or 0 for none
static guint
waytator_video_editor_join_point(WaytatorVideoState *state,
                                 GArray             *spans,
                                 gboolean            selection)
{
  const WaytatorVideoSpan *first;
  const WaytatorVideoSpan *second;
  guint index;

  if (!selection || spans->len != 2)
    return 0;

  first = &g_array_index(spans, WaytatorVideoSpan, 0);
  second = &g_array_index(spans, WaytatorVideoSpan, 1);
  if (first->end != second->start)
    return 0;

  index = waytator_video_state_segment_at(state, second->start);
  return index > 0 && waytator_video_state_get_segment_start(state, index) == second->start ? index : 0;
}

static void
waytator_video_editor_update_time(WaytatorVideoEditor *self)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_editor_state(self);
  g_autofree char *position = NULL;
  g_autofree char *duration = NULL;
  g_autofree char *text = NULL;
  gint64 length;

  if (state == NULL || self->player == NULL) {
    gtk_label_set_text(self->time_label, "");
    return;
  }

  length = waytator_video_state_get_duration(state);
  position = waytator_video_format_time(waytator_video_player_get_position(self->player), length);
  duration = waytator_video_format_time(length, length);
  text = g_strdup_printf("%s / %s", position, duration);
  gtk_label_set_text(self->time_label, text);
}

//a volume or a pitch with its sign, a real minus since the hyphen reads as a dash beside the plus
static char *
waytator_video_format_signed(double      value,
                             const char *unit)
{
  char text[G_ASCII_DTOSTR_BUF_SIZE];

  g_ascii_formatd(text, sizeof text, "%.1f", fabs(value));
  if (g_str_has_suffix(text, ".0"))
    text[strlen(text) - 2] = '\0';

  return g_strdup_printf("%s%s %s", value > 0 ? "+" : value < 0 ? "−" : "", text, unit);
}

//a button whose setting is not the usual one glows, without looking pressed like a toggle that is on
static void
waytator_video_editor_set_changed(GtkWidget *widget,
                                  gboolean   changed)
{
  if (changed)
    gtk_widget_add_css_class(widget, "video-changed");
  else
    gtk_widget_remove_css_class(widget, "video-changed");
}

static void waytator_video_editor_stop_adjusting(WaytatorVideoEditor *self);

//a length as people say it, 3.00 s, and from a minute on like a time
static char *
waytator_video_format_length(gint64 length)
{
  char text[G_ASCII_DTOSTR_BUF_SIZE];

  if (length >= 60 * WAYTATOR_VIDEO_SECOND)
    return waytator_video_format_time(length, length);

  g_ascii_formatd(text, sizeof text, "%.2f", (double) length / WAYTATOR_VIDEO_SECOND);
  return g_strdup_printf("%s s", text);
}

//the objects selected on the rail and when they show, live while they are dragged there. NULL for none. that they are
//outside the picture comes right after what they are, as a narrow window cuts the end off
static char *
waytator_video_editor_describe_objects(WaytatorVideoEditor *self,
                                       WaytatorVideoState  *state)
{
  const gint64 duration = waytator_video_state_get_duration(state);
  const WaytatorVideoPlacedObject *first = NULL;
  gboolean one_word = TRUE;
  gint64 start = 0;
  gint64 end = 0;
  guint found = 0;
  guint n_outside = 0;
  int width;
  int height;
  WaytatorVideoPlace place;
  guint n;
  const guint *ids = waytator_video_timeline_get_selected_objects(self->timeline, &n);
  const gboolean dragged = self->annotate != NULL && waytator_video_annotate_is_busy(self->annotate);
  g_autofree char *what = NULL;
  g_autofree char *length = NULL;
  g_autofree char *from = NULL;
  g_autofree char *to = NULL;

  if (n == 0)
    return NULL;

  //the flips of a segment and how big it is shown make no difference to what is in the picture
  waytator_video_state_get_output_size(state, &width, &height);
  place = waytator_video_place_new_output(state, NULL, 0, 0, width, height);
  for (guint i = 0; i < n; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_find(waytator_video_state_get_objects(state), ids[i]);

    if (placed == NULL)
      continue;

    if (first == NULL) {
      first = placed;
      start = placed->start;
      end = placed->end;
    }
    one_word &= placed == first || waytator_video_objects_share_chip(first, placed);
    start = MIN(start, placed->start);
    end = MAX(end, placed->end);
    //a drag on the video brings them in, though the edit only hears of it once it ends
    if (!dragged && !waytator_video_reach_shows(&place, waytator_video_object_get_stroke(placed->object)))
      n_outside++;
    found++;
  }
  if (found == 0)
    return NULL;

  if (found == 1) {
    const WaytatorStroke *stroke = waytator_video_object_get_stroke(first->object);

    //what a shortcut does tells it from the others, which the name of the tool doesn't
    if (stroke->tool == WAYTATOR_TOOL_KEYS)
      g_array_unref(waytator_keys_parse_with_label(stroke->text, &what));
    if (what == NULL)
      what = g_strdup(waytator_annotate_get_tool_name(stroke->tool));
  }
  else
    what = g_strdup_printf("%u %s", found, one_word ? "strokes" : "annotations");
  if (n_outside > 0) {
    char *inside = what;

    what = n_outside == found ? g_strdup_printf("%s outside the picture", inside)
                              : g_strdup_printf("%s, %u outside the picture", inside, n_outside);
    g_free(inside);
  }
  length = waytator_video_format_length(end - start);
  from = waytator_video_format_time(start, duration);
  to = waytator_video_format_time(end, duration);
  return g_strdup_printf("%s, %s, %s to %s", what, length, from, to);
}

//in the footer, or in a short window on the picture. cropping needs the footer for its size and the way back
static void
waytator_video_editor_show_scope(WaytatorVideoEditor *self)
{
  gtk_widget_set_visible(self->footer, !self->is_short || self->cropping);
  gtk_widget_set_visible(GTK_WIDGET(self->scope_pill),
                         self->is_short && !self->cropping && *gtk_label_get_text(self->scope_label) != '\0');
}

static void
waytator_video_editor_update_controls(WaytatorVideoEditor *self)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_editor_state(self);
  const WaytatorVideoSegment *reference;
  WaytatorVideoCrop crop;
  gboolean selection;
  gboolean has_audio;
  gboolean all_flipped_horizontal = TRUE;
  gboolean all_flipped_vertical = TRUE;
  gboolean all_muted = TRUE;
  gboolean any_muted = FALSE;
  gboolean same_speed = TRUE;
  gboolean same_volume = TRUE;
  gboolean same_pitch = TRUE;
  gboolean all_follow = TRUE;
  gboolean speed_changed = FALSE;
  gboolean sound_changed = FALSE;
  g_autoptr(GArray) spans = NULL;
  g_autofree char *objects = NULL;
  const char *icon;
  gint64 length = 0;
  guint join;
  int width;
  int height;

  if (state == NULL || waytator_video_state_get_duration(state) <= 0)
    return;

  self->updating = TRUE;
  selection = waytator_video_editor_get_scope(self, state, &spans);
  has_audio = waytator_video_state_has_audio(state);
  reference = waytator_video_state_get_segment(state,
                                               waytator_video_state_segment_at(state,
                                                                               g_array_index(spans, WaytatorVideoSpan, 0).start));
  for (guint k = 0; k < spans->len; k++) {
    const WaytatorVideoSpan *span = &g_array_index(spans, WaytatorVideoSpan, k);
    const guint first = waytator_video_state_segment_at(state, span->start);
    const guint last = waytator_video_state_segment_at(state, span->end - 1);

    length += span->end - span->start;
    for (guint i = first; i <= last; i++) {
      const WaytatorVideoSegment *segment = waytator_video_state_get_segment(state, i);

    all_flipped_horizontal &= segment->flip_horizontal;
    all_flipped_vertical &= segment->flip_vertical;
    all_muted &= segment->mute;
    any_muted |= segment->mute;
    all_follow &= segment->pitch_follows_speed;
    same_speed &= segment->speed == reference->speed;
    same_volume &= segment->volume == reference->volume;
    same_pitch &= segment->pitch == reference->pitch;
      speed_changed |= segment->speed != 1.0;
      sound_changed |= segment->mute || segment->volume != 0.0 || segment->pitch != 0.0;
    }
  }

  //with nothing selected the tools change the whole video, which their menus say
  objects = waytator_video_editor_describe_objects(self, state);
  if (objects != NULL) {
    gtk_label_set_text(self->scope_label, objects);
  } else if (selection) {
    g_autofree char *total = waytator_video_format_time(length, length);
    g_autofree char *text = spans->len > 1
                          ? g_strdup_printf("%u pieces, %s selected", spans->len, total)
                          : g_strdup_printf("%s selected", total);

    gtk_label_set_text(self->scope_label, text);
  } else {
    gtk_label_set_text(self->scope_label, "");
  }
  gtk_label_set_text(self->scope_pill, gtk_label_get_text(self->scope_label));
  waytator_video_editor_show_scope(self);
  gtk_widget_set_sensitive(GTK_WIDGET(self->delete_button), selection);

  //two pieces side by side turn splitting into joining them
  join = waytator_video_editor_join_point(state, spans, selection);
  self->joins = join > 0 && waytator_video_state_can_join(state, join);
  if (join > 0) {
    gtk_image_set_from_icon_name(self->split_icon, "waytator-join-symbolic");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(self->split_button), "video.join");
    gtk_widget_action_set_enabled(GTK_WIDGET(self), "video.join", self->joins);
    gtk_widget_set_tooltip_text(GTK_WIDGET(self->split_button),
                                self->joins ? "Join the two pieces (S)"
                                         : waytator_video_state_edge_continues(state, join)
                                         ? "These two are one piece already, only a setting changes between them"
                                         : "These two can't be joined, the second doesn't carry on from where the first ends");
  } else {
    gtk_image_set_from_icon_name(self->split_icon, "edit-cut-symbolic");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(self->split_button), "video.split");
    gtk_widget_set_tooltip_text(GTK_WIDGET(self->split_button), "Split at the playhead (S)");
  }
  //on two that can't be joined S is no use to the button, and still splits
  gtk_widget_set_visible(self->split_hint, join == 0 || self->joins);

  gtk_toggle_button_set_active(self->flip_horizontal_button, all_flipped_horizontal);
  gtk_toggle_button_set_active(self->flip_vertical_button, all_flipped_vertical);

  //the speed: the button only shows that it is changed, its popover says to what
  gtk_label_set_text(self->speed_heading, selection ? "Speed of the selection" : "Speed of the whole video");
  gtk_switch_set_active(self->pitch_follows_switch, all_follow);
  gtk_widget_set_sensitive(GTK_WIDGET(self->pitch_follows_switch), has_audio);
  waytator_video_editor_set_changed(self->speed_button, speed_changed);
  if (same_speed) {
    g_autofree char *speed = waytator_video_format_factor(reference->speed);
    g_autofree char *tooltip = g_strdup_printf("Speed, %s", speed);

    gtk_label_set_text(self->speed_value, speed);
    gtk_range_set_value(self->speed_scale, log2(reference->speed));
    gtk_widget_set_tooltip_text(self->speed_button, speed_changed ? tooltip : "Speed");
  } else {
    gtk_label_set_text(self->speed_value, "Mixed");
    gtk_widget_set_tooltip_text(self->speed_button, "Speed, mixed");
  }

  //the sound: how loud, its pitch and whether it plays at all, in one place
  gtk_label_set_text(self->sound_heading, selection ? "Sound of the selection" : "Sound of the whole video");
  gtk_switch_set_active(self->mute_switch, all_muted);
  gtk_widget_set_sensitive(GTK_WIDGET(self->sound_button), has_audio);
  gtk_widget_set_sensitive(GTK_WIDGET(self->volume_scale), !all_muted);
  gtk_widget_set_sensitive(GTK_WIDGET(self->pitch_scale), !all_muted);
  waytator_video_editor_set_changed(GTK_WIDGET(self->sound_button), has_audio && sound_changed);
  if (same_volume) {
    g_autofree char *volume = waytator_video_format_signed(reference->volume, "dB");

    gtk_label_set_text(self->volume_value, volume);
    gtk_range_set_value(self->volume_scale, reference->volume);
  } else {
    gtk_label_set_text(self->volume_value, "Mixed");
  }
  if (same_pitch) {
    g_autofree char *pitch = waytator_video_format_signed(reference->pitch, "st");

    gtk_label_set_text(self->pitch_value, pitch);
    gtk_range_set_value(self->pitch_scale, reference->pitch);
  } else {
    gtk_label_set_text(self->pitch_value, "Mixed");
  }

  if (!has_audio)
    icon = "audio-volume-muted-symbolic";
  else if (all_muted)
    icon = "audio-volume-muted-symbolic";
  else if (same_volume && reference->volume < 0)
    icon = "audio-volume-low-symbolic";
  else if (same_volume && reference->volume > 0)
    icon = "audio-volume-overamplified-symbolic";
  else
    icon = "audio-volume-high-symbolic";
  gtk_image_set_from_icon_name(self->sound_icon, icon);
  if (!has_audio) {
    gtk_widget_set_tooltip_text(GTK_WIDGET(self->sound_button), "This video has no sound");
  } else if (all_muted) {
    gtk_widget_set_tooltip_text(GTK_WIDGET(self->sound_button), "Sound, muted (M)");
  } else if (sound_changed) {
    g_autofree char *volume = same_volume ? waytator_video_format_signed(reference->volume, "dB") : g_strdup("mixed");
    g_autofree char *pitch = same_pitch ? waytator_video_format_signed(reference->pitch, "st") : g_strdup("mixed");
    g_autofree char *tooltip = g_strdup_printf("Sound, volume %s, pitch %s%s (M)",
                                               volume,
                                               pitch,
                                               any_muted ? ", partly muted" : "");

    gtk_widget_set_tooltip_text(GTK_WIDGET(self->sound_button), tooltip);
  } else {
    gtk_widget_set_tooltip_text(GTK_WIDGET(self->sound_button), "Sound (M)");
  }

  //the whole video's crop and turn
  waytator_video_state_get_output_size(state, &width, &height);
  {
    g_autofree char *size = g_strdup_printf("%d × %d", width, height);

    gtk_label_set_text(self->transform_size_label, size);
  }
  crop = waytator_video_state_get_crop(state);
  waytator_video_editor_set_changed(GTK_WIDGET(self->transform_button),
                                    crop.x != 0 || crop.y != 0
                                    || crop.width != waytator_video_state_get_source_width(state)
                                    || crop.height != waytator_video_state_get_source_height(state));
  gtk_widget_set_tooltip_text(GTK_WIDGET(self->transform_button), "Crop the whole video (C)");
  waytator_video_editor_set_changed(self->rotate_button, waytator_video_state_get_rotation(state) != 0);

  self->updating = FALSE;
}

//sets something on each stretch of the scope, the last first so the ones before stay where they are. a speed
//change makes a stretch longer or shorter, so the selection is made to cover the same parts of the video again
static void
waytator_video_editor_apply(WaytatorVideoEditor        *self,
                            const WaytatorVideoSegment *values,
                            WaytatorVideoField          fields)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_editor_state(self);
  g_autoptr(GArray) spans = NULL;
  g_autofree gint64 *bounds = NULL;
  WaytatorVideoRail rail;
  gboolean selection;
  gboolean changed = FALSE;
  gint64 shift = 0;

  if (state == NULL || self->updating)
    return;

  selection = waytator_video_editor_get_scope(self, state, &spans);
  bounds = g_new(gint64, 2 * spans->len);
  waytator_video_edit_begin_group(self->edit);
  for (guint i = spans->len; i-- > 0;) {
    const WaytatorVideoSpan *span = &g_array_index(spans, WaytatorVideoSpan, i);
    g_autoptr(WaytatorVideoState) before = waytator_video_editor_state(self);
    g_autoptr(WaytatorVideoState) after = NULL;

    changed |= waytator_video_edit_set(self->edit, span->start, span->end, values, fields);
    after = waytator_video_editor_state(self);
    bounds[2 * i] = span->start;
    bounds[2 * i + 1] = span->end + waytator_video_state_get_duration(after) - waytator_video_state_get_duration(before);
  }
  waytator_video_edit_end_group(self->edit);

  if (!changed || !selection || (fields & WAYTATOR_VIDEO_FIELD_SPEED) == 0)
    return;

  //each stretch moves by what the ones before it grew or shrank by
  for (guint i = 0; i < spans->len; i++) {
    const gint64 grown = bounds[2 * i + 1] - g_array_index(spans, WaytatorVideoSpan, i).end;

    bounds[2 * i] += shift;
    bounds[2 * i + 1] += shift;
    shift += grown;
  }
  waytator_video_timeline_get_selection(self->timeline, NULL, NULL, &rail);
  waytator_video_timeline_set_ranges(self->timeline, bounds, spans->len, rail);
}

static void
waytator_video_editor_edit_changed(WaytatorVideoEdit *edit,
                                   gpointer           user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);
  g_autoptr(WaytatorVideoState) state = waytator_video_edit_get_state(edit);

  if (self->player != NULL)
    waytator_video_player_set_state(self->player, state);
  waytator_video_editor_update_controls(self);
  waytator_video_editor_update_time(self);
  g_signal_emit(self, waytator_video_editor_signals[SIGNAL_CHANGED], 0);
  if (self->annotating)
    g_signal_emit(self, waytator_video_editor_signals[SIGNAL_OPTIONS_CHANGED], 0);
}

static void
waytator_video_editor_player_frame(WaytatorVideoPlayer *player,
                                   gpointer             user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);
  guint segment;
  GdkTexture *texture = waytator_video_player_get_texture(player, &segment);

  waytator_video_view_set_texture(self->view, texture, segment);
}

static void
waytator_video_editor_player_error(WaytatorVideoPlayer *player,
                                   const char          *message,
                                   gpointer             user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);

  (void) player;

  gtk_label_set_text(self->loading_label, message);
  gtk_widget_set_visible(self->loading_box, TRUE);
}

//the view before what is done on it, which goes by the step the view shows
static void
waytator_video_editor_update_playhead(WaytatorVideoEditor *self)
{
  const gint64 position = waytator_video_player_get_position(self->player);

  waytator_video_timeline_set_playhead(self->timeline, position);
  waytator_video_view_set_position(self->view, position);
  if (self->annotate != NULL)
    waytator_video_annotate_set_playhead(self->annotate, position, waytator_video_player_get_playing(self->player));
}

static void
waytator_video_editor_position_changed(GObject    *object,
                                       GParamSpec *pspec,
                                       gpointer    user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);

  (void) object;
  (void) pspec;

  waytator_video_editor_update_playhead(self);
  waytator_video_editor_update_time(self);
}

static void
waytator_video_editor_playing_changed(GObject    *object,
                                      GParamSpec *pspec,
                                      gpointer    user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);
  const gboolean playing = waytator_video_player_get_playing(self->player);

  (void) object;
  (void) pspec;

  gtk_button_set_icon_name(self->play_button,
                           playing ? "media-playback-pause-symbolic" : "media-playback-start-symbolic");
  gtk_widget_set_tooltip_text(GTK_WIDGET(self->play_button), playing ? "Pause (Space)" : "Play (Space)");
  waytator_video_timeline_set_following(self->timeline, playing);
  waytator_video_editor_update_playhead(self);
}

static void
waytator_video_editor_rate_changed(GObject    *object,
                                   GParamSpec *pspec,
                                   gpointer    user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);
  g_autofree char *rate = waytator_video_format_factor(waytator_video_player_get_rate(self->player));

  (void) object;
  (void) pspec;

  gtk_label_set_text(self->rate_label, rate);
}

static void
waytator_video_editor_timeline_seek(WaytatorVideoTimeline *timeline,
                                    gint64                 time,
                                    gboolean               scrubbing,
                                    gpointer               user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);

  (void) timeline;

  if (self->player != NULL)
    waytator_video_player_seek(self->player, time, scrubbing);
}

static void
waytator_video_editor_selection_changed(WaytatorVideoTimeline *timeline,
                                        gpointer               user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);

  //the strip follows what is worked with. this also comes when objects take over the selection
  if (waytator_video_timeline_get_n_ranges(timeline) > 0)
    waytator_video_editor_set_annotating(self, FALSE);
  waytator_video_editor_update_controls(self);
}

static GdkTexture *
waytator_video_editor_thumbnail(gpointer data,
                                guint    frame,
                                guint   *shown_frame)
{
  WaytatorVideoEditor *self = data;

  if (self->thumbnails == NULL)
    return NULL;

  return waytator_video_thumbnails_lookup(self->thumbnails, frame, shown_frame);
}

static void
waytator_video_editor_request_thumbnails(gpointer data,
                                         guint    first,
                                         guint    last,
                                         guint    step)
{
  WaytatorVideoEditor *self = data;

  if (self->thumbnails != NULL)
    waytator_video_thumbnails_request(self->thumbnails, first, last, step);
}

static gboolean
waytator_video_editor_peaks(gpointer data,
                            gint64   source_start,
                            gint64   source_end,
                            guint    n,
                            float   *minimum,
                            float   *maximum)
{
  WaytatorVideoEditor *self = data;

  if (self->waveform == NULL)
    return FALSE;

  return waytator_video_waveform_get_peaks(self->waveform, source_start, source_end, n, minimum, maximum);
}

static const WaytatorVideoTimelineSources waytator_video_editor_sources = {
  .thumbnail = waytator_video_editor_thumbnail,
  .request_thumbnails = waytator_video_editor_request_thumbnails,
  .peaks = waytator_video_editor_peaks,
};

static void
waytator_video_editor_rails_updated(GObject  *object,
                                    gpointer  user_data)
{
  (void) object;

  waytator_video_timeline_refresh(WAYTATOR_VIDEO_TIMELINE(user_data));
}

static void
waytator_video_editor_proxy_progress(GObject    *object,
                                     GParamSpec *pspec,
                                     gpointer    user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);
  const double progress = waytator_video_proxy_get_progress(WAYTATOR_VIDEO_PROXY(object));
  g_autofree char *text = g_strdup_printf("Optimizing %d%%", (int) floor(progress * 100.0));

  (void) pspec;

  gtk_label_set_text(self->optimize_label, text);
  gtk_widget_set_visible(GTK_WIDGET(self->optimize_label), progress < 1.0);
}

static gboolean
waytator_video_editor_locked(WaytatorVideoEditor *self)
{
  return self->edit != NULL && waytator_video_edit_is_locked(self->edit);
}

static void
waytator_video_editor_set_loading(WaytatorVideoEditor *self,
                                  const char          *message)
{
  if (message != NULL)
    gtk_label_set_text(self->loading_label, message);
  gtk_widget_set_visible(self->loading_box, message != NULL);
  gtk_widget_set_sensitive(self->transport_group, message == NULL);
  gtk_widget_set_sensitive(self->tools_group, message == NULL && !waytator_video_editor_locked(self));
  gtk_widget_set_sensitive(self->zoom_group, message == NULL);
}

static void
waytator_video_editor_set_cropping(WaytatorVideoEditor *self,
                                   gboolean             cropping)
{
  cropping = cropping && self->edit != NULL && !waytator_video_edit_is_locked(self->edit);
  if (self->cropping == cropping)
    return;

  if (cropping)
    waytator_video_editor_set_annotating(self, FALSE);
  self->cropping = cropping;
  self->over_object = FALSE;
  waytator_video_view_set_cropping(self->view, cropping);
  gtk_widget_set_visible(self->crop_status, cropping);
  gtk_toggle_button_set_active(self->transform_button, cropping);
  waytator_video_editor_show_scope(self);
  g_object_notify_by_pspec(G_OBJECT(self), waytator_video_editor_props[PROP_CROPPING]);
}

//--- annotating

static gboolean waytator_video_editor_fold(gpointer user_data);
static void waytator_video_editor_adjust(WaytatorVideoEditor *self,
                                         GtkWidget           *slider);

gboolean
waytator_video_editor_can_annotate(WaytatorVideoEditor *self)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self), FALSE);

  return self->player != NULL && self->edit != NULL && !waytator_video_edit_is_locked(self->edit);
}

gboolean
waytator_video_editor_get_annotating(WaytatorVideoEditor *self)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self), FALSE);

  return self->annotating;
}

//ends what still counts as one change: a slider's drag, a run of nudges
static void
waytator_video_editor_settle_changes(WaytatorVideoEditor *self)
{
  waytator_video_editor_stop_adjusting(self);
  if (self->annotate != NULL)
    waytator_video_annotate_settle(self->annotate);
}

void
waytator_video_editor_settle(WaytatorVideoEditor *self)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self));

  waytator_video_editor_settle_changes(self);
  if (self->annotate != NULL)
    waytator_video_annotate_finish_writing(self->annotate, TRUE);
}

//TRUE when objects are what is selected, whether they could be deleted or not
static gboolean
waytator_video_editor_delete_objects(WaytatorVideoEditor *self)
{
  guint n;

  waytator_video_timeline_get_selected_objects(self->timeline, &n);
  if (n == 0)
    return FALSE;

  if (self->annotate != NULL)
    waytator_video_annotate_delete(self->annotate);
  return TRUE;
}

static void
waytator_video_editor_update_selection_actions(WaytatorVideoEditor *self)
{
  WaytatorVideoAnnotateStyle style;
  WaytatorSelectArea area;
  guint n;

  waytator_video_annotate_get_selected(self->annotate, &n);
  gtk_widget_set_visible(self->selection_actions,
                         waytator_video_annotate_get_selection_area(self->annotate, &area));
  if (waytator_video_annotate_get_selected_style(self->annotate, &style)) {
    const gboolean keys = style.tool == WAYTATOR_TOOL_KEYS;

    gtk_widget_set_visible(self->selection_edit_button, n == 1 && (keys || style.tool == WAYTATOR_TOOL_TEXT));
    gtk_button_set_icon_name(GTK_BUTTON(self->selection_edit_button), waytator_annotate_get_icon_name(style.tool));
    gtk_widget_set_tooltip_text(self->selection_edit_button, keys ? "Edit shortcut" : "Edit text");
  }
  gtk_widget_queue_allocate(self->picture_overlay);
}

//asked while the picture is laid out: the buttons go beside what is selected, clear of the options
static gboolean
waytator_video_editor_place_overlay(GtkOverlay   *overlay,
                                    GtkWidget    *widget,
                                    GdkRectangle *allocation,
                                    gpointer      user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);
  WaytatorSelectArea free_area = { 0 };
  WaytatorSelectArea area;
  GtkRequisition size;
  graphene_point_t origin;
  double x;
  double y;

  if (widget != self->selection_actions
      || !waytator_video_annotate_get_selection_area(self->annotate, &area)
      || !gtk_widget_compute_point(GTK_WIDGET(self->view), GTK_WIDGET(overlay), &GRAPHENE_POINT_INIT(0, 0), &origin))
    return FALSE;

  gtk_widget_get_preferred_size(widget, NULL, &size);
  free_area.right = gtk_widget_get_width(GTK_WIDGET(self->view));
  free_area.bottom = gtk_widget_get_height(GTK_WIDGET(self->view)) - self->options_room;
  waytator_select_place_actions(&area, &free_area, size.width, size.height, WAYTATOR_ANNOTATE_ACTIONS_GAP, &x, &y);
  //neither under nor over it, which on the small picture of a short window is most of the time: then beside it, where a
  //wide window has room
  if (y < area.bottom && y + size.height > area.top) {
    if (area.right + WAYTATOR_ANNOTATE_ACTIONS_GAP + size.width <= free_area.right)
      x = area.right + WAYTATOR_ANNOTATE_ACTIONS_GAP;
    else if (area.left - WAYTATOR_ANNOTATE_ACTIONS_GAP - size.width >= free_area.left)
      x = area.left - WAYTATOR_ANNOTATE_ACTIONS_GAP - size.width;
  }
  *allocation = (GdkRectangle) {
    (int) lround(origin.x + x), (int) lround(origin.y + y), size.width, size.height,
  };
  return TRUE;
}

static void
waytator_video_editor_area_changed(WaytatorVideoAnnotate *annotate,
                                   gpointer               user_data)
{
  (void) annotate;

  waytator_video_editor_update_selection_actions(WAYTATOR_VIDEO_EDITOR(user_data));
}

//what is selected on the video and on the rail is one selection, and this is the way from the first to the second
static void
waytator_video_editor_video_selection_changed(WaytatorVideoAnnotate *annotate,
                                              gpointer               user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);
  guint n;
  const guint *ids = waytator_video_annotate_get_selected(annotate, &n);

  waytator_video_editor_stop_adjusting(self);
  self->telling_rail = TRUE;
  waytator_video_timeline_set_selected_objects(self->timeline, ids, n);
  self->telling_rail = FALSE;
  waytator_video_editor_update_selection_actions(self);
  waytator_video_editor_update_controls(self);
  g_signal_emit(self, waytator_video_editor_signals[SIGNAL_OPTIONS_CHANGED], 0);
}

static void
waytator_video_editor_busy_changed(WaytatorVideoAnnotate *annotate,
                                   GParamSpec            *pspec,
                                   gpointer               user_data)
{
  (void) annotate;
  (void) pspec;

  waytator_video_editor_update_controls(WAYTATOR_VIDEO_EDITOR(user_data));
}

//the rail can have been scrolled away from it since it was selected
static void
waytator_video_editor_object_pressed(WaytatorVideoAnnotate *annotate,
                                     gpointer               user_data)
{
  (void) annotate;

  waytator_video_timeline_show_selected_objects(WAYTATOR_VIDEO_EDITOR(user_data)->timeline);
}

//something was pressed on the video. the keys go to it from then on, not to what was typed in before
static void
waytator_video_editor_annotate_pause(WaytatorVideoAnnotate *annotate,
                                     gpointer               user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);

  (void) annotate;

  waytator_video_editor_stop_adjusting(self);
  if (self->player != NULL)
    waytator_video_player_pause(self->player);
  gtk_widget_grab_focus(GTK_WIDGET(self->view));
}

static void
waytator_video_editor_annotate_seek(WaytatorVideoAnnotate *annotate,
                                    gint64                 time,
                                    gpointer               user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);

  (void) annotate;

  if (self->player != NULL)
    waytator_video_player_seek(self->player, time, FALSE);
}

static void
waytator_video_editor_edit_words_clicked(GtkButton *button,
                                         gpointer   user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);
  guint n;
  const guint *ids = waytator_video_annotate_get_selected(self->annotate, &n);

  (void) button;

  if (n > 0)
    waytator_video_annotate_write_object(self->annotate, ids[0]);
}

static void
waytator_video_editor_duplicate_clicked(GtkButton *button,
                                        gpointer   user_data)
{
  (void) button;

  waytator_video_annotate_duplicate(WAYTATOR_VIDEO_EDITOR(user_data)->annotate);
}

static void
waytator_video_editor_delete_clicked(GtkButton *button,
                                     gpointer   user_data)
{
  (void) button;

  waytator_video_annotate_delete(WAYTATOR_VIDEO_EDITOR(user_data)->annotate);
}

//the button of the options an event is on, NULL for none
static GtkWidget *
waytator_video_editor_get_option_button(WaytatorVideoEditor *self,
                                        GdkEvent            *event)
{
  GtkNative *native = gtk_widget_get_native(self->options_slot);
  graphene_point_t point;
  double surface_x;
  double surface_y;
  double x;
  double y;
  GtkWidget *picked;

  if (gdk_event_get_surface(event) != gtk_native_get_surface(native) || !gdk_event_get_position(event, &x, &y))
    return NULL;

  gtk_native_get_surface_transform(native, &surface_x, &surface_y);
  if (!gtk_widget_compute_point(GTK_WIDGET(native),
                                self->options_slot,
                                &GRAPHENE_POINT_INIT(x - surface_x, y - surface_y),
                                &point))
    return NULL;

  picked = gtk_widget_pick(self->options_slot, point.x, point.y, GTK_PICK_DEFAULT);
  return picked != NULL ? gtk_widget_get_ancestor(picked, GTK_TYPE_BUTTON) : NULL;
}

//+ or -, pressed as often as it takes to get to a size
static gboolean
waytator_video_editor_is_step(GtkWidget *button)
{
  return button != NULL && gtk_widget_get_ancestor(button, GTK_TYPE_SPIN_BUTTON) != NULL;
}

//the second half of a double click on something that was taken up by the first
static gboolean
waytator_video_editor_is_second_click(WaytatorVideoEditor *self,
                                      GdkEvent            *event)
{
  int double_click_time = 400;
  double x;
  double y;

  if (self->clicked_object == 0 || !gdk_event_get_position(event, &x, &y))
    return FALSE;

  g_object_get(gtk_widget_get_settings(GTK_WIDGET(self)), "gtk-double-click-time", &double_click_time, NULL);
  return gdk_event_get_time(event) - self->clicked_time <= (guint32) double_click_time
      && hypot(x - self->clicked_x, y - self->clicked_y) < WAYTATOR_ANNOTATE_DRAG_THRESHOLD;
}

//a press anywhere in the editor begins something else, so it is a step of its own to undo, save for the next one on + or
//-. ahead of everything it could be on
static gboolean
waytator_video_editor_pressed(GtkEventControllerLegacy *controller,
                              GdkEvent                 *event,
                              gpointer                  user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);
  const GdkEventType type = gdk_event_get_event_type(event);

  (void) controller;

  if ((type == GDK_BUTTON_RELEASE || type == GDK_TOUCH_END)
      && gdk_event_get_position(event, &self->released_x, &self->released_y))
    self->released_time = gdk_event_get_time(event);
  if ((type == GDK_BUTTON_PRESS || type == GDK_TOUCH_BEGIN)
      && self->adjusting == self->options_slot
      && !waytator_video_editor_is_step(waytator_video_editor_get_option_button(self, event)))
    waytator_video_editor_stop_adjusting(self);
  if (type == GDK_BUTTON_PRESS || type == GDK_TOUCH_BEGIN) {
    waytator_video_annotate_settle(self->annotate);
    self->clicked_again = waytator_video_editor_is_second_click(self, event);
    if (self->clicked_again)
      return TRUE;
    self->clicked_object = 0;
  } else if (self->clicked_again && (type == GDK_BUTTON_RELEASE || type == GDK_TOUCH_END)) {
    self->clicked_again = FALSE;
    //nothing for what has no words
    waytator_video_annotate_write_object(self->annotate, self->clicked_object);
    self->clicked_object = 0;
    return TRUE;
  }
  return FALSE;
}

//a slider takes the keyboard when it is dragged and a spinner when its buttons are pressed, and the arrows are the
//playhead's. a list that is open keeps it, and so does a number that was clicked to type another
static void
waytator_video_editor_take_keyboard_back(WaytatorVideoEditor *self)
{
  GtkRoot *root = gtk_widget_get_root(GTK_WIDGET(self));
  GtkWidget *focus = root != NULL ? gtk_root_get_focus(root) : NULL;

  if (focus != NULL
      && gtk_widget_is_ancestor(focus, self->options_slot)
      && gtk_widget_get_native(focus) == gtk_widget_get_native(self->options_slot)
      && (!GTK_IS_EDITABLE(focus) || self->options_button))
    gtk_widget_grab_focus(GTK_WIDGET(self->view));
}

static gboolean
waytator_video_editor_restyle_done(gpointer user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);

  self->restyle_id = 0;
  if (self->adjusting == self->options_slot)
    waytator_video_editor_stop_adjusting(self);
  waytator_video_editor_take_keyboard_back(self);
  return G_SOURCE_REMOVE;
}

//another step may follow this one, so the change goes on for a moment
static gboolean
waytator_video_editor_step_released(gpointer user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);

  self->restyle_id = g_timeout_add(WAYTATOR_VIDEO_RESTYLE_PAUSE, waytator_video_editor_restyle_done, self);
  waytator_video_editor_take_keyboard_back(self);
  return G_SOURCE_REMOVE;
}

static void
waytator_video_editor_after_restyle(WaytatorVideoEditor *self,
                                    guint                milliseconds,
                                    GSourceFunc          done)
{
  g_clear_handle_id(&self->restyle_id, g_source_remove);
  self->restyle_id = g_timeout_add(milliseconds, done, self);
}

static gboolean
waytator_video_editor_options_event(GtkEventControllerLegacy *controller,
                                    GdkEvent                 *event,
                                    gpointer                  user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);
  GtkWidget *button;

  (void) controller;

  switch (gdk_event_get_event_type(event)) {
  case GDK_BUTTON_PRESS:
  case GDK_TOUCH_BEGIN:
    self->options_held = TRUE;
    button = waytator_video_editor_get_option_button(self, event);
    self->options_button = button != NULL;
    self->options_step = waytator_video_editor_is_step(button);
    break;
  case GDK_BUTTON_RELEASE:
  case GDK_TOUCH_END:
  case GDK_TOUCH_CANCEL:
    self->options_held = FALSE;
    //once what is under it had its turn, the release can still change something
    waytator_video_editor_after_restyle(self,
                                        0,
                                        self->options_step ? waytator_video_editor_step_released
                                                           : waytator_video_editor_restyle_done);
    break;
  default:
    break;
  }
  return FALSE;
}

static void
waytator_video_editor_make_annotate(WaytatorVideoEditor *self)
{
  GtkEventController *presses = gtk_event_controller_legacy_new();
  GtkEventController *options = gtk_event_controller_legacy_new();

  self->annotate = waytator_video_annotate_new(self->view);
  waytator_video_annotate_set_edit(self->annotate, self->edit);
  waytator_video_annotate_set_playhead(self->annotate,
                                       waytator_video_player_get_position(self->player),
                                       waytator_video_player_get_playing(self->player));

  self->options_slot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_set_halign(self->options_slot, GTK_ALIGN_CENTER);
  gtk_widget_set_valign(self->options_slot, GTK_ALIGN_END);
  gtk_widget_set_margin_bottom(self->options_slot, WAYTATOR_VIDEO_OPTIONS_MARGIN);
  gtk_widget_set_margin_end(self->options_slot, WAYTATOR_VIDEO_OPTIONS_MARGIN);
  gtk_widget_set_margin_start(self->options_slot, WAYTATOR_VIDEO_OPTIONS_MARGIN);
  gtk_overlay_add_overlay(GTK_OVERLAY(self->picture_overlay), self->options_slot);
  gtk_event_controller_set_propagation_phase(options, GTK_PHASE_CAPTURE);
  g_signal_connect(options, "event", G_CALLBACK(waytator_video_editor_options_event), self);
  gtk_widget_add_controller(self->options_slot, options);

  self->selection_actions = waytator_annotate_new_selection_actions();
  self->selection_edit_button =
    waytator_annotate_add_selection_action(self->selection_actions, "waytator-text-symbolic", "Edit text",
                                           G_CALLBACK(waytator_video_editor_edit_words_clicked), self);
  waytator_annotate_add_selection_action(self->selection_actions, "waytator-copy-symbolic", "Duplicate, right after it in time",
                                         G_CALLBACK(waytator_video_editor_duplicate_clicked), self);
  waytator_annotate_add_selection_action(self->selection_actions, "user-trash-symbolic", "Delete",
                                         G_CALLBACK(waytator_video_editor_delete_clicked), self);
  gtk_overlay_add_overlay(GTK_OVERLAY(self->picture_overlay), self->selection_actions);
  g_signal_connect(self->picture_overlay, "get-child-position", G_CALLBACK(waytator_video_editor_place_overlay), self);

  gtk_event_controller_set_propagation_phase(presses, GTK_PHASE_CAPTURE);
  g_signal_connect(presses, "event", G_CALLBACK(waytator_video_editor_pressed), self);
  gtk_widget_add_controller(GTK_WIDGET(self), presses);

  g_signal_connect(self->annotate, "selection-changed", G_CALLBACK(waytator_video_editor_video_selection_changed), self);
  g_signal_connect(self->annotate, "area-changed", G_CALLBACK(waytator_video_editor_area_changed), self);
  g_signal_connect(self->annotate, "notify::busy", G_CALLBACK(waytator_video_editor_busy_changed), self);
  g_signal_connect(self->annotate, "pressed", G_CALLBACK(waytator_video_editor_object_pressed), self);
  g_signal_connect(self->annotate, "pause", G_CALLBACK(waytator_video_editor_annotate_pause), self);
  g_signal_connect(self->annotate, "seek", G_CALLBACK(waytator_video_editor_annotate_seek), self);
  g_signal_connect(self->annotate, "writing-changed", G_CALLBACK(waytator_video_editor_area_changed), self);
  self->writer = waytator_video_writer_new(self->annotate, GTK_WIDGET(self->view));
}

void
waytator_video_editor_set_annotating(WaytatorVideoEditor *self,
                                     gboolean             annotating)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self));

  annotating = annotating && waytator_video_editor_can_annotate(self);
  if (self->annotating == annotating) {
    gtk_toggle_button_set_active(self->annotate_button, annotating);
    return;
  }

  waytator_video_editor_settle_changes(self);
  if (annotating) {
    waytator_video_editor_set_cropping(self, FALSE);
    //footage left selected would be what Delete cuts, out of sight of the tools for it
    waytator_video_timeline_set_selection(self->timeline, 0, 0, WAYTATOR_VIDEO_RAIL_VIDEO);
    if (self->annotate == NULL)
      waytator_video_editor_make_annotate(self);
  }

  self->annotating = annotating;
  self->over_object = FALSE;
  //options that are gone never hear of what is let go on them
  self->options_held = FALSE;
  waytator_video_timeline_set_annotating(self->timeline, annotating);
  gtk_toggle_button_set_active(self->annotate_button, annotating);
  gtk_widget_set_visible(self->options_slot, annotating);
  //the window lends the tools, and says which of them is picked
  g_object_notify_by_pspec(G_OBJECT(self), waytator_video_editor_props[PROP_ANNOTATING]);
  waytator_video_annotate_set_active(self->annotate, annotating);

  waytator_video_editor_fold(self);
  waytator_video_editor_update_controls(self);
  gtk_widget_grab_focus(GTK_WIDGET(self->view));
}

static gboolean
waytator_video_editor_menu_closed_idle(gpointer user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);
  GtkRoot *root = gtk_widget_get_root(GTK_WIDGET(self));
  GtkWidget *focus = root != NULL ? gtk_root_get_focus(root) : NULL;

  //something else can have taken it since, like another menu or a dialog
  if (root != NULL && (focus == NULL || gtk_widget_get_ancestor(focus, GTK_TYPE_MENU_BUTTON) != NULL))
    gtk_widget_grab_focus(GTK_WIDGET(self->view));
  return G_SOURCE_REMOVE;
}

//GTK gives the keyboard to the button of a menu that closes, where Space opens it again instead of playing. not before it
//has
static void
waytator_video_editor_menu_toggled(GtkMenuButton *button,
                                   GParamSpec    *pspec,
                                   gpointer       user_data)
{
  (void) pspec;

  if (!gtk_menu_button_get_active(button))
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, waytator_video_editor_menu_closed_idle, g_object_ref(user_data), g_object_unref);
}

static void
waytator_video_editor_watch_menus(WaytatorVideoEditor *self,
                                  GtkWidget           *box,
                                  gboolean             watch)
{
  for (GtkWidget *child = gtk_widget_get_first_child(box); child != NULL; child = gtk_widget_get_next_sibling(child)) {
    if (!GTK_IS_MENU_BUTTON(child))
      continue;
    if (watch)
      g_signal_connect(child, "notify::active", G_CALLBACK(waytator_video_editor_menu_toggled), self);
    else
      g_signal_handlers_disconnect_by_func(child, waytator_video_editor_menu_toggled, self);
  }
}

//-1 for as wide as they are by themselves
static void
waytator_video_tools_set_width(GtkWidget *box,
                               int        width)
{
  for (GtkWidget *child = gtk_widget_get_first_child(box); child != NULL; child = gtk_widget_get_next_sibling(child)) {
    if (GTK_IS_BUTTON(child) || GTK_IS_MENU_BUTTON(child))
      gtk_widget_set_size_request(child, width, -1);
  }
}

void
waytator_video_editor_lend_tools(WaytatorVideoEditor *self,
                                 GtkWidget           *tools,
                                 GtkWidget           *options)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self));
  g_return_if_fail(self->annotate != NULL);

  if (self->tools != NULL) {
    waytator_video_editor_watch_menus(self, self->tools, FALSE);
    waytator_video_tools_set_width(self->tools, -1);
    gtk_widget_set_visible(self->tools, TRUE);
    gtk_box_remove(GTK_BOX(self->tools_group), self->tools);
  }
  if (self->options != NULL)
    gtk_box_remove(GTK_BOX(self->options_slot), self->options);
  self->tools = tools;
  self->options = options;
  if (tools != NULL) {
    gtk_box_append(GTK_BOX(self->tools_group), tools);
    waytator_video_editor_watch_menus(self, tools, TRUE);
  }
  if (options != NULL)
    gtk_box_append(GTK_BOX(self->options_slot), options);
}

void
waytator_video_editor_set_style(WaytatorVideoEditor              *self,
                                const WaytatorVideoAnnotateStyle *style)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self));

  if (self->annotate != NULL)
    waytator_video_annotate_set_style(self->annotate, style);
}

void
waytator_video_editor_set_input(WaytatorVideoEditor   *self,
                                GdkModifierType        snap_modifiers,
                                WaytatorPalmRejection *palm)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self));

  if (self->annotate == NULL)
    return;
  waytator_video_annotate_set_snap_modifiers(self->annotate, snap_modifiers);
  waytator_video_annotate_set_palm_rejection(self->annotate, palm);
}

void
waytator_video_editor_call_off_touches(WaytatorVideoEditor *self)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self));

  if (self->annotate != NULL)
    waytator_video_annotate_call_off_touches(self->annotate);
}

gboolean
waytator_video_editor_get_selected_style(WaytatorVideoEditor        *self,
                                         WaytatorVideoAnnotateStyle *style)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self), FALSE);

  return self->annotating && waytator_video_annotate_get_selected_style(self->annotate, style);
}

void
waytator_video_editor_restyle(WaytatorVideoEditor              *self,
                              const WaytatorVideoAnnotateStyle *values,
                              WaytatorVideoAnnotateField        fields,
                              gboolean                          more_to_come)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self));

  if (!waytator_video_editor_can_annotate(self) || self->annotate == NULL)
    return;

  if (!more_to_come) {
    waytator_video_editor_settle_changes(self);
    waytator_video_annotate_restyle(self->annotate, values, fields);
    return;
  }

  waytator_video_editor_adjust(self, self->options_slot);
  waytator_video_annotate_restyle(self->annotate, values, fields);
  if (!self->options_held)
    waytator_video_editor_after_restyle(self, WAYTATOR_VIDEO_RESTYLE_PAUSE, waytator_video_editor_restyle_done);
}

//with the tools for the footage in the strip, what is drawn at a point of the view, 0 for nothing. the view has the
//pointer to itself while cropping
static guint
waytator_video_editor_find_object(WaytatorVideoEditor *self,
                                  double               x,
                                  double               y)
{
  g_autoptr(WaytatorVideoState) state = NULL;

  if (self->annotating || self->cropping || !waytator_video_editor_can_annotate(self))
    return 0;

  state = waytator_video_editor_state(self);
  if (waytator_video_state_get_objects(state)->len == 0)
    return 0;
  if (self->annotate == NULL)
    waytator_video_editor_make_annotate(self);
  return waytator_video_annotate_find_at(self->annotate, x, y);
}

static void
waytator_video_editor_view_motion(GtkEventControllerMotion *controller,
                                  double                    x,
                                  double                    y,
                                  gpointer                  user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);
  const gboolean over_object = waytator_video_editor_find_object(self, x, y) != 0;

  (void) controller;

  if (self->annotating || self->cropping || over_object == self->over_object)
    return;
  self->over_object = over_object;
  gtk_widget_set_cursor_from_name(GTK_WIDGET(self->view), over_object ? "pointer" : NULL);
}

static void
waytator_video_editor_view_pressed(GtkGestureClick *gesture,
                                   int              n_press,
                                   double           x,
                                   double           y,
                                   gpointer         user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);

  (void) gesture;
  (void) n_press;

  self->pressed_object = waytator_video_editor_find_object(self, x, y);
}

//something drawn is worked on where it is clicked: the tools for it come in and it is selected. what lies beside it is
//the footage, which a click has never done anything to
static void
waytator_video_editor_view_released(GtkGestureClick *gesture,
                                    int              n_press,
                                    double           x,
                                    double           y,
                                    gpointer         user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);
  GdkEvent *event = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(gesture));
  const guint id = waytator_video_editor_find_object(self, x, y);

  (void) n_press;

  if (id == 0 || id != self->pressed_object)
    return;

  waytator_video_player_pause(self->player);
  waytator_video_editor_set_annotating(self, TRUE);
  g_signal_emit(self, waytator_video_editor_signals[SIGNAL_PICK_TOOL], 0, WAYTATOR_TOOL_SELECT);
  waytator_video_annotate_choose(self->annotate, id);
  if (event != NULL && gdk_event_get_position(event, &self->clicked_x, &self->clicked_y)) {
    self->clicked_object = id;
    self->clicked_time = gdk_event_get_time(event);
  }
}

//what was picked on the rail: the tools to change it with come into the strip, and Select with them, so its options show
//rather than those of the next thing drawn
static void
waytator_video_editor_take_rail_selection(WaytatorVideoEditor *self)
{
  guint n;
  const guint *selected = waytator_video_timeline_get_selected_objects(self->timeline, &n);
  g_autofree guint *ids = g_memdup2(selected, n * sizeof(guint));

  if (n > 0) {
    if (!waytator_video_editor_can_annotate(self))
      return;
    waytator_video_editor_set_annotating(self, TRUE);
    //before the selection, which any other tool lets go of
    g_signal_emit(self, waytator_video_editor_signals[SIGNAL_PICK_TOOL], 0, WAYTATOR_TOOL_SELECT);
  }
  if (self->annotate != NULL)
    waytator_video_annotate_set_selected(self->annotate, ids, n);
}

//a click on a chip that brings the tools can move the timeline out from under the pointer, and the second click of a double
//one is still meant for the chip
static void
waytator_video_editor_take_rail_click(WaytatorVideoEditor *self)
{
  const gboolean annotated = self->annotating;
  guint n;

  waytator_video_editor_take_rail_selection(self);
  if (annotated || !self->annotating || waytator_video_timeline_get_selected_objects(self->timeline, &n) == NULL)
    return;

  self->clicked_object = waytator_video_timeline_get_selected_objects(self->timeline, &n)[0];
  self->clicked_x = self->released_x;
  self->clicked_y = self->released_y;
  self->clicked_time = self->released_time;
}

static void
waytator_video_editor_objects_selection_changed(WaytatorVideoTimeline *timeline,
                                                gpointer               user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);

  (void) timeline;

  //the tools take room from the timeline of a short window, which would move under the pointer that drags on it
  if (!self->telling_rail && !self->annotating && waytator_video_timeline_is_dragging_objects(timeline))
    self->rail_waits = TRUE;
  else if (!self->telling_rail)
    waytator_video_editor_take_rail_click(self);
  waytator_video_editor_update_controls(self);
}

static void
waytator_video_editor_objects_dropped(WaytatorVideoTimeline *timeline,
                                      gpointer               user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);

  (void) timeline;

  if (!self->rail_waits)
    return;

  self->rail_waits = FALSE;
  waytator_video_editor_take_rail_selection(self);
}

static void
waytator_video_editor_objects_clicked(WaytatorVideoTimeline *timeline,
                                      gpointer               user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);

  (void) timeline;

  waytator_video_editor_set_annotating(self, TRUE);
  //again for a chip that was selected already, for having just been drawn: now it is chosen by hand
  waytator_video_editor_take_rail_selection(self);
}

static void
waytator_video_editor_object_activated(WaytatorVideoTimeline *timeline,
                                       guint                  id,
                                       gpointer               user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);

  (void) timeline;

  if (self->annotating)
    waytator_video_annotate_write_object(self->annotate, id);
}

//while a saving export runs: when it replaces the opened video, the editor opens that again and an edit made
//meanwhile would be thrown away. playback and the timeline's selection stay, only the edit can't change
static void
waytator_video_editor_set_locked(WaytatorVideoEditor *self,
                                 gboolean             locked)
{
  waytator_video_editor_stop_adjusting(self);
  if (locked) {
    //a drag of objects puts them back, which a locked edit couldn't
    waytator_video_timeline_escape(self->timeline);
    waytator_video_editor_set_annotating(self, FALSE);
    waytator_video_editor_set_cropping(self, FALSE);
  }
  waytator_video_edit_set_locked(self->edit, locked);
  gtk_widget_set_sensitive(self->tools_group, !locked);
  //for undo and redo, which the lock turns off
  g_signal_emit(self, waytator_video_editor_signals[SIGNAL_CHANGED], 0);
}

void
waytator_video_editor_close(WaytatorVideoEditor *self)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self));

  //an export lasts only as long as the video it was started from: left running it would still replace the
  //original or take over the clipboard after the edit was thrown away
  if (self->export_cancellable != NULL)
    g_cancellable_cancel(self->export_cancellable);

  if (self->open_cancellable != NULL)
    g_cancellable_cancel(self->open_cancellable);
  g_clear_object(&self->open_cancellable);
  self->opening = FALSE;

  waytator_video_editor_stop_adjusting(self);
  waytator_video_editor_set_annotating(self, FALSE);
  waytator_video_editor_set_cropping(self, FALSE);
  if (self->annotate != NULL)
    waytator_video_annotate_set_edit(self->annotate, NULL);
  waytator_video_timeline_set_selection(self->timeline, 0, 0, WAYTATOR_VIDEO_RAIL_VIDEO);
  waytator_video_timeline_set_sources(self->timeline, NULL, NULL, NULL);
  //a chip that is still held brings no tools to a video that is gone
  self->rail_waits = FALSE;
  waytator_video_timeline_set_edit(self->timeline, NULL);
  waytator_video_view_set_texture(self->view, NULL, 0);
  waytator_video_view_set_edit(self->view, NULL);

  if (self->player != NULL) {
    g_signal_handlers_disconnect_by_data(self->player, self);
    g_clear_object(&self->player);
  }
  if (self->edit != NULL) {
    g_signal_handlers_disconnect_by_data(self->edit, self);
    g_clear_object(&self->edit);
  }
  if (self->thumbnails != NULL) {
    g_signal_handlers_disconnect_by_data(self->thumbnails, self->timeline);
    g_clear_object(&self->thumbnails);
  }
  if (self->waveform != NULL) {
    g_signal_handlers_disconnect_by_data(self->waveform, self->timeline);
    g_clear_object(&self->waveform);
  }
  if (self->proxy != NULL) {
    g_signal_handlers_disconnect_by_data(self->proxy, self);
    g_clear_object(&self->proxy);
  }
  gtk_widget_set_visible(GTK_WIDGET(self->optimize_label), FALSE);
  //the same edits on another video, or on this one once it is replaced, come out differently
  g_clear_pointer(&self->copy, waytator_video_copy_free);
  g_clear_pointer(&self->source, waytator_video_source_unref);
  if (self->copy_hold >= 0) {
    close(self->copy_hold);
    self->copy_hold = -1;
  }
  g_clear_object(&self->file);
  g_clear_pointer(&self->display_name, g_free);

  if (self->spool_path != NULL) {
    g_unlink(self->spool_path);
    g_clear_pointer(&self->spool_path, g_free);
  }
  if (self->spool_fd >= 0) {
    close(self->spool_fd);
    self->spool_fd = -1;
  }

  waytator_video_editor_set_loading(self, NULL);
  gtk_label_set_text(self->time_label, "");
}

//everything a video needs once its source is open. recorded is what it starts out with on it
static void
waytator_video_editor_take_source(WaytatorVideoEditor *self,
                                  WaytatorVideoSource *source,
                                  const GArray        *recorded)
{
  g_autoptr(WaytatorVideoState) state = NULL;

  self->source = source;
  self->edit = waytator_video_edit_new_with_objects(waytator_video_source_get_frames(source),
                                                    waytator_video_source_get_width(source),
                                                    waytator_video_source_get_height(source),
                                                    waytator_video_source_has_audio(source),
                                                    recorded);
  state = waytator_video_edit_get_state(self->edit);
  g_signal_connect(self->edit, "changed", G_CALLBACK(waytator_video_editor_edit_changed), self);

  self->player = waytator_video_player_new(source, state);
  waytator_video_player_attach(self->player, GTK_WIDGET(self->view));
  g_signal_connect(self->player, "frame", G_CALLBACK(waytator_video_editor_player_frame), self);
  g_signal_connect(self->player, "error", G_CALLBACK(waytator_video_editor_player_error), self);
  g_signal_connect(self->player, "notify::position", G_CALLBACK(waytator_video_editor_position_changed), self);
  g_signal_connect(self->player, "notify::playing", G_CALLBACK(waytator_video_editor_playing_changed), self);
  g_signal_connect(self->player, "notify::rate", G_CALLBACK(waytator_video_editor_rate_changed), self);

  waytator_video_view_set_edit(self->view, self->edit);
  waytator_video_view_set_orientation(self->view, waytator_video_source_get_orientation(source));
  if (self->annotate != NULL) {
    waytator_video_annotate_set_edit(self->annotate, self->edit);
    waytator_video_annotate_set_playhead(self->annotate, 0, FALSE);
  }

  {
    WaytatorSettings settings;

    waytator_settings_load(&settings);
    if (settings.video_optimize_media) {
      self->proxy = waytator_video_proxy_new(source, WAYTATOR_VIDEO_PROXY_SIZE);
      waytator_video_player_set_proxy(self->player, self->proxy);
      g_signal_connect(self->proxy, "notify::progress", G_CALLBACK(waytator_video_editor_proxy_progress), self);
      waytator_video_editor_proxy_progress(G_OBJECT(self->proxy), NULL, self);
    }
    waytator_settings_clear(&settings);
  }

  self->thumbnails = waytator_video_thumbnails_new(source, WAYTATOR_VIDEO_THUMBNAIL_HEIGHT);
  g_signal_connect(self->thumbnails, "updated", G_CALLBACK(waytator_video_editor_rails_updated), self->timeline);
  if (waytator_video_source_has_audio(source)) {
    self->waveform = waytator_video_waveform_new(source);
    g_signal_connect(self->waveform, "updated", G_CALLBACK(waytator_video_editor_rails_updated), self->timeline);
  }

  waytator_video_timeline_set_edit(self->timeline, self->edit);
  waytator_video_timeline_set_sources(self->timeline, &waytator_video_editor_sources, self, NULL);
  waytator_video_timeline_set_playhead(self->timeline, 0);
  waytator_video_timeline_zoom_fit(self->timeline);

  waytator_video_editor_set_loading(self, NULL);
  waytator_video_editor_rate_changed(NULL, NULL, self);
  waytator_video_editor_update_controls(self);
  waytator_video_editor_update_time(self);
  gtk_widget_grab_focus(GTK_WIDGET(self->view));
  g_signal_emit(self, waytator_video_editor_signals[SIGNAL_CHANGED], 0);
}

//a close or another open since has moved the editor on, and the one task is for is no longer wanted
static gboolean
waytator_video_editor_open_is_stale(WaytatorVideoEditor *self,
                                    GTask               *task)
{
  return GPOINTER_TO_UINT(g_task_get_task_data(task)) != self->open_serial || !self->opening;
}

//the shortcuts it was recorded with are measured, and it can be shown
static void
waytator_video_editor_recorded_made(GObject      *source_object,
                                    GAsyncResult *result,
                                    gpointer      user_data)
{
  g_autoptr(GTask) task = user_data;
  WaytatorVideoEditor *self = g_task_get_source_object(task);
  g_autoptr(GError) error = NULL;
  g_autoptr(GArray) recorded = waytator_recorded_objects_new_finish(result, &error);

  (void) source_object;

  if (waytator_video_editor_open_is_stale(self, task)) {
    g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_CANCELLED, "Opening another video instead");
    return;
  }
  if (recorded == NULL) {
    waytator_video_editor_close(self);
    g_task_return_error(task, g_steal_pointer(&error));
    return;
  }

  self->opening = FALSE;
  g_clear_object(&self->open_cancellable);
  waytator_video_editor_take_source(self, g_object_steal_data(G_OBJECT(task), "source"), recorded);
  g_task_return_boolean(task, TRUE);
}

static void
waytator_video_editor_source_opened(GObject      *source_object,
                                    GAsyncResult *result,
                                    gpointer      user_data)
{
  g_autoptr(GTask) task = user_data;
  WaytatorVideoEditor *self = g_task_get_source_object(task);
  g_autoptr(GError) error = NULL;
  WaytatorVideoSource *source;

  (void) source_object;

  source = waytator_video_source_open_finish(result, &error);
  if (waytator_video_editor_open_is_stale(self, task)) {
    g_clear_pointer(&source, waytator_video_source_unref);
    g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_CANCELLED, "Opening another video instead");
    return;
  }
  if (source == NULL) {
    waytator_video_editor_close(self);
    g_task_return_error(task, g_steal_pointer(&error));
    return;
  }

  g_object_set_data_full(G_OBJECT(task), "source", source, (GDestroyNotify) waytator_video_source_unref);
  waytator_recorded_objects_new_async(waytator_video_source_get_recorded_keys(source),
                                      waytator_video_source_get_frames(source),
                                      waytator_video_source_get_width(source),
                                      waytator_video_source_get_height(source),
                                      self->open_cancellable,
                                      waytator_video_editor_recorded_made,
                                      g_steal_pointer(&task));
}

static void
waytator_video_editor_open_path(WaytatorVideoEditor *self,
                                const char          *path,
                                GTask               *task)
{
  waytator_video_editor_set_loading(self, "Opening video…");
  g_task_set_task_data(task, GUINT_TO_POINTER(self->open_serial), NULL);
  waytator_video_source_open_async(path,
                                   self->open_cancellable,
                                   waytator_video_editor_source_opened,
                                   task);
}

//forgets what was open and gets ready for the next video
static void
waytator_video_editor_begin_open(WaytatorVideoEditor *self,
                                 GCancellable        *cancellable)
{
  waytator_video_editor_close(self);
  waytator_video_cache_sweep();
  self->open_serial++;
  self->opening = TRUE;
  self->open_cancellable = cancellable != NULL ? g_object_ref(cancellable) : g_cancellable_new();
}

void
waytator_video_editor_open_async(WaytatorVideoEditor *self,
                                 GFile               *file,
                                 GCancellable        *cancellable,
                                 GAsyncReadyCallback  callback,
                                 gpointer             user_data)
{
  g_autoptr(GTask) task = NULL;
  g_autofree char *path = NULL;

  g_return_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self));
  g_return_if_fail(G_IS_FILE(file));

  task = g_task_new(self, cancellable, callback, user_data);
  g_task_set_source_tag(task, waytator_video_editor_open_async);

  path = g_file_get_path(file);
  if (path == NULL) {
    g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "Only videos on this computer can be opened");
    return;
  }

  waytator_video_editor_begin_open(self, cancellable);
  self->copy_hold = waytator_video_cache_hold_copy(path);
  self->file = g_object_ref(file);
  self->display_name = g_file_get_basename(file);
  waytator_video_editor_open_path(self, path, g_steal_pointer(&task));
}

gboolean
waytator_video_editor_open_finish(WaytatorVideoEditor *self,
                                  GAsyncResult        *result,
                                  GError             **error)
{
  g_return_val_if_fail(g_task_is_valid(result, self), FALSE);

  return g_task_propagate_boolean(G_TASK(result), error);
}

static void
waytator_video_editor_spooled(GObject      *source_object,
                              GAsyncResult *result,
                              gpointer      user_data)
{
  g_autoptr(GTask) task = user_data;
  WaytatorVideoEditor *self = g_task_get_source_object(task);
  g_autoptr(GError) error = NULL;

  if (g_output_stream_splice_finish(G_OUTPUT_STREAM(source_object), result, &error) < 0) {
    if (!waytator_video_editor_open_is_stale(self, task))
      waytator_video_editor_close(self);
    g_task_return_error(task, g_steal_pointer(&error));
    return;
  }
  if (waytator_video_editor_open_is_stale(self, task)) {
    g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_CANCELLED, "Opening another video instead");
    return;
  }

  waytator_video_editor_open_path(self, self->spool_path, g_steal_pointer(&task));
}

void
waytator_video_editor_open_stream_async(WaytatorVideoEditor *self,
                                        GInputStream        *stream,
                                        GBytes              *head,
                                        const char          *display_name,
                                        GCancellable        *cancellable,
                                        GAsyncReadyCallback  callback,
                                        gpointer             user_data)
{
  g_autoptr(GTask) task = NULL;
  g_autoptr(GError) error = NULL;
  g_autoptr(GOutputStream) output = NULL;
  gsize head_size = 0;
  const guint8 *head_data = head != NULL ? g_bytes_get_data(head, &head_size) : NULL;

  g_return_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self));
  g_return_if_fail(G_IS_INPUT_STREAM(stream));

  task = g_task_new(self, cancellable, callback, user_data);
  g_task_set_source_tag(task, waytator_video_editor_open_stream_async);
  waytator_video_editor_begin_open(self, cancellable);
  self->display_name = g_strdup(display_name != NULL ? display_name : "Video");

  //the cache folder rather than the temporary one, which is often memory, and a recording can be long
  self->spool_fd = waytator_video_cache_create("piped-", &self->spool_path);
  if (self->spool_fd < 0) {
    g_autofree char *folder = g_build_filename(g_get_user_cache_dir(), "waytator", NULL);
    const int saved_errno = errno;

    waytator_video_editor_close(self);
    g_task_return_new_error(task, G_IO_ERROR, g_io_error_from_errno(saved_errno),
                            "Could not make room for the video in %s: %s", folder, g_strerror(saved_errno));
    return;
  }

  //written through the descriptor that holds the file, the stream leaves it open
  output = g_unix_output_stream_new(self->spool_fd, FALSE);
  if (head_size > 0 && !g_output_stream_write_all(output, head_data, head_size, NULL, self->open_cancellable, &error)) {
    waytator_video_editor_close(self);
    g_task_return_error(task, g_steal_pointer(&error));
    return;
  }

  g_task_set_task_data(task, GUINT_TO_POINTER(self->open_serial), NULL);
  waytator_video_editor_set_loading(self, "Receiving video…");
  g_output_stream_splice_async(output,
                               stream,
                               G_OUTPUT_STREAM_SPLICE_CLOSE_TARGET,
                               G_PRIORITY_DEFAULT,
                               self->open_cancellable,
                               waytator_video_editor_spooled,
                               g_steal_pointer(&task));
}

gboolean
waytator_video_editor_handles_file(GFile *file)
{
  g_autoptr(GFileInfo) info = NULL;
  const char *content_type;

  info = g_file_query_info(file, G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE, G_FILE_QUERY_INFO_NONE, NULL, NULL);
  content_type = info != NULL ? g_file_info_get_content_type(info) : NULL;
  if (content_type == NULL)
    return FALSE;

  return g_content_type_is_mime_type(content_type, "video/*");
}

gboolean
waytator_video_editor_handles_data(GBytes *head)
{
  g_autofree char *content_type = NULL;
  gsize size;
  const guchar *data = g_bytes_get_data(head, &size);

  content_type = g_content_type_guess(NULL, data, size, NULL);
  //Matroska's header can't tell video from audio, so without a file name it guesses the bare container type
  return g_content_type_is_mime_type(content_type, "video/*") ||
         g_content_type_is_a(content_type, "application/x-matroska");
}

gboolean
waytator_video_editor_is_open(WaytatorVideoEditor *self)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self), FALSE);

  return self->opening || self->edit != NULL;
}

WaytatorVideoEdit *
waytator_video_editor_get_edit(WaytatorVideoEditor *self)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self), NULL);

  return self->edit;
}

GFile *
waytator_video_editor_get_file(WaytatorVideoEditor *self)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self), NULL);

  return self->file;
}

const char *
waytator_video_editor_get_display_name(WaytatorVideoEditor *self)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self), NULL);

  return self->display_name;
}

gboolean
waytator_video_editor_has_unsaved_changes(WaytatorVideoEditor *self)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self), FALSE);

  return self->edit != NULL && waytator_video_edit_has_unsaved_changes(self->edit);
}

void
waytator_video_editor_set_top_inset(WaytatorVideoEditor *self,
                                    int                  inset)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self));

  //only the picture moves down, what floats over it keeps the whole of the editor
  gtk_widget_set_margin_top(GTK_WIDGET(self->view), MAX(inset, 0));
  gtk_widget_set_margin_top(GTK_WIDGET(self->scope_pill), MAX(inset, 0));
}

void
waytator_video_editor_undo(WaytatorVideoEditor *self)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self));

  //the newest thing done is the drag or the stroke that is still going on
  if (self->annotate != NULL && waytator_video_annotate_is_busy(self->annotate)) {
    waytator_video_annotate_cancel(self->annotate);
    return;
  }

  waytator_video_editor_settle_changes(self);
  if (self->edit != NULL)
    waytator_video_edit_undo(self->edit);
}

void
waytator_video_editor_redo(WaytatorVideoEditor *self)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self));

  waytator_video_editor_settle_changes(self);
  if (self->edit != NULL)
    waytator_video_edit_redo(self->edit);
}

static gint64
waytator_video_editor_position(WaytatorVideoEditor *self)
{
  return self->player != NULL ? waytator_video_player_get_position(self->player) : 0;
}

//L plays, then faster each time, and J the same backwards. either one turns playback round
static void
waytator_video_editor_shuttle(WaytatorVideoEditor *self,
                              int                  direction)
{
  const double rate = waytator_video_player_get_rate(self->player);
  double next;

  if (!waytator_video_player_get_playing(self->player) || (rate > 0) != (direction > 0))
    next = direction;
  else
    next = CLAMP(rate * 2.0, -WAYTATOR_VIDEO_MAX_SHUTTLE, WAYTATOR_VIDEO_MAX_SHUTTLE);

  waytator_video_player_set_rate(self->player, next);
  waytator_video_player_play(self->player);
}

//jumps to the start of the segment before or after the playhead
static void
waytator_video_editor_jump_edge(WaytatorVideoEditor *self,
                                int                  direction)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_editor_state(self);
  const gint64 position = waytator_video_editor_position(self);
  const guint n = waytator_video_state_get_n_segments(state);
  gint64 target = direction > 0 ? waytator_video_state_get_duration(state) : 0;

  for (guint i = 0; i <= n; i++) {
    const gint64 edge = waytator_video_state_get_segment_start(state, i);

    if (direction > 0 && edge > position) {
      target = edge;
      break;
    }
    if (direction < 0 && edge < position)
      target = edge;
  }

  waytator_video_player_seek(self->player, target, FALSE);
}

static void
waytator_video_editor_mark(WaytatorVideoEditor *self,
                           gboolean             in)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_editor_state(self);
  const gint64 position = waytator_video_editor_position(self);
  const gint64 duration = waytator_video_state_get_duration(state);
  gint64 start;
  gint64 end;
  WaytatorVideoRail rail;

  waytator_video_timeline_get_selection(self->timeline, &start, &end, &rail);
  if (in) {
    start = position;
    if (end <= start)
      end = duration;
  } else {
    //the frame under the playhead is the last one kept
    end = waytator_video_state_step_time(state, waytator_video_state_time_step(state, position) + 1);
    if (end <= position)
      end = duration;
    if (start >= end)
      start = 0;
  }

  waytator_video_timeline_set_selection(self->timeline, start, end, rail);
}

static void
waytator_video_editor_action(GtkWidget  *widget,
                             const char *action_name,
                             GVariant   *parameter)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(widget);
  g_autoptr(WaytatorVideoState) state = waytator_video_editor_state(self);
  const char *name = action_name + strlen("video.");

  if (state == NULL || self->player == NULL)
    return;

  waytator_video_editor_settle_changes(self);
  if (g_str_equal(name, "play-pause")) {
    if (waytator_video_player_get_playing(self->player))
      waytator_video_player_pause(self->player);
    else
      waytator_video_player_play(self->player);
  } else if (g_str_equal(name, "step-back")) {
    waytator_video_player_step(self->player, -1);
  } else if (g_str_equal(name, "step-forward")) {
    waytator_video_player_step(self->player, 1);
  } else if (g_str_equal(name, "go-start")) {
    waytator_video_player_seek(self->player, 0, FALSE);
  } else if (g_str_equal(name, "go-end")) {
    waytator_video_player_seek(self->player, waytator_video_state_get_duration(state), FALSE);
  } else if (g_str_equal(name, "rate")) {
    waytator_video_player_set_rate(self->player, g_variant_get_double(parameter));
  } else if (g_str_equal(name, "split")) {
    waytator_video_edit_split(self->edit, waytator_video_editor_position(self));
  } else if (g_str_equal(name, "delete")) {
    g_autoptr(GArray) spans = NULL;
    gboolean removed = FALSE;

    //footage is never cut while objects are what is selected
    if (waytator_video_editor_delete_objects(self) || !waytator_video_editor_get_scope(self, state, &spans))
      return;

    //the last first, so the ones before stay where they are
    waytator_video_edit_begin_group(self->edit);
    for (guint i = spans->len; i-- > 0;) {
      const WaytatorVideoSpan *span = &g_array_index(spans, WaytatorVideoSpan, i);

      removed |= waytator_video_edit_remove(self->edit, span->start, span->end);
    }
    waytator_video_edit_end_group(self->edit);
    if (removed) {
      waytator_video_timeline_set_selection(self->timeline, 0, 0, WAYTATOR_VIDEO_RAIL_VIDEO);
      waytator_video_player_seek(self->player, g_array_index(spans, WaytatorVideoSpan, 0).start, FALSE);
    }
  } else if (g_str_equal(name, "join")) {
    g_autoptr(GArray) spans = NULL;
    const gboolean selection = waytator_video_editor_get_scope(self, state, &spans);
    const guint join = waytator_video_editor_join_point(state, spans, selection);
    WaytatorVideoRail rail;

    waytator_video_timeline_get_selection(self->timeline, NULL, NULL, &rail);
    if (join > 0 && waytator_video_edit_join(self->edit, join))
      waytator_video_timeline_set_selection(self->timeline,
                                            g_array_index(spans, WaytatorVideoSpan, 0).start,
                                            g_array_index(spans, WaytatorVideoSpan, 1).end,
                                            rail);
  } else if (g_str_equal(name, "rotate")) {
    waytator_video_edit_set_rotation(self->edit, waytator_video_state_get_rotation(state) + 3);
  } else if (g_str_equal(name, "reset-transform")) {
    const WaytatorVideoCrop whole = {
      0,
      0,
      waytator_video_state_get_source_width(state),
      waytator_video_state_get_source_height(state),
    };

    waytator_video_edit_set_crop(self->edit, &whole);
  } else if (g_str_equal(name, "zoom-in")) {
    waytator_video_timeline_zoom_in(self->timeline);
  } else if (g_str_equal(name, "zoom-out")) {
    waytator_video_timeline_zoom_out(self->timeline);
  } else if (g_str_equal(name, "zoom-fit")) {
    waytator_video_timeline_zoom_fit(self->timeline);
  } else if (g_str_equal(name, "cancel-export")) {
    if (self->export_cancellable != NULL)
      g_cancellable_cancel(self->export_cancellable);
  }
}

static void
waytator_video_editor_export_progress(double   fraction,
                                      gpointer user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);

  gtk_progress_bar_set_fraction(self->export_progress, fraction);
}

typedef struct {
  WaytatorVideoState *state;
  guint open_serial;
  //for Copy, what to remember once it is made
  WaytatorVideoCopy *copy;
  //Copy's file won't last, so it doesn't make the edit saved
  gboolean saves;
} WaytatorVideoEditorExport;

static void
waytator_video_editor_export_free(WaytatorVideoEditorExport *export)
{
  waytator_video_state_unref(export->state);
  g_clear_pointer(&export->copy, waytator_video_copy_free);
  g_free(export);
}

static void
waytator_video_editor_exported(GObject      *source_object,
                               GAsyncResult *result,
                               gpointer      user_data)
{
  g_autoptr(GTask) task = user_data;
  WaytatorVideoEditor *self = g_task_get_source_object(task);
  WaytatorVideoEditorExport *export = g_task_get_task_data(task);
  g_autoptr(GError) error = NULL;

  (void) source_object;

  g_clear_object(&self->export_cancellable);
  gtk_widget_set_visible(self->export_bar, FALSE);
  if (export->saves && self->edit != NULL && export->open_serial == self->open_serial)
    waytator_video_editor_set_locked(self, FALSE);
  if (!waytator_video_export_finish(result, &error)) {
    if (export->copy != NULL) {
      g_autofree char *path = g_file_get_path(waytator_video_copy_get_file(export->copy));

      waytator_video_cache_abandon_copy(path);
    }
    g_task_return_error(task, g_steal_pointer(&error));
    return;
  }

  //a cancel can arrive too late to stop the export, and what it made is not of whatever is open by now
  if (export->copy != NULL && self->edit != NULL && export->open_serial == self->open_serial) {
    g_clear_pointer(&self->copy, waytator_video_copy_free);
    self->copy = g_steal_pointer(&export->copy);
  }

  //what was saved is the edit as it was when saving started, a change made meanwhile stays unsaved
  if (self->edit != NULL) {
    g_autoptr(WaytatorVideoState) now = waytator_video_edit_get_state(self->edit);

    if (export->saves && now == export->state)
      waytator_video_edit_mark_saved(self->edit);
  }
  g_task_return_boolean(task, TRUE);
}

static void
waytator_video_editor_start_export(WaytatorVideoEditor        *self,
                                   const WaytatorVideoProfile *profile,
                                   GFile                      *file,
                                   GFile                      *replaces,
                                   gboolean                    copy,
                                   GAsyncReadyCallback         callback,
                                   gpointer                    user_data)
{
  g_autoptr(GTask) task = NULL;
  g_autofree char *label = NULL;
  WaytatorVideoEditorExport *export;

  g_return_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self));

  task = g_task_new(self, NULL, callback, user_data);
  g_task_set_source_tag(task, waytator_video_editor_export_async);
  if (self->edit == NULL || self->export_cancellable != NULL) {
    g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_BUSY, "The video is already being exported");
    return;
  }

  //what is still being written or changed goes into the file too
  waytator_video_editor_settle(self);
  export = g_new0(WaytatorVideoEditorExport, 1);
  export->state = waytator_video_edit_get_state(self->edit);
  export->open_serial = self->open_serial;
  export->copy = copy ? waytator_video_copy_new(export->state, profile, file) : NULL;
  export->saves = !copy;
  g_task_set_task_data(task, export, (GDestroyNotify) waytator_video_editor_export_free);
  //Copy never replaces the opened video, so editing can carry on through it
  if (export->saves)
    waytator_video_editor_set_locked(self, TRUE);
  self->export_cancellable = g_cancellable_new();
  label = g_strdup_printf("Exporting as %s", profile->name);
  gtk_label_set_text(self->export_label, label);
  gtk_progress_bar_set_fraction(self->export_progress, 0.0);
  gtk_widget_set_visible(self->export_bar, TRUE);
  waytator_video_export_async(self->source,
                              export->state,
                              profile,
                              file,
                              replaces,
                              self->export_cancellable,
                              waytator_video_editor_export_progress,
                              self,
                              waytator_video_editor_exported,
                              g_steal_pointer(&task));
}

void
waytator_video_editor_export_async(WaytatorVideoEditor        *self,
                                   const WaytatorVideoProfile *profile,
                                   GFile                      *file,
                                   GFile                      *replaces,
                                   GAsyncReadyCallback         callback,
                                   gpointer                    user_data)
{
  waytator_video_editor_start_export(self, profile, file, replaces, FALSE, callback, user_data);
}

void
waytator_video_editor_export_copy_async(WaytatorVideoEditor        *self,
                                        const WaytatorVideoProfile *profile,
                                        GFile                      *file,
                                        GAsyncReadyCallback         callback,
                                        gpointer                    user_data)
{
  waytator_video_editor_start_export(self, profile, file, NULL, TRUE, callback, user_data);
}

GFile *
waytator_video_editor_reuse_copy(WaytatorVideoEditor        *self,
                                 const WaytatorVideoProfile *profile)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_editor_state(self);

  g_return_val_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self), NULL);

  if (state == NULL || self->copy == NULL)
    return NULL;

  return waytator_video_copy_reuse(self->copy, state, profile);
}

gboolean
waytator_video_editor_copy_is_current(WaytatorVideoEditor *self)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_editor_state(self);

  g_return_val_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self), FALSE);

  return state != NULL && self->copy != NULL && waytator_video_copy_is_of(self->copy, state);
}

gboolean
waytator_video_editor_export_finish(WaytatorVideoEditor *self,
                                    GAsyncResult        *result,
                                    GError             **error)
{
  g_return_val_if_fail(g_task_is_valid(result, self), FALSE);

  return g_task_propagate_boolean(G_TASK(result), error);
}

gboolean
waytator_video_editor_is_exporting(WaytatorVideoEditor *self)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self), FALSE);

  return self->export_cancellable != NULL;
}

static void
waytator_video_editor_flip_horizontal_toggled(GtkToggleButton *button,
                                              gpointer         user_data)
{
  const WaytatorVideoSegment values = { .flip_horizontal = gtk_toggle_button_get_active(button) };

  waytator_video_editor_apply(WAYTATOR_VIDEO_EDITOR(user_data), &values, WAYTATOR_VIDEO_FIELD_FLIP_HORIZONTAL);
}

static void
waytator_video_editor_flip_vertical_toggled(GtkToggleButton *button,
                                            gpointer         user_data)
{
  const WaytatorVideoSegment values = { .flip_vertical = gtk_toggle_button_get_active(button) };

  waytator_video_editor_apply(WAYTATOR_VIDEO_EDITOR(user_data), &values, WAYTATOR_VIDEO_FIELD_FLIP_VERTICAL);
}

static void
waytator_video_editor_annotate_toggled(GtkToggleButton *button,
                                       gpointer         user_data)
{
  waytator_video_editor_set_annotating(WAYTATOR_VIDEO_EDITOR(user_data), gtk_toggle_button_get_active(button));
}

static void
waytator_video_editor_transform_toggled(GtkToggleButton *button,
                                        gpointer         user_data)
{
  waytator_video_editor_set_cropping(WAYTATOR_VIDEO_EDITOR(user_data), gtk_toggle_button_get_active(button));
}

//a slider's changes undo as one, from when it is first moved until another control is used or its popover
//closes, rather than one step for every position it passed through
static void
waytator_video_editor_stop_adjusting(WaytatorVideoEditor *self)
{
  if (self->adjusting == NULL)
    return;

  self->adjusting = NULL;
  g_clear_handle_id(&self->restyle_id, g_source_remove);
  if (self->edit != NULL)
    waytator_video_edit_end_group(self->edit);
}

static void
waytator_video_editor_adjust(WaytatorVideoEditor *self,
                             GtkWidget           *slider)
{
  if (self->adjusting == slider || self->edit == NULL)
    return;

  waytator_video_editor_settle_changes(self);
  waytator_video_edit_begin_group(self->edit);
  self->adjusting = slider;
}

static void
waytator_video_editor_popover_closed(GtkPopover *popover,
                                     gpointer    user_data)
{
  (void) popover;

  waytator_video_editor_stop_adjusting(WAYTATOR_VIDEO_EDITOR(user_data));
}

//the slider runs over the speed's logarithm, so slowing down to half takes as much room as speeding up to
//twice, and it stops at speeds people pick. a key or the wheel that would land on the same one goes on to the
//next
static gboolean
waytator_video_editor_speed_slid(GtkRange      *range,
                                 GtkScrollType  scroll,
                                 double         value,
                                 gpointer       user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);
  const double current = gtk_range_get_value(range);
  WaytatorVideoSegment values = { 0 };
  guint nearest = 0;

  for (guint i = 1; i < G_N_ELEMENTS(waytator_video_speed_steps); i++) {
    if (fabs(log2(waytator_video_speed_steps[i]) - value) < fabs(log2(waytator_video_speed_steps[nearest]) - value))
      nearest = i;
  }
  if (fabs(log2(waytator_video_speed_steps[nearest]) - current) < 1e-9 && scroll != GTK_SCROLL_JUMP) {
    if (value > current && nearest + 1 < G_N_ELEMENTS(waytator_video_speed_steps))
      nearest++;
    else if (value < current && nearest > 0)
      nearest--;
  }
  //normal speed holds on to the pointer a little, it is the one most often gone back to
  if (scroll == GTK_SCROLL_JUMP && fabs(value) < 0.1)
    values.speed = 1.0;
  else
    values.speed = waytator_video_speed_steps[nearest];

  gtk_range_set_value(range, log2(values.speed));
  waytator_video_editor_adjust(self, GTK_WIDGET(range));
  waytator_video_editor_apply(self, &values, WAYTATOR_VIDEO_FIELD_SPEED);
  return TRUE;
}

//half a decibel at a time, and the volume as it was holds on to the pointer a little
static gboolean
waytator_video_editor_volume_slid(GtkRange      *range,
                                  GtkScrollType  scroll,
                                  double         value,
                                  gpointer       user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);
  WaytatorVideoSegment values = { 0 };

  values.volume = CLAMP(round(value * 2) / 2, WAYTATOR_VIDEO_MIN_VOLUME, WAYTATOR_VIDEO_MAX_VOLUME);
  if (scroll == GTK_SCROLL_JUMP && fabs(values.volume) < 1)
    values.volume = 0;

  gtk_range_set_value(range, values.volume);
  waytator_video_editor_adjust(self, GTK_WIDGET(range));
  waytator_video_editor_apply(self, &values, WAYTATOR_VIDEO_FIELD_VOLUME);
  return TRUE;
}

//whole semitones
static gboolean
waytator_video_editor_pitch_slid(GtkRange      *range,
                                 GtkScrollType  scroll,
                                 double         value,
                                 gpointer       user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);
  WaytatorVideoSegment values = { 0 };

  (void) scroll;

  values.pitch = CLAMP(round(value), gtk_adjustment_get_lower(gtk_range_get_adjustment(range)),
                       gtk_adjustment_get_upper(gtk_range_get_adjustment(range)));
  gtk_range_set_value(range, values.pitch);
  waytator_video_editor_adjust(self, GTK_WIDGET(range));
  waytator_video_editor_apply(self, &values, WAYTATOR_VIDEO_FIELD_PITCH);
  return TRUE;
}

static void
waytator_video_editor_mute_changed(GObject    *object,
                                   GParamSpec *pspec,
                                   gpointer    user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);
  const WaytatorVideoSegment values = { .mute = gtk_switch_get_active(GTK_SWITCH(object)) };

  (void) pspec;

  if (self->updating)
    return;

  waytator_video_editor_stop_adjusting(self);
  waytator_video_editor_apply(self, &values, WAYTATOR_VIDEO_FIELD_MUTE);
}

static void
waytator_video_editor_pitch_follows_changed(GObject    *object,
                                            GParamSpec *pspec,
                                            gpointer    user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);
  const WaytatorVideoSegment values = { .pitch_follows_speed = gtk_switch_get_active(GTK_SWITCH(object)) };

  (void) pspec;

  if (self->updating)
    return;

  waytator_video_editor_stop_adjusting(self);
  waytator_video_editor_apply(self, &values, WAYTATOR_VIDEO_FIELD_PITCH_FOLLOWS_SPEED);
}

//what the keys do that the editor has for itself
typedef enum {
  WAYTATOR_VIDEO_KEY_NONE,
  WAYTATOR_VIDEO_KEY_SELECT_ALL,
  WAYTATOR_VIDEO_KEY_PLAY_PAUSE,
  WAYTATOR_VIDEO_KEY_PAUSE,
  WAYTATOR_VIDEO_KEY_SHUTTLE_FORWARD,
  WAYTATOR_VIDEO_KEY_SHUTTLE_BACK,
  WAYTATOR_VIDEO_KEY_STEP_FORWARD,
  WAYTATOR_VIDEO_KEY_STEP_BACK,
  WAYTATOR_VIDEO_KEY_START,
  WAYTATOR_VIDEO_KEY_END,
  WAYTATOR_VIDEO_KEY_EDGE_BEFORE,
  WAYTATOR_VIDEO_KEY_EDGE_AFTER,
  WAYTATOR_VIDEO_KEY_SPLIT,
  WAYTATOR_VIDEO_KEY_DELETE,
  WAYTATOR_VIDEO_KEY_MARK_IN,
  WAYTATOR_VIDEO_KEY_MARK_OUT,
  WAYTATOR_VIDEO_KEY_MUTE,
  WAYTATOR_VIDEO_KEY_CROP,
  WAYTATOR_VIDEO_KEY_ESCAPE,
} WaytatorVideoKey;

static WaytatorVideoKey
waytator_video_editor_get_key(guint           keyval,
                              GdkModifierType state)
{
  const GdkModifierType modifiers = state & gtk_accelerator_get_default_mod_mask();

  //the capitals of the letters below, and not what else GDK has as a capital of one, like that with a dot over the I
  if (keyval >= GDK_KEY_A && keyval <= GDK_KEY_Z)
    keyval = gdk_keyval_to_lower(keyval);
  if (modifiers == GDK_CONTROL_MASK)
    return keyval == GDK_KEY_a ? WAYTATOR_VIDEO_KEY_SELECT_ALL : WAYTATOR_VIDEO_KEY_NONE;
  if (modifiers != 0 && modifiers != GDK_SHIFT_MASK)
    return WAYTATOR_VIDEO_KEY_NONE;

  switch (keyval) {
  case GDK_KEY_space:
    return WAYTATOR_VIDEO_KEY_PLAY_PAUSE;
  case GDK_KEY_k:
    return WAYTATOR_VIDEO_KEY_PAUSE;
  case GDK_KEY_l:
    return WAYTATOR_VIDEO_KEY_SHUTTLE_FORWARD;
  case GDK_KEY_j:
    return WAYTATOR_VIDEO_KEY_SHUTTLE_BACK;
  case GDK_KEY_Right:
    return WAYTATOR_VIDEO_KEY_STEP_FORWARD;
  case GDK_KEY_Left:
    return WAYTATOR_VIDEO_KEY_STEP_BACK;
  case GDK_KEY_Home:
    return WAYTATOR_VIDEO_KEY_START;
  case GDK_KEY_End:
    return WAYTATOR_VIDEO_KEY_END;
  case GDK_KEY_Up:
    return WAYTATOR_VIDEO_KEY_EDGE_BEFORE;
  case GDK_KEY_Down:
    return WAYTATOR_VIDEO_KEY_EDGE_AFTER;
  case GDK_KEY_s:
    return WAYTATOR_VIDEO_KEY_SPLIT;
  case GDK_KEY_Delete:
  case GDK_KEY_KP_Delete:
  case GDK_KEY_BackSpace:
    return WAYTATOR_VIDEO_KEY_DELETE;
  case GDK_KEY_i:
    return WAYTATOR_VIDEO_KEY_MARK_IN;
  case GDK_KEY_o:
    return WAYTATOR_VIDEO_KEY_MARK_OUT;
  case GDK_KEY_m:
    return WAYTATOR_VIDEO_KEY_MUTE;
  case GDK_KEY_c:
    return WAYTATOR_VIDEO_KEY_CROP;
  case GDK_KEY_Escape:
    return WAYTATOR_VIDEO_KEY_ESCAPE;
  default:
    return WAYTATOR_VIDEO_KEY_NONE;
  }
}

gboolean
waytator_video_editor_claims_key(guint           keyval,
                                 GdkModifierType state)
{
  return waytator_video_editor_get_key(keyval, state) != WAYTATOR_VIDEO_KEY_NONE;
}

//Alt and an arrow moves what is selected, plain arrows always move the playhead
static gboolean
waytator_video_editor_nudge(WaytatorVideoEditor *self,
                            guint                keyval,
                            GdkModifierType      modifiers)
{
  const int pixels = (modifiers & GDK_SHIFT_MASK) != 0 ? 10 : 1;

  if (!self->annotating || (modifiers & ~GDK_SHIFT_MASK) != GDK_ALT_MASK)
    return FALSE;

  if (self->adjusting != NULL)
    waytator_video_editor_stop_adjusting(self);
  switch (keyval) {
  case GDK_KEY_Left:
    return waytator_video_annotate_nudge(self->annotate, -pixels, 0);
  case GDK_KEY_Right:
    return waytator_video_annotate_nudge(self->annotate, pixels, 0);
  case GDK_KEY_Up:
    return waytator_video_annotate_nudge(self->annotate, 0, -pixels);
  case GDK_KEY_Down:
    return waytator_video_annotate_nudge(self->annotate, 0, pixels);
  default:
    return FALSE;
  }
}

void
waytator_video_editor_release_key(WaytatorVideoEditor *self,
                                  guint                keyval)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self));

  if (self->annotate != NULL && (keyval == GDK_KEY_Alt_L || keyval == GDK_KEY_Alt_R))
    waytator_video_annotate_settle(self->annotate);
}

//one level back at a time: a drag, what is selected on the video, annotating, cropping, the selected footage
static gboolean
waytator_video_editor_escape(WaytatorVideoEditor *self)
{
  if (waytator_video_timeline_escape(self->timeline))
    return TRUE;
  if (self->annotating) {
    if (!waytator_video_annotate_escape(self->annotate))
      waytator_video_editor_set_annotating(self, FALSE);
    return TRUE;
  }
  if (self->cropping) {
    waytator_video_editor_set_cropping(self, FALSE);
    return TRUE;
  }
  if (waytator_video_timeline_get_n_ranges(self->timeline) > 0) {
    waytator_video_timeline_set_selection(self->timeline, 0, 0, WAYTATOR_VIDEO_RAIL_VIDEO);
    return TRUE;
  }
  return FALSE;
}

//the words that are selected, or new ones where the last were. a second one right on top of the first is never meant
static gboolean
waytator_video_editor_write(WaytatorVideoEditor *self)
{
  guint n;
  const guint *ids;

  if (!self->annotating)
    return FALSE;

  ids = waytator_video_annotate_get_selected(self->annotate, &n);
  if (n == 1 && !waytator_video_annotate_is_busy(self->annotate)
      && waytator_video_annotate_write_object(self->annotate, ids[0]))
    return TRUE;
  return waytator_video_annotate_write_new(self->annotate);
}

gboolean
waytator_video_editor_handle_key(WaytatorVideoEditor *self,
                                 guint                keyval,
                                 GdkModifierType      state)
{
  const GdkModifierType modifiers = state & gtk_accelerator_get_default_mod_mask();
  g_autoptr(WaytatorVideoState) video = NULL;

  g_return_val_if_fail(WAYTATOR_IS_VIDEO_EDITOR(self), FALSE);

  if (self->player == NULL)
    return FALSE;

  if (waytator_video_editor_nudge(self, keyval, modifiers))
    return TRUE;
  if (modifiers == 0 && (keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter))
    return waytator_video_editor_write(self);
  video = waytator_video_editor_state(self);
  //without a default, so the compiler tells of a key that is missing here
  switch (waytator_video_editor_get_key(keyval, state)) {
  case WAYTATOR_VIDEO_KEY_NONE:
    return FALSE;
  case WAYTATOR_VIDEO_KEY_SELECT_ALL:
    //the footage while annotating would be out of sight of the tools for it
    if (self->annotating) {
      waytator_video_timeline_select_all_objects(self->timeline);
      //which says nothing when all of them already were, for having just been drawn
      waytator_video_editor_take_rail_selection(self);
      return TRUE;
    }
    waytator_video_timeline_set_selection(self->timeline, 0, waytator_video_state_get_duration(video),
                                          WAYTATOR_VIDEO_RAIL_VIDEO);
    return TRUE;
  case WAYTATOR_VIDEO_KEY_PLAY_PAUSE:
    gtk_widget_activate_action(GTK_WIDGET(self), "video.play-pause", NULL);
    return TRUE;
  case WAYTATOR_VIDEO_KEY_PAUSE:
    waytator_video_player_pause(self->player);
    return TRUE;
  case WAYTATOR_VIDEO_KEY_SHUTTLE_FORWARD:
    waytator_video_editor_shuttle(self, 1);
    return TRUE;
  case WAYTATOR_VIDEO_KEY_SHUTTLE_BACK:
    waytator_video_editor_shuttle(self, -1);
    return TRUE;
  case WAYTATOR_VIDEO_KEY_STEP_FORWARD:
  case WAYTATOR_VIDEO_KEY_STEP_BACK: {
    const int direction = keyval == GDK_KEY_Right ? 1 : -1;

    //shift goes a second at a time
    if (modifiers == GDK_SHIFT_MASK)
      waytator_video_player_seek(self->player,
                                 waytator_video_editor_position(self) + direction * WAYTATOR_VIDEO_SECOND,
                                 FALSE);
    else
      waytator_video_player_step(self->player, direction);
    return TRUE;
  }
  case WAYTATOR_VIDEO_KEY_START:
    gtk_widget_activate_action(GTK_WIDGET(self), "video.go-start", NULL);
    return TRUE;
  case WAYTATOR_VIDEO_KEY_END:
    gtk_widget_activate_action(GTK_WIDGET(self), "video.go-end", NULL);
    return TRUE;
  case WAYTATOR_VIDEO_KEY_EDGE_BEFORE:
    waytator_video_editor_jump_edge(self, -1);
    return TRUE;
  case WAYTATOR_VIDEO_KEY_EDGE_AFTER:
    waytator_video_editor_jump_edge(self, 1);
    return TRUE;
  case WAYTATOR_VIDEO_KEY_SPLIT:
    gtk_widget_activate_action(GTK_WIDGET(self), self->joins ? "video.join" : "video.split", NULL);
    return TRUE;
  case WAYTATOR_VIDEO_KEY_DELETE:
    gtk_widget_activate_action(GTK_WIDGET(self), "video.delete", NULL);
    return TRUE;
  case WAYTATOR_VIDEO_KEY_MARK_IN:
    waytator_video_editor_mark(self, TRUE);
    return TRUE;
  case WAYTATOR_VIDEO_KEY_MARK_OUT:
    waytator_video_editor_mark(self, FALSE);
    return TRUE;
  case WAYTATOR_VIDEO_KEY_MUTE:
    waytator_video_editor_settle_changes(self);
    if (gtk_widget_get_sensitive(GTK_WIDGET(self->sound_button)))
      gtk_switch_set_active(self->mute_switch, !gtk_switch_get_active(self->mute_switch));
    return TRUE;
  case WAYTATOR_VIDEO_KEY_CROP:
    waytator_video_editor_set_cropping(self, !self->cropping);
    return TRUE;
  case WAYTATOR_VIDEO_KEY_ESCAPE:
    return waytator_video_editor_escape(self);
  }

  g_return_val_if_reached(FALSE);
}

//the picture has the keyboard in here
static gboolean
waytator_video_editor_grab_focus(GtkWidget *widget)
{
  return gtk_widget_grab_focus(GTK_WIDGET(WAYTATOR_VIDEO_EDITOR(widget)->view));
}

static int
waytator_video_editor_width_of(GtkWidget *widget)
{
  int width;

  waytator_video_controls_width(widget, NULL, &width);
  return width;
}

//shows the tools for the footage, or the ones to annotate with. gives how wide the strip's left end is then, and how
//wide without the Annotate button in it
static int
waytator_video_editor_show_tools(WaytatorVideoEditor *self,
                                 gboolean             annotating,
                                 int                 *without_button)
{
  gtk_widget_set_visible(self->footage_tools, !annotating);
  if (self->tools != NULL)
    gtk_widget_set_visible(self->tools, annotating);

  gtk_widget_set_visible(GTK_WIDGET(self->annotate_button), FALSE);
  gtk_widget_set_visible(self->annotate_separator, FALSE);
  *without_button = waytator_video_editor_width_of(self->tools_group);
  gtk_widget_set_visible(GTK_WIDGET(self->annotate_button), TRUE);
  gtk_widget_set_visible(self->annotate_separator, TRUE);
  return waytator_video_editor_width_of(self->tools_group);
}

//what stands between the tools, and how close and how wide they are. set on the widgets and not with a style class, which
//counts in what they measure only from the next frame on
static int
waytator_video_editor_tighten_tools(WaytatorVideoEditor *self,
                                    gboolean             separators,
                                    gboolean             tight)
{
  GtkWidget *boxes[] = { self->tools_group, self->footage_tools, self->tools };

  gtk_widget_set_visible(self->annotate_separator, separators);
  gtk_widget_set_visible(self->tools_separator, separators);
  for (guint i = 0; i < G_N_ELEMENTS(boxes); i++) {
    if (boxes[i] == NULL)
      continue;
    gtk_box_set_spacing(GTK_BOX(boxes[i]), tight ? 1 : 2);
    waytator_video_tools_set_width(boxes[i], tight ? WAYTATOR_VIDEO_TOOL_WIDTH_TIGHT : WAYTATOR_VIDEO_TOOL_WIDTH);
  }
  return waytator_video_editor_width_of(self->tools_group);
}

//the time at a smaller size, not with a style class either
static void
waytator_video_editor_shrink_time(WaytatorVideoEditor *self,
                                  gboolean             small)
{
  g_autoptr(PangoAttrList) attributes = small ? pango_attr_list_new() : NULL;

  if (small)
    pango_attr_list_insert(attributes, pango_attr_scale_new(WAYTATOR_VIDEO_SMALL_TIME));
  gtk_label_set_attributes(self->time_label, attributes);
}

//where the options go: under the picture, in room of their own there. a picture too low to give any up has them beside it
//where the window is wide enough, or else over its bottom. it all goes by the size of the window, so the picture stays
//put whatever is picked or selected
static void
waytator_video_editor_place_options(WaytatorVideoEditor *self)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_editor_state(self);
  const int width = gtk_widget_get_width(GTK_WIDGET(self));
  const int height = gtk_widget_get_height(GTK_WIDGET(self)) - gtk_widget_get_margin_top(GTK_WIDGET(self->view));
  int reserved = WAYTATOR_VIDEO_OPTIONS_ROOM;
  gboolean beside = FALSE;
  int panel;

  gtk_widget_measure(GTK_WIDGET(self->panel), GTK_ORIENTATION_VERTICAL, -1, &panel, NULL, NULL, NULL);
  if (state != NULL && height > 0 && height - panel - reserved < WAYTATOR_VIDEO_LOW_PICTURE) {
    int output_width;
    int output_height;

    waytator_video_state_get_output_size(state, &output_width, &output_height);
    reserved = 0;
    beside = (width - (double) (height - panel) * output_width / output_height) / 2.0
          >= WAYTATOR_VIDEO_OPTIONS_WIDTH + 2 * WAYTATOR_VIDEO_OPTIONS_MARGIN;
  }

  self->options_room = beside ? 0 : WAYTATOR_VIDEO_OPTIONS_ROOM;
  waytator_video_view_set_annotating(self->view, self->annotating, reserved);
  //the view wants to be higher while annotating, also with no room kept free, which alone doesn't have it measured again
  gtk_widget_queue_resize(GTK_WIDGET(self->view));
  if (self->options_slot != NULL)
    gtk_widget_set_halign(self->options_slot, beside ? GTK_ALIGN_END : GTK_ALIGN_CENTER);
  //sits where the options are in a narrow window
  gtk_widget_set_margin_bottom(GTK_WIDGET(self->optimize_label), 12 + (self->annotating ? self->options_room : 0));

  //the box they are in shares out what is left over by what each asks for, so the timeline asks for no more than what
  //the picture leaves
  {
    int picture;

    gtk_widget_measure(GTK_WIDGET(self->view), GTK_ORIENTATION_VERTICAL, -1, NULL, &picture, NULL, NULL);
    waytator_video_panel_set_most_height(self->panel,
                                         self->annotating && self->is_short
                                           ? MAX(height - (picture - gtk_widget_get_margin_top(GTK_WIDGET(self->view)))
                                                   - gtk_widget_get_margin_top(GTK_WIDGET(self->panel))
                                                   - gtk_widget_get_margin_bottom(GTK_WIDGET(self->panel)),
                                                 0)
                                           : -1);
  }
}

//how wide the wider of the two sets of tools is, as they are spaced now
static int
waytator_video_editor_widest_tools(WaytatorVideoEditor *self)
{
  int width = 0;

  for (int i = 0; i < 2; i++) {
    //those that belong in the strip last, which leaves them there
    const gboolean annotating = i == 0 ? !self->annotating : self->annotating;

    gtk_widget_set_visible(self->footage_tools, !annotating);
    if (self->tools != NULL)
      gtk_widget_set_visible(self->tools, annotating);
    width = MAX(width, waytator_video_editor_width_of(self->tools_group));
  }
  return width;
}

//folds everything in the strip a bit at a time until playback fits in with the rest, for a short window where a row of
//its own would come off the picture. FALSE, and all of it as it was, when it doesn't
static gboolean
waytator_video_editor_fold_into_strip(WaytatorVideoEditor *self,
                                      int                  strip,
                                      int                  zoom_menu)
{
  gtk_widget_set_visible(self->zoom_buttons, FALSE);
  gtk_widget_set_visible(self->zoom_menu_button, TRUE);
  for (int step = 0; step < 5; step++) {
    int tools;

    //the ones Home and End are for, the size of the time, what stands between the tools, and their own width
    if (step == 1) {
      gtk_widget_set_visible(self->start_button, FALSE);
      gtk_widget_set_visible(self->end_button, FALSE);
    } else if (step == 2) {
      waytator_video_editor_shrink_time(self, TRUE);
    } else if (step > 2) {
      waytator_video_editor_tighten_tools(self, FALSE, step == 4);
    }

    tools = waytator_video_editor_widest_tools(self);
    if (tools + waytator_video_editor_width_of(self->transport_group) + zoom_menu + 2 * WAYTATOR_VIDEO_CONTROLS_GAP
        <= strip) {
      waytator_video_panel_set_apart(self->panel, self->transport_group, FALSE, tools);
      return TRUE;
    }
  }

  gtk_widget_set_visible(self->zoom_buttons, TRUE);
  gtk_widget_set_visible(self->zoom_menu_button, FALSE);
  gtk_widget_set_visible(self->start_button, TRUE);
  gtk_widget_set_visible(self->end_button, TRUE);
  waytator_video_editor_shrink_time(self, FALSE);
  waytator_video_editor_tighten_tools(self, TRUE, FALSE);
  return FALSE;
}

//folds the controls to the editor's width. playback stays in the middle of the strip until it would touch the
//tools or the zoom, then moves to a row of its own above, where its time gets smaller before the buttons to
//the start and the end go, which Home and End still do. the strip folds its zoom into one button, then closes
//the tools up. everything is unfolded and measured first, then folded, before anything is drawn
static void
waytator_video_editor_fold_controls(WaytatorVideoEditor *self)
{
  const int available = gtk_widget_get_width(GTK_WIDGET(self)) - WAYTATOR_VIDEO_PANEL_MARGINS;
  const int strip = available - 2 * WAYTATOR_VIDEO_PANEL_PADDING;
  const int gap = WAYTATOR_VIDEO_CONTROLS_GAP;
  gboolean apart;
  int transport;
  int tools;
  int beside;
  int other;
  int zoom;
  int zoom_menu;

  waytator_video_editor_shrink_time(self, FALSE);
  gtk_widget_set_visible(self->start_button, TRUE);
  gtk_widget_set_visible(self->end_button, TRUE);
  waytator_video_editor_tighten_tools(self, TRUE, FALSE);
  gtk_widget_set_visible(self->zoom_buttons, FALSE);
  gtk_widget_set_visible(self->zoom_menu_button, TRUE);
  zoom_menu = waytator_video_editor_width_of(self->zoom_group);
  gtk_widget_set_visible(self->zoom_menu_button, FALSE);
  gtk_widget_set_visible(self->zoom_buttons, TRUE);
  zoom = waytator_video_editor_width_of(self->zoom_group);
  //the wider of the two sets decides, so playback and the zoom stay where they are when one takes the other's place
  tools = waytator_video_editor_show_tools(self, !self->annotating, &other);
  tools = MAX(tools, waytator_video_editor_show_tools(self, self->annotating, &beside));
  beside = MAX(beside, other);
  transport = waytator_video_editor_width_of(self->transport_group);

  //not laid out yet, the first size it gets brings this back
  if (available <= 0)
    return;

  //in the middle of the strip, clear of whichever of the tools and the zoom is wider. off it by what the Annotate button
  //takes is still better than a row of its own, which costs a short window most of its picture
  apart = transport + 2 * (MAX(beside, zoom) + gap) > strip || tools + transport + zoom + 2 * gap > strip;
  if (apart && self->is_short && waytator_video_editor_fold_into_strip(self, strip, zoom_menu))
    return;
  waytator_video_panel_set_apart(self->panel, self->transport_group, apart, tools);
  //on a row of its own it has an edge around it
  transport = waytator_video_editor_width_of(self->transport_group);
  if (apart && transport > available) {
    waytator_video_editor_shrink_time(self, TRUE);
    transport = waytator_video_editor_width_of(self->transport_group);
    gtk_widget_set_visible(self->start_button, transport <= available);
    gtk_widget_set_visible(self->end_button, transport <= available);
  }

  if (tools + gap + zoom > strip) {
    zoom = zoom_menu;
    gtk_widget_set_visible(self->zoom_buttons, FALSE);
    gtk_widget_set_visible(self->zoom_menu_button, TRUE);
  }
  if (waytator_video_editor_width_of(self->tools_group) + gap + zoom > strip
      && waytator_video_editor_tighten_tools(self, FALSE, FALSE) + gap + zoom > strip)
    waytator_video_editor_tighten_tools(self, FALSE, TRUE);
}

static gboolean
waytator_video_editor_fold(gpointer user_data)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(user_data);
  const int height = gtk_widget_get_height(GTK_WIDGET(self));

  g_clear_handle_id(&self->fold_id, g_source_remove);

  self->is_short = height > 0 && height < WAYTATOR_VIDEO_SHORT_HEIGHT;
  waytator_video_editor_show_scope(self);
  waytator_video_editor_fold_controls(self);
  waytator_video_editor_place_options(self);
  return G_SOURCE_REMOVE;
}

static void
waytator_video_editor_measure(GtkWidget      *widget,
                              GtkOrientation  orientation,
                              int             for_size,
                              int            *minimum,
                              int            *natural,
                              int            *minimum_baseline,
                              int            *natural_baseline)
{
  gtk_widget_measure(WAYTATOR_VIDEO_EDITOR(widget)->root, orientation, for_size,
                     minimum, natural, minimum_baseline, natural_baseline);
}

//allocates its one child itself rather than through a layout manager, which would never let this see the width
static void
waytator_video_editor_size_allocate(GtkWidget *widget,
                                    int        width,
                                    int        height,
                                    int        baseline)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(widget);

  gtk_widget_allocate(self->root, width, height, baseline, NULL);
  if ((width != self->fold_width || height != self->fold_height) && self->fold_id == 0) {
    self->fold_width = width;
    self->fold_height = height;
    self->fold_id = g_idle_add(waytator_video_editor_fold, self);
  }
}

static void
waytator_video_editor_get_property(GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(object);

  switch (prop_id) {
  case PROP_CROPPING:
    g_value_set_boolean(value, self->cropping);
    break;
  case PROP_ANNOTATING:
    g_value_set_boolean(value, self->annotating);
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
  }
}

static void
waytator_video_editor_set_property(GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(object);

  switch (prop_id) {
  case PROP_CROPPING:
    waytator_video_editor_set_cropping(self, g_value_get_boolean(value));
    break;
  case PROP_ANNOTATING:
    waytator_video_editor_set_annotating(self, g_value_get_boolean(value));
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
  }
}

static void
waytator_video_editor_dispose(GObject *object)
{
  WaytatorVideoEditor *self = WAYTATOR_VIDEO_EDITOR(object);

  g_clear_handle_id(&self->fold_id, g_source_remove);
  if (self->timeline != NULL)
    waytator_video_editor_close(self);
  g_clear_handle_id(&self->restyle_id, g_source_remove);
  if (self->annotate != NULL)
    g_signal_handlers_disconnect_by_data(self->annotate, self);
  g_clear_pointer(&self->writer, waytator_video_writer_free);
  g_clear_object(&self->annotate);
  gtk_widget_dispose_template(GTK_WIDGET(self), WAYTATOR_TYPE_VIDEO_EDITOR);

  G_OBJECT_CLASS(waytator_video_editor_parent_class)->dispose(object);
}

static void
waytator_video_editor_class_init(WaytatorVideoEditorClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS(klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);
  static const char *const actions[] = {
    "play-pause", "step-back", "step-forward", "go-start", "go-end", "split", "join", "delete",
    "rotate", "reset-transform", "zoom-in", "zoom-out", "zoom-fit", "cancel-export",
  };

  object_class->get_property = waytator_video_editor_get_property;
  object_class->set_property = waytator_video_editor_set_property;
  object_class->dispose = waytator_video_editor_dispose;
  widget_class->measure = waytator_video_editor_measure;
  widget_class->size_allocate = waytator_video_editor_size_allocate;
  widget_class->grab_focus = waytator_video_editor_grab_focus;

  waytator_video_editor_props[PROP_CROPPING] = g_param_spec_boolean("cropping", NULL, NULL,
                                                                    FALSE,
                                                                    G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS
                                                                    | G_PARAM_EXPLICIT_NOTIFY);
  waytator_video_editor_props[PROP_ANNOTATING] = g_param_spec_boolean("annotating", NULL, NULL,
                                                                      FALSE,
                                                                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS
                                                                      | G_PARAM_EXPLICIT_NOTIFY);
  g_object_class_install_properties(object_class, N_PROPS, waytator_video_editor_props);

  waytator_video_editor_signals[SIGNAL_CHANGED] = g_signal_new("changed",
                                                               G_TYPE_FROM_CLASS(klass),
                                                               G_SIGNAL_RUN_LAST,
                                                               0, NULL, NULL, NULL,
                                                               G_TYPE_NONE, 0);
  waytator_video_editor_signals[SIGNAL_OPTIONS_CHANGED] = g_signal_new("options-changed",
                                                                       G_TYPE_FROM_CLASS(klass),
                                                                       G_SIGNAL_RUN_LAST,
                                                                       0, NULL, NULL, NULL,
                                                                       G_TYPE_NONE, 0);
  waytator_video_editor_signals[SIGNAL_PICK_TOOL] = g_signal_new("pick-tool",
                                                                 G_TYPE_FROM_CLASS(klass),
                                                                 G_SIGNAL_RUN_LAST,
                                                                 0, NULL, NULL, NULL,
                                                                 G_TYPE_NONE, 1, G_TYPE_INT);

  g_type_ensure(WAYTATOR_TYPE_VIDEO_PANEL);
  g_type_ensure(WAYTATOR_TYPE_VIDEO_VIEW);
  g_type_ensure(WAYTATOR_TYPE_VIDEO_TIMELINE);
  gtk_widget_class_set_template_from_resource(widget_class, "/dev/faetalize/waytator/ui/video-editor.ui");
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, root);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, picture_overlay);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, view);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, loading_box);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, loading_label);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, crop_status);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, transform_size_label);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, export_bar);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, optimize_label);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, export_label);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, export_progress);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, panel);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, transport_group);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, start_button);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, end_button);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, play_button);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, time_label);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, rate_label);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, tools_group);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, annotate_button);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, annotate_separator);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, footage_tools);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, footer);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, scope_label);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, scope_pill);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, tools_separator);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, delete_button);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, speed_button);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, speed_popover);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, speed_heading);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, speed_value);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, speed_scale);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, pitch_follows_switch);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, flip_horizontal_button);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, flip_vertical_button);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, sound_button);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, sound_popover);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, sound_heading);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, volume_scale);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, volume_value);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, pitch_scale);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, pitch_value);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, mute_switch);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, transform_button);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, rotate_button);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, split_button);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, zoom_group);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, zoom_buttons);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, zoom_menu_button);
  gtk_widget_class_bind_template_child(widget_class, WaytatorVideoEditor, timeline);

  for (guint i = 0; i < G_N_ELEMENTS(actions); i++) {
    g_autofree char *name = g_strconcat("video.", actions[i], NULL);

    gtk_widget_class_install_action(widget_class, name, NULL, waytator_video_editor_action);
  }
  gtk_widget_class_install_action(widget_class, "video.rate", "d", waytator_video_editor_action);
  gtk_widget_class_install_property_action(widget_class, "video.transform", "cropping");
}

//puts the key that does what a button of the strip does in its corner, like on the image tools. gives the button's icon,
//which is no longer the button's own to change, and the key's widget. hint can be NULL.
//only for single letters: Del would cover the bin it is on, and playback goes without, where Space, Home and End don't
//fit either and an arrow beside the arrow of its button says nothing
static GtkImage *
waytator_video_editor_show_key(GtkWidget  *button,
                               const char *key,
                               GtkWidget **hint)
{
  GtkWidget *icon = gtk_image_new_from_icon_name(GTK_IS_MENU_BUTTON(button)
                                                   ? gtk_menu_button_get_icon_name(GTK_MENU_BUTTON(button))
                                                   : gtk_button_get_icon_name(GTK_BUTTON(button)));
  GtkWidget *corner;
  GtkWidget *overlay = waytator_key_hint_wrap(icon, &corner);

  waytator_key_hint_set_text(corner, key);
  if (GTK_IS_MENU_BUTTON(button))
    gtk_menu_button_set_child(GTK_MENU_BUTTON(button), overlay);
  else
    gtk_button_set_child(GTK_BUTTON(button), overlay);
  if (hint != NULL)
    *hint = corner;
  return GTK_IMAGE(icon);
}

static void
waytator_video_editor_init(WaytatorVideoEditor *self)
{
  GtkGesture *click = gtk_gesture_click_new();
  GtkEventController *motion = gtk_event_controller_motion_new();

  self->spool_fd = -1;
  self->copy_hold = -1;
  gtk_widget_init_template(GTK_WIDGET(self));

  self->sound_icon = waytator_video_editor_show_key(GTK_WIDGET(self->sound_button), "M", NULL);
  self->split_icon = waytator_video_editor_show_key(GTK_WIDGET(self->split_button), "S", &self->split_hint);
  waytator_video_editor_show_key(GTK_WIDGET(self->transform_button), "C", NULL);

  gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_PRIMARY);
  g_signal_connect(click, "pressed", G_CALLBACK(waytator_video_editor_view_pressed), self);
  g_signal_connect(click, "released", G_CALLBACK(waytator_video_editor_view_released), self);
  gtk_widget_add_controller(GTK_WIDGET(self->view), GTK_EVENT_CONTROLLER(click));
  g_signal_connect(motion, "motion", G_CALLBACK(waytator_video_editor_view_motion), self);
  gtk_widget_add_controller(GTK_WIDGET(self->view), motion);

  {
    static const struct {
      double speed;
      const char *label;
    } marks[] = {
      { 0.25, "¼×" }, { 0.5, "½×" }, { 1.0, "1×" }, { 2.0, "2×" }, { 4.0, "4×" }, { 8.0, "8×" }, { 16.0, "16×" },
    };

    for (guint i = 0; i < G_N_ELEMENTS(marks); i++)
      gtk_scale_add_mark(GTK_SCALE(self->speed_scale), log2(marks[i].speed), GTK_POS_BOTTOM, marks[i].label);
  }
  //where each sounds as it was
  gtk_scale_add_mark(GTK_SCALE(self->volume_scale), 0, GTK_POS_BOTTOM, NULL);
  gtk_scale_add_mark(GTK_SCALE(self->pitch_scale), 0, GTK_POS_BOTTOM, NULL);

  g_signal_connect(self->flip_horizontal_button, "toggled", G_CALLBACK(waytator_video_editor_flip_horizontal_toggled), self);
  g_signal_connect(self->flip_vertical_button, "toggled", G_CALLBACK(waytator_video_editor_flip_vertical_toggled), self);
  g_signal_connect(self->transform_button, "toggled", G_CALLBACK(waytator_video_editor_transform_toggled), self);
  g_signal_connect(self->annotate_button, "toggled", G_CALLBACK(waytator_video_editor_annotate_toggled), self);
  g_signal_connect(self->speed_scale, "change-value", G_CALLBACK(waytator_video_editor_speed_slid), self);
  g_signal_connect(self->volume_scale, "change-value", G_CALLBACK(waytator_video_editor_volume_slid), self);
  g_signal_connect(self->pitch_scale, "change-value", G_CALLBACK(waytator_video_editor_pitch_slid), self);
  g_signal_connect(self->mute_switch, "notify::active", G_CALLBACK(waytator_video_editor_mute_changed), self);
  g_signal_connect(self->pitch_follows_switch, "notify::active", G_CALLBACK(waytator_video_editor_pitch_follows_changed), self);
  waytator_video_editor_watch_menus(self, self->transport_group, TRUE);
  waytator_video_editor_watch_menus(self, self->footage_tools, TRUE);
  waytator_video_editor_watch_menus(self, self->zoom_group, TRUE);
  g_signal_connect(self->speed_popover, "closed", G_CALLBACK(waytator_video_editor_popover_closed), self);
  g_signal_connect(self->sound_popover, "closed", G_CALLBACK(waytator_video_editor_popover_closed), self);
  g_signal_connect(self->timeline, "seek", G_CALLBACK(waytator_video_editor_timeline_seek), self);
  g_signal_connect(self->timeline, "selection-changed", G_CALLBACK(waytator_video_editor_selection_changed), self);
  g_signal_connect(self->timeline, "objects-selection-changed",
                   G_CALLBACK(waytator_video_editor_objects_selection_changed), self);
  g_signal_connect(self->timeline, "objects-clicked", G_CALLBACK(waytator_video_editor_objects_clicked), self);
  g_signal_connect(self->timeline, "objects-dropped", G_CALLBACK(waytator_video_editor_objects_dropped), self);
  g_signal_connect(self->timeline, "object-activated", G_CALLBACK(waytator_video_editor_object_activated), self);
}

GtkWidget *
waytator_video_editor_new(void)
{
  return g_object_new(WAYTATOR_TYPE_VIDEO_EDITOR, NULL);
}
