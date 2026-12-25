#include "waytator-video-annotate.h"

#include <math.h>
#include <string.h>

#include "waytator-annotate.h"
#include "waytator-dot-cursor.h"
#include "waytator-keys.h"
#include "waytator-pen-eraser.h"
#include "waytator-stroke.h"
#include "waytator-tool-behaviour.h"
#include "waytator-video-blur.h"
#include "waytator-video-lanes.h"
#include "waytator-video-reach.h"

//how near its ink a press has to land to take hold of the selected object while another tool than Select is picked, on
//screen. less than the reach of Select, or the next arrow couldn't start close to the one just drawn
#define WAYTATOR_VIDEO_ANNOTATE_INK_REACH 3.0
//how near the middle of the picture a move is caught by it, on screen
#define WAYTATOR_VIDEO_ANNOTATE_MIDDLE_REACH 6.0
//how long after a nudge the next one still undoes together with it, in milliseconds. longer than it takes a held key to
//begin repeating
#define WAYTATOR_VIDEO_ANNOTATE_NUDGE_PAUSE 1000
//how far down the picture the middle of a text or keys goes that nothing says a place for, and what stays free below
#define WAYTATOR_VIDEO_ANNOTATE_LOW 0.86
#define WAYTATOR_VIDEO_ANNOTATE_LOW_MARGIN 0.04
//how finely a resize is stopped where it would take the object out of reach: this often half of what is left
#define WAYTATOR_VIDEO_ANNOTATE_HALVINGS 24
//the cursor of a pen, on screen: a finer one still has a ring to find it by, and a bigger one is shown no bigger
#define WAYTATOR_VIDEO_ANNOTATE_MIN_RING 8.0
#define WAYTATOR_VIDEO_ANNOTATE_MAX_RING 256.0

//what a press on the view is doing until it is let go
typedef enum {
  WAYTATOR_VIDEO_PRESS_NONE,
  //drawing a stroke that isn't in the edit yet
  WAYTATOR_VIDEO_PRESS_DRAW,
  //about to put a text or keys where it was pressed, which happens on letting go
  WAYTATOR_VIDEO_PRESS_PUT,
  //holding what is selected
  WAYTATOR_VIDEO_PRESS_DRAG,
} WaytatorVideoPress;

//a cursor in the shape and size of what a pen or a highlighter puts down
typedef struct {
  double width;
  double height;
  gboolean round;
  GdkRGBA color;
} WaytatorVideoNib;

//where the last text or keys was put, across and down the picture as it is shown, 0 to 1. on screen and not on the
//footage: captions belong in one place, also over a segment that is mirrored
typedef struct {
  gboolean known;
  double across;
  double down;
} WaytatorVideoSpot;

struct _WaytatorVideoAnnotate {
  GObject parent_instance;

  WaytatorVideoView *view;
  gulong place_changed_id;
  GtkGesture *gesture;
  GtkEventController *touches;
  GtkEventController *motion;
  WaytatorVideoEdit *edit;
  gulong edit_changed_id;
  //above 0 while this changes the edit itself, which calls nothing off
  int changing;
  gboolean active;

  WaytatorVideoAnnotateStyle style;
  GdkModifierType snap_modifiers;
  gboolean pen_pressure;

  WaytatorPalmRejection *palm;
  //the touches on the view that weren't taken for a palm, and those of them that came down after another one
  GHashTable *fingers;
  GHashTable *idle_fingers;

  gboolean playing;
  //guint
  GArray *selected;
  //selected for having just been drawn, at drawn_at
  gboolean just_drawn;
  gint64 drawn_at;

  WaytatorVideoPress press;
  gboolean press_is_touch;
  //where it was pressed and where it got to, on the view
  double press_x;
  double press_y;
  double last_x;
  double last_y;
  //it has gone further than a click
  gboolean moved;
  //when what is drawn begins to show
  gint64 time;
  WaytatorStroke *stroke;
  //of the pen now, below 0 for a stroke without
  double pressure;
  WaytatorHandle handle;
  //it took hold of what lies outside the picture by pressing on nothing
  gboolean holds_outside;
  //what is dragged as it was, for a move brought to the edge of the picture from outside
  GArray *originals;
  //the press on the source, and the middle of what is dragged
  double start_x;
  double start_y;
  double middle_x;
  double middle_y;

  //what the view shows in place of what the edit has, for a drag and for an old text being changed
  GArray *dragged;

  //the object clicked last, for a second click on it
  guint click_id;
  guint32 click_time;

  //the text or keys being written, NULL for none
  WaytatorStroke *writing;
  //0 for a new one
  guint writing_id;
  //what an old one said
  char *writing_before;
  //where it starts, or the middle of keys, on the source, unless it is centered low in the picture
  double anchor_x;
  double anchor_y;
  gboolean writing_centered;
  WaytatorVideoSpot spots[2];

  //a run of nudges holds a group of the edit open
  gboolean nudging;
  guint settle_id;

  //what was told last
  GArray *marked;
  gboolean busy;
  gboolean has_area;
  WaytatorSelectArea area;
  GdkRectangle writing_area;

  gboolean pointer_in;
  gboolean pointer_is_pen;
  double pointer_x;
  double pointer_y;
  GdkCursor *dot_cursor;
  GdkCursor *nib_cursor;
  WaytatorVideoNib nib;
  guint warm_up_id;
};

G_DEFINE_FINAL_TYPE(WaytatorVideoAnnotate, waytator_video_annotate, G_TYPE_OBJECT)

enum {
  PROP_0,
  PROP_BUSY,
  N_PROPS,
};

static GParamSpec *waytator_video_annotate_properties[N_PROPS];

enum {
  SIGNAL_SELECTION_CHANGED,
  SIGNAL_AREA_CHANGED,
  SIGNAL_WRITING_CHANGED,
  SIGNAL_PAUSE,
  SIGNAL_PRESSED,
  SIGNAL_SEEK,
  N_SIGNALS,
};

static guint waytator_video_annotate_signals[N_SIGNALS];

//--- the edit and where things are

static WaytatorVideoState *
waytator_video_annotate_get_state(WaytatorVideoAnnotate *self)
{
  return self->edit != NULL ? waytator_video_edit_get_state(self->edit) : NULL;
}

static double
waytator_video_annotate_get_size_scale(const WaytatorVideoState *state)
{
  return waytator_annotate_get_size_scale(waytator_video_state_get_source_width(state),
                                          waytator_video_state_get_source_height(state));
}

static GArray *
waytator_video_annotate_get_showing(WaytatorVideoAnnotate    *self,
                                    const WaytatorVideoState *state)
{
  return waytator_video_state_objects_at(state, waytator_video_view_get_position(self->view));
}

static gboolean
waytator_video_annotate_is_showing(WaytatorVideoAnnotate    *self,
                                   const WaytatorVideoState *state,
                                   guint                     id)
{
  g_autoptr(GArray) showing = waytator_video_annotate_get_showing(self, state);

  return waytator_video_objects_find(showing, id) != NULL;
}

//where an object is shown. one that isn't showing goes by the segment it begins in, on a picture as big as the result:
//which way it is turned and mirrored still counts then, for what keeps a text's start in place
static WaytatorVideoPlace
waytator_video_annotate_get_object_place(WaytatorVideoAnnotate           *self,
                                         const WaytatorVideoState        *state,
                                         const WaytatorVideoPlacedObject *placed)
{
  const gint64 position = waytator_video_view_get_position(self->view);
  const gboolean shows = placed == NULL || waytator_video_annotate_is_showing(self, state, placed->id);
  WaytatorVideoPlace place;
  guint segment;
  int width;
  int height;

  if (shows && waytator_video_view_get_place(self->view, &place))
    return place;

  segment = waytator_video_state_segment_at(state, shows ? position : placed->start);
  waytator_video_state_get_output_size(state, &width, &height);
  return waytator_video_place_new_output(state,
                                         waytator_video_state_get_n_segments(state) > 0
                                           ? waytator_video_state_get_segment(state, segment)
                                           : NULL,
                                         0,
                                         0,
                                         width,
                                         height);
}

static gboolean
waytator_video_annotate_is_words(WaytatorTool tool)
{
  return tool == WAYTATOR_TOOL_TEXT || tool == WAYTATOR_TOOL_KEYS;
}

static gboolean
waytator_video_annotate_is_freehand(WaytatorTool tool)
{
  return tool == WAYTATOR_TOOL_BRUSH || tool == WAYTATOR_TOOL_MARKER;
}

//the place of the view, for how much of an object has to stay in the picture: that goes by how big it is on screen, also
//for one that isn't showing now. what shows of the source is the same in every segment
static WaytatorVideoPlace
waytator_video_annotate_get_reach_place(WaytatorVideoAnnotate           *self,
                                        const WaytatorVideoState        *state,
                                        const WaytatorVideoPlacedObject *placed)
{
  WaytatorVideoPlace place;

  if (waytator_video_view_get_place(self->view, &place))
    return place;
  return waytator_video_annotate_get_object_place(self, state, placed);
}

static WaytatorVideoSpot *
waytator_video_annotate_get_spot(WaytatorVideoAnnotate *self,
                                 WaytatorTool           tool)
{
  return &self->spots[tool == WAYTATOR_TOOL_KEYS ? 1 : 0];
}

//has the next one written with the keyboard begin where this one does
static void
waytator_video_annotate_remember_spot(WaytatorVideoAnnotate    *self,
                                      const WaytatorVideoPlace *place,
                                      const WaytatorStroke     *stroke)
{
  WaytatorVideoSpot *spot = waytator_video_annotate_get_spot(self, stroke->tool);
  double x;
  double y;

  if (!waytator_video_annotate_is_words(stroke->tool) || place->width <= 0.0 || place->height <= 0.0)
    return;

  waytator_video_place_get_anchor(place, stroke, &x, &y);
  spot->known = TRUE;
  spot->across = CLAMP((x - place->x) / place->width, 0.0, 1.0);
  spot->down = CLAMP((y - place->y) / place->height, 0.0, 1.0);
}

//--- what is selected

static gboolean
waytator_video_annotate_ids_have(const GArray *ids,
                                 guint         id)
{
  for (guint i = 0; i < ids->len; i++) {
    if (g_array_index(ids, guint, i) == id)
      return TRUE;
  }
  return FALSE;
}

//neither has an id twice, so as many of them all found in the other are the same
static gboolean
waytator_video_annotate_ids_equal(const GArray *first,
                                  const GArray *second)
{
  if (first->len != second->len)
    return FALSE;

  for (guint i = 0; i < first->len; i++) {
    if (!waytator_video_annotate_ids_have(second, g_array_index(first, guint, i)))
      return FALSE;
  }
  return TRUE;
}

//the ones of a list that are selected, in its order. only good for as long as the list
static GPtrArray *
waytator_video_annotate_filter_selected(WaytatorVideoAnnotate *self,
                                        const GArray          *objects)
{
  GPtrArray *found = g_ptr_array_new();

  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(objects, i);

    if (waytator_video_annotate_ids_have(self->selected, placed->id))
      g_ptr_array_add(found, (gpointer) placed);
  }
  return found;
}

static gboolean
waytator_video_annotate_get_objects_area(const GPtrArray          *objects,
                                         const WaytatorVideoPlace *place,
                                         WaytatorSelectArea       *area)
{
  g_autofree const WaytatorStroke **strokes = g_new(const WaytatorStroke *, MAX(objects->len, 1));

  for (guint i = 0; i < objects->len; i++) {
    const WaytatorVideoPlacedObject *placed = g_ptr_array_index(objects, i);

    strokes[i] = waytator_video_object_get_stroke(placed->object);
  }

  if (objects->len == 1)
    return waytator_annotate_get_selection_area(strokes[0], &place->to_target, area);
  return waytator_annotate_get_group_area(strokes, objects->len, &place->to_target, area);
}

gboolean
waytator_video_annotate_is_busy(WaytatorVideoAnnotate *self)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self), FALSE);

  //a press on the selection only drags it once it moves, or its buttons would blink on every click
  return self->press == WAYTATOR_VIDEO_PRESS_DRAW || (self->press == WAYTATOR_VIDEO_PRESS_DRAG && self->moved);
}

//whether what is selected is marked, and has its buttons beside it. not what a pen or highlighter just drew while that is
//still in hand: the next stroke of a word may start right on any of them, and would be taken for a press on a button
static gboolean
waytator_video_annotate_shows_selection(WaytatorVideoAnnotate *self)
{
  return self->active
      && self->writing == NULL
      && !(self->just_drawn && waytator_video_annotate_is_freehand(self->style.tool));
}

gboolean
waytator_video_annotate_get_selection_area(WaytatorVideoAnnotate *self,
                                           WaytatorSelectArea    *area)
{
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(GArray) showing = NULL;
  g_autoptr(GPtrArray) shown = NULL;
  WaytatorVideoPlace place;

  g_return_val_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self), FALSE);

  //what was just typed is marked like anything else, but the next line goes close under it, right where the buttons are
  if (!waytator_video_annotate_shows_selection(self)
      || (self->just_drawn && waytator_video_annotate_is_words(self->style.tool))
      || self->edit == NULL
      || self->selected->len == 0
      || waytator_video_annotate_is_busy(self)
      || !waytator_video_view_get_place(self->view, &place))
    return FALSE;

  state = waytator_video_annotate_get_state(self);
  showing = waytator_video_annotate_get_showing(self, state);
  shown = waytator_video_annotate_filter_selected(self, showing);
  return shown->len > 0 && waytator_video_annotate_get_objects_area(shown, &place, area);
}

gboolean
waytator_video_annotate_get_writing(WaytatorVideoAnnotate *self,
                                    WaytatorTool          *tool,
                                    const char           **text,
                                    GdkRectangle          *area)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self), FALSE);

  if (self->writing == NULL)
    return FALSE;

  if (tool != NULL)
    *tool = self->writing->tool;
  if (text != NULL)
    *text = self->writing->text != NULL ? self->writing->text : "";
  if (area != NULL)
    *area = self->writing_area;
  return TRUE;
}

//the box of what is written on the view, straight on screen, and before there is any ink as tall as a letter
static void
waytator_video_annotate_get_words_area(const WaytatorStroke     *stroke,
                                       const WaytatorVideoPlace *place,
                                       WaytatorSelectArea       *area)
{
  double left;
  double top;
  double right;
  double bottom;

  if (!waytator_stroke_get_bounds(stroke, &left, &top, &right, &bottom)) {
    const double height = stroke->width * waytator_video_place_get_scale(place);
    double x;
    double y;

    waytator_video_place_get_anchor(place, stroke, &x, &y);
    if (stroke->tool == WAYTATOR_TOOL_KEYS)
      y += height / 2.0;
    *area = (WaytatorSelectArea) { x, y - height, x, y };
    return;
  }

  *area = (WaytatorSelectArea) { G_MAXDOUBLE, G_MAXDOUBLE, -G_MAXDOUBLE, -G_MAXDOUBLE };
  for (int corner = 0; corner < 4; corner++) {
    double x = (corner & 1) != 0 ? right : left;
    double y = (corner & 2) != 0 ? bottom : top;

    waytator_stroke_to_image(stroke, &x, &y);
    waytator_video_place_point_to_target(place, &x, &y);
    area->left = MIN(area->left, x);
    area->top = MIN(area->top, y);
    area->right = MAX(area->right, x);
    area->bottom = MAX(area->bottom, y);
  }
}

//--- the cursor

static GdkTexture *
waytator_video_annotate_draw_nib(GdkCursor *cursor,
                                 int        cursor_size,
                                 double     scale,
                                 int       *width,
                                 int       *height,
                                 int       *hotspot_x,
                                 int       *hotspot_y,
                                 gpointer   data)
{
  const WaytatorVideoNib *nib = data;
  const double ring_width = MAX(nib->width, WAYTATOR_VIDEO_ANNOTATE_MIN_RING);
  const double ring_height = MAX(nib->height, WAYTATOR_VIDEO_ANNOTATE_MIN_RING);
  //an odd size has a middle to put the hotspot on
  const int across = (int) ceil(ring_width / 2.0 + 2.0) * 2 + 1;
  const int down = (int) ceil(ring_height / 2.0 + 2.0) * 2 + 1;
  const int pixels_across = (int) ceil(across * scale);
  const int pixels_down = (int) ceil(down * scale);
  cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pixels_across, pixels_down);
  cairo_t *cr = cairo_create(surface);
  g_autoptr(GBytes) bytes = NULL;
  GdkTexture *texture;

  (void) cursor;
  (void) cursor_size;

  cairo_scale(cr, pixels_across / (double) across, pixels_down / (double) down);
  cairo_translate(cr, across / 2.0, down / 2.0);

  //see-through, so what is about to be drawn over can still be seen
  if (nib->round)
    cairo_arc(cr, 0.0, 0.0, nib->width / 2.0, 0.0, 2.0 * G_PI);
  else
    cairo_rectangle(cr, -nib->width / 2.0, -nib->height / 2.0, nib->width, nib->height);
  cairo_set_source_rgba(cr, nib->color.red, nib->color.green, nib->color.blue, 0.5);
  cairo_fill(cr);

  //light over dark, so it shows on any picture
  if (nib->round)
    cairo_arc(cr, 0.0, 0.0, ring_width / 2.0, 0.0, 2.0 * G_PI);
  else
    cairo_rectangle(cr, -ring_width / 2.0, -ring_height / 2.0, ring_width, ring_height);
  cairo_set_line_width(cr, 3.0);
  cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.6);
  cairo_stroke_preserve(cr);
  cairo_set_line_width(cr, 1.25);
  cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
  cairo_stroke(cr);
  cairo_destroy(cr);
  cairo_surface_flush(surface);

  bytes = g_bytes_new(cairo_image_surface_get_data(surface),
                      (gsize) cairo_image_surface_get_stride(surface) * pixels_down);
  texture = gdk_memory_texture_new(pixels_across,
                                   pixels_down,
                                   GDK_MEMORY_DEFAULT,
                                   bytes,
                                   cairo_image_surface_get_stride(surface));
  cairo_surface_destroy(surface);

  *width = across;
  *height = down;
  *hotspot_x = across / 2;
  *hotspot_y = down / 2;
  return texture;
}

static GdkCursor *
waytator_video_annotate_get_nib_cursor(WaytatorVideoAnnotate    *self,
                                       const WaytatorVideoState *state,
                                       const WaytatorVideoPlace *place)
{
  const double size = CLAMP(self->style.size
                            * waytator_video_annotate_get_size_scale(state)
                            * waytator_video_place_get_scale(place),
                            1.0,
                            WAYTATOR_VIDEO_ANNOTATE_MAX_RING);
  WaytatorVideoNib nib = { .width = size, .height = size, .round = TRUE, .color = self->style.color };

  //the highlighter's is half as wide as it is tall, on the source
  if (self->style.tool == WAYTATOR_TOOL_MARKER) {
    nib.round = FALSE;
    if (place->rotation % 2 == 1)
      nib.height /= 2.0;
    else
      nib.width /= 2.0;
  }

  if (self->nib_cursor == NULL
      || nib.width != self->nib.width
      || nib.height != self->nib.height
      || nib.round != self->nib.round
      || !gdk_rgba_equal(&nib.color, &self->nib.color)) {
    g_autoptr(GdkCursor) fallback = gdk_cursor_new_from_name("crosshair", NULL);

    g_clear_object(&self->nib_cursor);
    self->nib = nib;
    self->nib_cursor = gdk_cursor_new_from_callback(waytator_video_annotate_draw_nib,
                                                    g_memdup2(&nib, sizeof nib),
                                                    g_free,
                                                    fallback);
  }
  return self->nib_cursor;
}

//--- what a press takes hold of

static gboolean
waytator_video_annotate_is_inside(const WaytatorVideoPlace *place,
                                  double                    x,
                                  double                    y)
{
  return x >= place->x && x <= place->x + place->width && y >= place->y && y <= place->y + place->height;
}

//the topmost object with its ink within reach of a point of the source. everything that shows can be picked, a blur too.
//tool is the only one whose objects count, or Select for all of them
static const WaytatorVideoPlacedObject *
waytator_video_annotate_pick(const GArray *showing,
                             WaytatorTool  tool,
                             double        x,
                             double        y,
                             double        reach)
{
  for (guint i = showing->len; i > 0; i--) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(showing, i - 1);
    const WaytatorStroke *stroke = waytator_video_object_get_stroke(placed->object);

    if ((tool == WAYTATOR_TOOL_SELECT || tool == stroke->tool) && waytator_stroke_hit(stroke, x, y, reach))
      return placed;
  }
  return NULL;
}

static void
waytator_video_annotate_add_chip(const WaytatorVideoState *state,
                                 guint                     id,
                                 GArray                   *ids)
{
  g_autoptr(WaytatorVideoLanes) lanes = waytator_video_lanes_new(waytator_video_state_get_objects(state), NULL);
  const WaytatorVideoChip *chip = waytator_video_lanes_find(lanes, id);

  if (chip != NULL)
    g_array_append_vals(ids, chip->ids, chip->n_ids);
}

//whether what is selected and would show now lies outside the picture altogether, where nothing of it can be pressed
static gboolean
waytator_video_annotate_is_outside(const GPtrArray          *shown,
                                   const WaytatorVideoPlace *place)
{
  for (guint i = 0; i < shown->len; i++) {
    const WaytatorVideoPlacedObject *placed = g_ptr_array_index(shown, i);

    if (waytator_video_reach_shows(place, waytator_video_object_get_stroke(placed->object)))
      return FALSE;
  }
  return shown->len > 0;
}

//what a press at a point of the view takes hold of, and what is selected after it, or NONE for nothing of what is there.
//outside is set to whether that is only for what is selected being outside the picture. both can be NULL
static WaytatorHandle
waytator_video_annotate_find(WaytatorVideoAnnotate    *self,
                             const WaytatorVideoState *state,
                             const WaytatorVideoPlace *place,
                             double                    x,
                             double                    y,
                             gboolean                  is_touch,
                             GArray                   *ids,
                             gboolean                 *outside)
{
  g_autoptr(GArray) showing = NULL;
  g_autoptr(GPtrArray) shown = NULL;
  const double scale = waytator_video_place_get_scale(place);
  const WaytatorSelectMetrics metrics = waytator_annotate_get_metrics(scale, is_touch);
  const WaytatorVideoPlacedObject *only = NULL;
  const WaytatorVideoPlacedObject *picked;
  WaytatorHandle handle = WAYTATOR_HANDLE_NONE;
  double source_x = x;
  double source_y = y;

  if (outside != NULL)
    *outside = FALSE;

  //a line drawn by hand can start anywhere, also on the one before it
  if (waytator_video_annotate_is_freehand(self->style.tool))
    return WAYTATOR_HANDLE_NONE;

  showing = waytator_video_annotate_get_showing(self, state);
  shown = waytator_video_annotate_filter_selected(self, showing);
  waytator_video_place_point_to_source(place, &source_x, &source_y);

  if (shown->len == 1) {
    only = g_ptr_array_index(shown, 0);
    handle = waytator_select_hit(waytator_video_object_get_stroke(only->object), &metrics, source_x, source_y);
  } else if (shown->len > 1) {
    WaytatorSelectArea area;

    if (waytator_video_annotate_get_objects_area(shown, place, &area)
        && x >= area.left && x <= area.right && y >= area.top && y <= area.bottom)
      handle = WAYTATOR_HANDLE_MOVE;
  }

  if (self->style.tool != WAYTATOR_TOOL_SELECT) {
    //the empty inside of a box is where the next thing may well be drawn
    if (handle == WAYTATOR_HANDLE_MOVE) {
      handle = WAYTATOR_HANDLE_NONE;
      for (guint i = 0; i < shown->len; i++) {
        const WaytatorVideoPlacedObject *placed = g_ptr_array_index(shown, i);

        if (waytator_stroke_hit(waytator_video_object_get_stroke(placed->object),
                                source_x,
                                source_y,
                                WAYTATOR_VIDEO_ANNOTATE_INK_REACH / scale))
          handle = WAYTATOR_HANDLE_MOVE;
      }
    }
    //a text or keys with the tool for them, or a new one would come to lie on top of it
    if (handle == WAYTATOR_HANDLE_NONE && waytator_video_annotate_is_words(self->style.tool)) {
      picked = waytator_video_annotate_pick(showing,
                                            self->style.tool,
                                            source_x,
                                            source_y,
                                            WAYTATOR_VIDEO_ANNOTATE_INK_REACH / scale);
      if (picked == NULL)
        return WAYTATOR_HANDLE_NONE;
      if (ids != NULL)
        g_array_append_val(ids, picked->id);
      return WAYTATOR_HANDLE_MOVE;
    }
    if (ids != NULL)
      g_array_append_vals(ids, self->selected->data, self->selected->len);
    return handle;
  }

  //a handle is the selected object's whatever lies under it. the inside of its box gives way to the ink of another one,
  //or a note inside a big outline could never be picked
  if (handle != WAYTATOR_HANDLE_NONE && handle != WAYTATOR_HANDLE_MOVE) {
    if (ids != NULL)
      g_array_append_vals(ids, self->selected->data, self->selected->len);
    return handle;
  }

  picked = waytator_video_annotate_pick(showing, WAYTATOR_TOOL_SELECT, source_x, source_y, metrics.reach);
  if (picked != NULL && !waytator_video_annotate_ids_have(self->selected, picked->id)) {
    if (ids != NULL)
      waytator_video_annotate_add_chip(state, picked->id, ids);
    return WAYTATOR_HANDLE_MOVE;
  }
  if (picked == NULL && handle == WAYTATOR_HANDLE_NONE) {
    //what is selected outside the picture can be pulled in from anywhere on it
    if (!waytator_video_annotate_is_inside(place, x, y) || !waytator_video_annotate_is_outside(shown, place))
      return WAYTATOR_HANDLE_NONE;
    if (ids != NULL)
      g_array_append_vals(ids, self->selected->data, self->selected->len);
    if (outside != NULL)
      *outside = TRUE;
    return WAYTATOR_HANDLE_MOVE;
  }

  if (ids != NULL) {
    //one stroke of a word that was selected by itself brings the rest of the word along
    if (self->selected->len == 1)
      waytator_video_annotate_add_chip(state, g_array_index(self->selected, guint, 0), ids);
    else
      g_array_append_vals(ids, self->selected->data, self->selected->len);
  }
  return WAYTATOR_HANDLE_MOVE;
}

//asked on every motion and every step that plays, and the same name would still be another cursor to GTK
static void
waytator_video_annotate_set_cursor_name(WaytatorVideoAnnotate *self,
                                        const char            *name)
{
  GdkCursor *cursor = gtk_widget_get_cursor(GTK_WIDGET(self->view));

  if (cursor == NULL || g_strcmp0(gdk_cursor_get_name(cursor), name) != 0)
    gtk_widget_set_cursor_from_name(GTK_WIDGET(self->view), name);
}

static void
waytator_video_annotate_update_cursor(WaytatorVideoAnnotate *self)
{
  g_autoptr(WaytatorVideoState) state = NULL;
  GtkWidget *view = GTK_WIDGET(self->view);
  WaytatorVideoPlace place;
  WaytatorHandle handle;

  //while cropping the cursor is the view's own business
  if (!self->active || waytator_video_view_get_cropping(self->view))
    return;

  if (self->press == WAYTATOR_VIDEO_PRESS_DRAG) {
    waytator_video_annotate_set_cursor_name(self, waytator_annotate_get_cursor_name(self->handle, TRUE));
    return;
  }
  //a stroke under way keeps the cursor it was begun with
  if (self->press != WAYTATOR_VIDEO_PRESS_NONE)
    return;

  if (!self->pointer_in
      || self->edit == NULL
      || waytator_video_edit_is_locked(self->edit)
      || !waytator_video_view_get_place(self->view, &place)) {
    gtk_widget_set_cursor(view, NULL);
    return;
  }

  state = waytator_video_annotate_get_state(self);
  handle = waytator_video_annotate_find(self, state, &place, self->pointer_x, self->pointer_y, FALSE, NULL, NULL);
  if (handle != WAYTATOR_HANDLE_NONE) {
    double x = self->pointer_x;
    double y = self->pointer_y;
    g_autoptr(GArray) showing = waytator_video_annotate_get_showing(self, state);
    const WaytatorVideoPlacedObject *picked;

    //a hand for what would be selected first, as it is in the image editor
    waytator_video_place_point_to_source(&place, &x, &y);
    picked = handle == WAYTATOR_HANDLE_MOVE
             && (self->style.tool == WAYTATOR_TOOL_SELECT || waytator_video_annotate_is_words(self->style.tool))
           ? waytator_video_annotate_pick(showing,
                                          self->style.tool,
                                          x,
                                          y,
                                          waytator_annotate_get_metrics(waytator_video_place_get_scale(&place),
                                                                        FALSE).reach)
           : NULL;
    waytator_video_annotate_set_cursor_name(self,
                                            picked != NULL
                                            && !waytator_video_annotate_ids_have(self->selected, picked->id)
                                              ? "pointer"
                                              : waytator_annotate_get_cursor_name(handle, FALSE));
    return;
  }

  if (self->style.tool == WAYTATOR_TOOL_SELECT
      || !waytator_video_annotate_is_inside(&place, self->pointer_x, self->pointer_y)) {
    gtk_widget_set_cursor(view, NULL);
  } else if (waytator_video_annotate_is_freehand(self->style.tool)) {
    gtk_widget_set_cursor(view, waytator_video_annotate_get_nib_cursor(self, state, &place));
  } else if (self->pointer_is_pen
             && waytator_tool_behaviour(self->style.tool).pen.cursor != WAYTATOR_TOOL_CURSOR_CROSSHAIR) {
    //a pen's own cursor is hidden for a text, where an image shows the text's size in its place
    if (self->dot_cursor == NULL)
      self->dot_cursor = waytator_dot_cursor_new();
    gtk_widget_set_cursor(view, self->dot_cursor);
  } else {
    //an image has a preview beside the arrow to say that something would be drawn, here the cursor has to
    waytator_video_annotate_set_cursor_name(self, self->style.tool == WAYTATOR_TOOL_TEXT ? "text" : "crosshair");
  }
}

//--- telling everyone

//has the view mark what is selected, and tells the owner what is different since the last time. everything else has to
//be settled by then, whoever hears of it can call back
static void
waytator_video_annotate_refresh(WaytatorVideoAnnotate *self)
{
  g_autoptr(WaytatorVideoAnnotate) alive = g_object_ref(self);
  const gboolean marks = waytator_video_annotate_shows_selection(self) && self->press != WAYTATOR_VIDEO_PRESS_DRAW;
  const gboolean busy = waytator_video_annotate_is_busy(self);
  WaytatorSelectArea area = { 0 };
  gboolean has_area;
  gboolean moved;

  if (self->marked->len != (marks ? self->selected->len : 0)
      || (marks && !waytator_video_annotate_ids_equal(self->marked, self->selected))) {
    g_array_set_size(self->marked, 0);
    if (marks)
      g_array_append_vals(self->marked, self->selected->data, self->selected->len);
    waytator_video_view_set_selected(self->view, (const guint *) self->marked->data, self->marked->len);
  }

  has_area = waytator_video_annotate_get_selection_area(self, &area);
  moved = has_area != self->has_area
       || (has_area && (area.left != self->area.left
                        || area.top != self->area.top
                        || area.right != self->area.right
                        || area.bottom != self->area.bottom));
  self->has_area = has_area;
  self->area = area;

  if (self->writing != NULL) {
    g_autoptr(WaytatorVideoState) state = waytator_video_annotate_get_state(self);
    const WaytatorVideoPlacedObject *placed =
      waytator_video_objects_find(waytator_video_state_get_objects(state), self->writing_id);
    const WaytatorVideoPlace place = waytator_video_annotate_get_object_place(self, state, placed);
    WaytatorSelectArea words;
    GdkRectangle rectangle;

    waytator_video_annotate_get_words_area(self->writing, &place, &words);
    //past what is left of rounding, or a text that stands still would jump by a unit now and then
    rectangle.x = (int) floor(words.left + 0.01);
    rectangle.y = (int) floor(words.top + 0.01);
    rectangle.width = MAX((int) ceil(words.right - 0.01) - rectangle.x, 1);
    rectangle.height = MAX((int) ceil(words.bottom - 0.01) - rectangle.y, 1);
    if (!gdk_rectangle_equal(&rectangle, &self->writing_area)) {
      self->writing_area = rectangle;
      moved = TRUE;
    }
  }

  waytator_video_annotate_update_cursor(self);
  if (busy != self->busy) {
    self->busy = busy;
    g_object_notify_by_pspec(G_OBJECT(self), waytator_video_annotate_properties[PROP_BUSY]);
  }
  if (moved)
    g_signal_emit(self, waytator_video_annotate_signals[SIGNAL_AREA_CHANGED], 0);
}

//ids are all in the edit, each of them once
static void
waytator_video_annotate_select(WaytatorVideoAnnotate *self,
                               const guint           *ids,
                               guint                  n_ids)
{
  g_autoptr(WaytatorVideoAnnotate) alive = g_object_ref(self);
  GArray *selected = g_array_new(FALSE, FALSE, sizeof(guint));
  GArray *before = self->selected;

  if (n_ids > 0)
    g_array_append_vals(selected, ids, n_ids);
  if (waytator_video_annotate_ids_equal(selected, before)) {
    g_array_unref(selected);
    return;
  }

  waytator_video_annotate_settle(self);
  self->selected = selected;
  self->just_drawn = FALSE;
  self->click_id = 0;
  g_signal_emit(self, waytator_video_annotate_signals[SIGNAL_SELECTION_CHANGED], 0);
  g_array_unref(before);
  waytator_video_annotate_refresh(self);
}

//what was just drawn stays selected for as long as the playhead rests where it was drawn, so that the keys go back to
//meaning the next thing once it is somewhere else
static void
waytator_video_annotate_select_drawn(WaytatorVideoAnnotate *self,
                                     guint                  id,
                                     gint64                 time)
{
  if (id == 0 || self->playing || waytator_video_view_get_position(self->view) != time) {
    waytator_video_annotate_select(self, NULL, 0);
    return;
  }

  waytator_video_annotate_select(self, &id, 1);
  if (self->selected->len == 1 && g_array_index(self->selected, guint, 0) == id) {
    self->just_drawn = TRUE;
    self->drawn_at = time;
  }
}

//whoever plays the video stops it, and this can hear of anything while it does. FALSE when nothing can be done any more
static gboolean
waytator_video_annotate_pause(WaytatorVideoAnnotate *self)
{
  WaytatorVideoEdit *edit = self->edit;

  g_signal_emit(self, waytator_video_annotate_signals[SIGNAL_PAUSE], 0);
  return self->active && self->edit != NULL && self->edit == edit && !waytator_video_edit_is_locked(edit);
}

//--- a press and what becomes of it

static void
waytator_video_annotate_set_dragged(WaytatorVideoAnnotate *self,
                                    GArray                *objects,
                                    gboolean               moved)
{
  g_clear_pointer(&self->dragged, g_array_unref);
  self->dragged = objects;
  waytator_video_view_set_dragged(self->view, objects, moved);
}

//forgets the press and takes away what it showed, without a word to anyone
static void
waytator_video_annotate_drop_press(WaytatorVideoAnnotate *self)
{
  const WaytatorVideoPress press = self->press;

  self->press = WAYTATOR_VIDEO_PRESS_NONE;
  self->moved = FALSE;
  g_clear_pointer(&self->stroke, waytator_stroke_free);
  g_clear_pointer(&self->originals, g_array_unref);
  if (press == WAYTATOR_VIDEO_PRESS_DRAW) {
    waytator_video_view_set_draft(self->view, NULL);
  } else if (press == WAYTATOR_VIDEO_PRESS_DRAG) {
    waytator_video_annotate_set_dragged(self, NULL, FALSE);
    waytator_video_view_set_guides(self->view, FALSE, FALSE);
  }
}

//the same for what is being written. FALSE when nothing was
static gboolean
waytator_video_annotate_drop_writing(WaytatorVideoAnnotate *self)
{
  if (self->writing == NULL)
    return FALSE;

  g_clear_pointer(&self->writing, waytator_stroke_free);
  g_clear_pointer(&self->writing_before, g_free);
  if (self->writing_id == 0)
    waytator_video_view_set_draft(self->view, NULL);
  else
    waytator_video_annotate_set_dragged(self, NULL, FALSE);
  self->writing_id = 0;
  self->writing_area = (GdkRectangle) { 0 };
  return TRUE;
}

static void
waytator_video_annotate_call_off_press(WaytatorVideoAnnotate *self)
{
  if (self->press == WAYTATOR_VIDEO_PRESS_NONE)
    return;

  waytator_video_annotate_drop_press(self);
  waytator_video_annotate_refresh(self);
}

//a point of the view on the source, held to the part of the picture that shows
static void
waytator_video_annotate_to_picture(const WaytatorVideoPlace *place,
                                   double                   *x,
                                   double                   *y)
{
  *x = CLAMP(*x, place->x, place->x + place->width);
  *y = CLAMP(*y, place->y, place->y + place->height);
  waytator_video_place_point_to_source(place, x, y);
}

static void
waytator_video_annotate_add_point(WaytatorVideoAnnotate *self,
                                  double                 x,
                                  double                 y)
{
  if (self->pressure >= 0.0)
    waytator_stroke_add_pressure_point(self->stroke, x, y, self->pressure);
  else
    waytator_stroke_add_point(self->stroke, x, y);
}

//a stroke in the options' style. the fill and the blur only where the tool has them, so two strokes that are drawn the
//same are the same
static WaytatorStroke *
waytator_video_annotate_new_stroke(WaytatorVideoAnnotate    *self,
                                   const WaytatorVideoState *state)
{
  const WaytatorTool tool = self->style.tool;

  return waytator_stroke_new(tool,
                             self->style.size * waytator_video_annotate_get_size_scale(state),
                             &self->style.color,
                             waytator_annotate_has_fill(tool, TRUE) ? &self->style.fill_color : NULL,
                             tool == WAYTATOR_TOOL_BLUR ? self->style.blur_type : 0);
}

static void
waytator_video_annotate_begin_draw(WaytatorVideoAnnotate    *self,
                                   const WaytatorVideoState *state,
                                   const WaytatorVideoPlace *place,
                                   double                    pressure)
{
  double x = self->press_x;
  double y = self->press_y;

  self->press = WAYTATOR_VIDEO_PRESS_DRAW;
  self->time = waytator_video_view_get_position(self->view);
  self->stroke = waytator_video_annotate_new_stroke(self, state);
  //a stroke follows pressure only if it starts with it, so it never jumps from full width to the pen's
  self->pressure = pressure;
  waytator_video_annotate_to_picture(place, &x, &y);
  waytator_video_annotate_add_point(self, x, y);
  if (waytator_tool_is_shape(self->stroke->tool))
    waytator_stroke_add_point(self->stroke, x, y);
  else
    waytator_video_view_set_draft(self->view, self->stroke);
}

//the strokes of a list of objects, only good for as long as the list
static GPtrArray *
waytator_video_annotate_get_strokes(const GArray *objects)
{
  GPtrArray *strokes = g_ptr_array_sized_new(objects->len);

  for (guint i = 0; i < objects->len; i++)
    g_ptr_array_add(strokes, (gpointer) waytator_video_object_get_stroke(waytator_video_objects_get(objects, i)->object));
  return strokes;
}

//a move starts from the edge of the picture for what was outside of it, so it is there at once and then goes along with
//the pointer. nothing of it shows before the press has become a drag
static void
waytator_video_annotate_bring_in_originals(WaytatorVideoAnnotate    *self,
                                           const WaytatorVideoPlace *place)
{
  g_autoptr(GPtrArray) strokes = g_ptr_array_new_with_free_func((GDestroyNotify) waytator_stroke_free);
  GArray *brought;

  for (guint i = 0; i < self->originals->len; i++)
    g_ptr_array_add(strokes,
                    waytator_stroke_copy(waytator_video_object_get_stroke(
                      waytator_video_objects_get(self->originals, i)->object)));
  if (!waytator_video_reach_bring_in(place, (WaytatorStroke *const *) strokes->pdata, strokes->len))
    return;

  brought = waytator_video_objects_new();
  for (guint i = 0; i < self->originals->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(self->originals, i);
    g_autoptr(WaytatorVideoObject) object =
      waytator_video_object_new(waytator_stroke_copy(g_ptr_array_index(strokes, i)));

    waytator_video_objects_add(brought, placed->id, placed->start, placed->end, object);
  }
  g_array_unref(self->originals);
  self->originals = brought;
}

static void
waytator_video_annotate_begin_drag(WaytatorVideoAnnotate    *self,
                                   const WaytatorVideoPlace *place,
                                   WaytatorHandle            handle)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_annotate_get_state(self);
  g_autoptr(GArray) showing = waytator_video_annotate_get_showing(self, state);
  g_autoptr(GPtrArray) shown = waytator_video_annotate_filter_selected(self, showing);
  //a move takes along what is selected but doesn't show now, a handle belongs to the one that shows it
  g_autoptr(GPtrArray) held = handle == WAYTATOR_HANDLE_MOVE
                            ? waytator_video_annotate_filter_selected(self, waytator_video_state_get_objects(state))
                            : g_ptr_array_ref(shown);
  g_autoptr(GPtrArray) shown_originals = NULL;
  WaytatorSelectArea area;

  if (shown->len == 0)
    return;

  self->originals = waytator_video_objects_new();
  for (guint i = 0; i < held->len; i++) {
    const WaytatorVideoPlacedObject *placed = g_ptr_array_index(held, i);

    waytator_video_objects_add(self->originals, placed->id, placed->start, placed->end, placed->object);
  }
  if (handle == WAYTATOR_HANDLE_MOVE)
    waytator_video_annotate_bring_in_originals(self, place);

  self->press = WAYTATOR_VIDEO_PRESS_DRAG;
  self->handle = handle;
  self->start_x = self->press_x;
  self->start_y = self->press_y;
  waytator_video_place_point_to_source(place, &self->start_x, &self->start_y);

  self->middle_x = self->start_x;
  self->middle_y = self->start_y;
  //as they are now that they are in the picture
  shown_originals = waytator_video_annotate_filter_selected(self, self->originals);
  for (guint i = shown_originals->len; i > 0; i--) {
    const WaytatorVideoPlacedObject *placed = g_ptr_array_index(shown_originals, i - 1);

    if (waytator_video_objects_find(showing, placed->id) == NULL)
      g_ptr_array_remove_index(shown_originals, i - 1);
  }
  if (shown_originals->len == 1) {
    const WaytatorVideoPlacedObject *placed = g_ptr_array_index(shown_originals, 0);
    WaytatorSelectBox box;

    if (waytator_select_get_box(waytator_video_object_get_stroke(placed->object), 0.0, &box)) {
      self->middle_x = box.center_x;
      self->middle_y = box.center_y;
    }
  } else if (waytator_video_annotate_get_objects_area(shown_originals, place, &area)) {
    self->middle_x = (area.left + area.right) / 2.0;
    self->middle_y = (area.top + area.bottom) / 2.0;
    waytator_video_place_point_to_source(place, &self->middle_x, &self->middle_y);
  }
}

static void
waytator_video_annotate_begin_press(WaytatorVideoAnnotate *self,
                                    double                 x,
                                    double                 y,
                                    gboolean               is_touch,
                                    double                 pressure)
{
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(GArray) ids = g_array_new(FALSE, FALSE, sizeof(guint));
  WaytatorVideoPlace place;
  WaytatorHandle handle;
  gboolean outside;

  waytator_video_annotate_call_off_press(self);
  if (self->edit == NULL
      || waytator_video_edit_is_locked(self->edit)
      || !waytator_video_view_get_place(self->view, &place))
    return;

  waytator_video_annotate_settle(self);

  //what was written is kept, and the press is only for that, as it is when it closes a popover
  if (self->writing != NULL) {
    waytator_video_annotate_finish_writing(self, TRUE);
    return;
  }

  state = waytator_video_annotate_get_state(self);
  handle = waytator_video_annotate_find(self, state, &place, x, y, is_touch, NULL, NULL);
  if (handle == WAYTATOR_HANDLE_NONE && !waytator_video_annotate_is_inside(&place, x, y)) {
    waytator_video_annotate_select(self, NULL, 0);
    return;
  }

  //where it stops can be another moment than the last one told of, with other objects showing
  if (!waytator_video_annotate_pause(self) || !waytator_video_view_get_place(self->view, &place))
    return;

  waytator_video_state_unref(state);
  state = waytator_video_annotate_get_state(self);
  handle = waytator_video_annotate_find(self, state, &place, x, y, is_touch, ids, &outside);
  self->press_is_touch = is_touch;
  self->press_x = x;
  self->press_y = y;
  self->last_x = x;
  self->last_y = y;

  if (handle != WAYTATOR_HANDLE_NONE) {
    const gboolean selected = ids->len > 0 && waytator_video_annotate_ids_equal(ids, self->selected);

    waytator_video_annotate_select(self, (const guint *) ids->data, ids->len);
    g_signal_emit(self, waytator_video_annotate_signals[SIGNAL_PRESSED], 0);
    if (!self->active || self->edit == NULL)
      return;
    //with a drawing tool it is only being put right, and the next thing is still what the tool is for
    if (self->style.tool == WAYTATOR_TOOL_SELECT) {
      self->just_drawn = FALSE;
    } else if (!selected) {
      self->just_drawn = TRUE;
      self->drawn_at = waytator_video_view_get_position(self->view);
    }
    waytator_video_annotate_begin_drag(self, &place, handle);
    self->holds_outside = outside;
  } else if (self->style.tool == WAYTATOR_TOOL_SELECT || !waytator_video_annotate_is_inside(&place, x, y)) {
    waytator_video_annotate_select(self, NULL, 0);
  } else if (waytator_video_annotate_is_words(self->style.tool)) {
    self->press = WAYTATOR_VIDEO_PRESS_PUT;
  } else {
    waytator_video_annotate_begin_draw(self, state, &place, pressure);
  }
  waytator_video_annotate_refresh(self);
}

static gboolean
waytator_video_annotate_is_past_click(WaytatorVideoAnnotate *self)
{
  return hypot(self->last_x - self->press_x, self->last_y - self->press_y) >= WAYTATOR_ANNOTATE_DRAG_THRESHOLD;
}

static void
waytator_video_annotate_continue_draw(WaytatorVideoAnnotate    *self,
                                      const WaytatorVideoPlace *place,
                                      gboolean                  snap)
{
  double x = self->last_x;
  double y = self->last_y;

  waytator_video_annotate_to_picture(place, &x, &y);
  if (!waytator_tool_is_shape(self->stroke->tool)) {
    waytator_video_annotate_add_point(self, x, y);
    waytator_video_view_set_draft(self->view, self->stroke);
    return;
  }

  //a shape as small as a click is nothing yet
  if (!self->moved)
    return;

  if (snap) {
    const WaytatorPoint *start = &g_array_index(self->stroke->points, WaytatorPoint, 0);

    waytator_annotate_snap_end(self->stroke->tool, start->x, start->y, &x, &y);
  }
  waytator_stroke_set_last_point(self->stroke, x, y);
  waytator_video_view_set_draft(self->view, self->stroke);
}

//holds a move to the middle of the picture where it comes near it
static void
waytator_video_annotate_catch_middle(WaytatorVideoAnnotate    *self,
                                     const WaytatorVideoPlace *place,
                                     double                   *dx,
                                     double                   *dy)
{
  const double middle_x = place->x + place->width / 2.0;
  const double middle_y = place->y + place->height / 2.0;
  double x = self->middle_x + *dx;
  double y = self->middle_y + *dy;
  gboolean down;
  gboolean across;

  waytator_video_place_point_to_target(place, &x, &y);
  down = fabs(x - middle_x) <= WAYTATOR_VIDEO_ANNOTATE_MIDDLE_REACH;
  across = fabs(y - middle_y) <= WAYTATOR_VIDEO_ANNOTATE_MIDDLE_REACH;
  if (down)
    x = middle_x;
  if (across)
    y = middle_y;
  waytator_video_place_point_to_source(place, &x, &y);
  if (down || across) {
    *dx = x - self->middle_x;
    *dy = y - self->middle_y;
  }
}

//the lines through the middle of the picture, where a move has come to rest on them. the edge of the picture can have
//held it off them, as with an outline that would go round all of it
static void
waytator_video_annotate_show_guides(WaytatorVideoAnnotate    *self,
                                    const WaytatorVideoPlace *place,
                                    gboolean                  catches,
                                    double                    dx,
                                    double                    dy)
{
  double x = self->middle_x + dx;
  double y = self->middle_y + dy;

  waytator_video_place_point_to_target(place, &x, &y);
  waytator_video_view_set_guides(self->view,
                                 catches && fabs(x - place->x - place->width / 2.0) < 0.01,
                                 catches && fabs(y - place->y - place->height / 2.0) < 0.01);
}

//what a handle makes of a stroke with the pointer that far along from where it was pressed, 1 for all the way
static WaytatorStroke *
waytator_video_annotate_pull_handle(WaytatorVideoAnnotate *self,
                                    const WaytatorStroke  *original,
                                    double                 x,
                                    double                 y,
                                    double                 along,
                                    gboolean               snap,
                                    double                 size_scale)
{
  WaytatorStroke *stroke = waytator_stroke_copy(original);

  waytator_select_drag(stroke,
                       original,
                       self->handle,
                       self->start_x,
                       self->start_y,
                       self->start_x + (x - self->start_x) * along,
                       self->start_y + (y - self->start_y) * along,
                       snap,
                       size_scale);
  return stroke;
}

static gboolean
waytator_video_annotate_is_in_reach(const WaytatorVideoPlace *place,
                                    const WaytatorStroke     *stroke)
{
  double dx = 0.0;
  double dy = 0.0;

  waytator_video_reach_hold_step(place, &stroke, 1, &dx, &dy);
  return dx == 0.0 && dy == 0.0;
}

//the same with the pointer all the way, or as far as leaves the stroke in reach: the end or the corner across from the
//one that is pulled stays put, so it can't be moved back in instead. one that turns goes about its middle and can be, as
//does one that wasn't in reach to begin with
static WaytatorStroke *
waytator_video_annotate_drag_handle(WaytatorVideoAnnotate    *self,
                                    const WaytatorVideoPlace *place,
                                    const WaytatorStroke     *original,
                                    double                    x,
                                    double                    y,
                                    gboolean                  snap,
                                    double                    size_scale)
{
  WaytatorStroke *stroke = waytator_video_annotate_pull_handle(self, original, x, y, 1.0, snap, size_scale);
  double low = 0.0;
  double high = 1.0;

  if (waytator_video_annotate_is_in_reach(place, stroke))
    return stroke;
  if (self->handle == WAYTATOR_HANDLE_ROTATE || !waytator_video_annotate_is_in_reach(place, original)) {
    waytator_video_reach_bring_in(place, &stroke, 1);
    return stroke;
  }

  for (int i = 0; i < WAYTATOR_VIDEO_ANNOTATE_HALVINGS; i++) {
    const double middle = (low + high) / 2.0;
    g_autoptr(WaytatorStroke) tried = waytator_video_annotate_pull_handle(self, original, x, y, middle, snap, size_scale);

    if (waytator_video_annotate_is_in_reach(place, tried))
      low = middle;
    else
      high = middle;
  }
  waytator_stroke_free(stroke);
  return waytator_video_annotate_pull_handle(self, original, x, y, low, snap, size_scale);
}

static void
waytator_video_annotate_continue_drag(WaytatorVideoAnnotate    *self,
                                      const WaytatorVideoState *state,
                                      const WaytatorVideoPlace *place,
                                      gboolean                  snap)
{
  const double size_scale = waytator_video_annotate_get_size_scale(state);
  GArray *objects;
  double x = self->last_x;
  double y = self->last_y;
  double dx;
  double dy;
  gboolean held = TRUE;

  if (!self->moved)
    return;

  //where the pointer is on the source now, the view can have changed its size or the picture its segment meanwhile
  waytator_video_place_point_to_source(place, &x, &y);
  dx = x - self->start_x;
  dy = y - self->start_y;
  if (self->handle == WAYTATOR_HANDLE_MOVE) {
    g_autoptr(GPtrArray) strokes = waytator_video_annotate_get_strokes(self->originals);

    if (!snap)
      waytator_video_annotate_catch_middle(self, place, &dx, &dy);
    held = waytator_video_reach_hold_step(place,
                                          (const WaytatorStroke *const *) strokes->pdata,
                                          strokes->len,
                                          &dx,
                                          &dy);
    waytator_video_annotate_show_guides(self, place, !snap, dx, dy);
  }

  objects = waytator_video_objects_new();
  for (guint i = 0; i < self->originals->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(self->originals, i);
    const WaytatorStroke *original = waytator_video_object_get_stroke(placed->object);
    WaytatorStroke *stroke;
    g_autoptr(WaytatorVideoObject) object = NULL;

    if (self->handle == WAYTATOR_HANDLE_MOVE) {
      stroke = waytator_stroke_copy(original);
      waytator_stroke_move(stroke, dx, dy);
      //the picture got smaller on the way, and no longer has room for all of them as they lie
      if (!held)
        waytator_video_reach_bring_in(place, &stroke, 1);
    } else {
      stroke = waytator_video_annotate_drag_handle(self, place, original, x, y, snap, size_scale);
    }
    object = waytator_video_object_new(stroke);
    waytator_video_objects_add(objects, placed->id, placed->start, placed->end, object);
  }
  waytator_video_annotate_set_dragged(self, objects, self->handle == WAYTATOR_HANDLE_MOVE);
}

static void
waytator_video_annotate_continue_press(WaytatorVideoAnnotate *self,
                                       double                 x,
                                       double                 y,
                                       double                 pressure,
                                       gboolean               snap)
{
  g_autoptr(WaytatorVideoState) state = NULL;
  WaytatorVideoPlace place;

  if (self->press == WAYTATOR_VIDEO_PRESS_NONE)
    return;

  //nothing of it could be kept, so it stops here and not only once it is let go
  if (waytator_video_edit_is_locked(self->edit) || !waytator_video_view_get_place(self->view, &place)) {
    waytator_video_annotate_call_off_press(self);
    return;
  }

  state = waytator_video_annotate_get_state(self);
  self->last_x = x;
  self->last_y = y;
  self->moved = self->moved || waytator_video_annotate_is_past_click(self);
  if (self->press == WAYTATOR_VIDEO_PRESS_DRAW) {
    if (self->pressure >= 0.0 && pressure >= 0.0)
      self->pressure = pressure;
    waytator_video_annotate_continue_draw(self, &place, snap);
  } else if (self->press == WAYTATOR_VIDEO_PRESS_DRAG) {
    waytator_video_annotate_continue_drag(self, state, &place, snap);
  }
  if (waytator_video_annotate_is_busy(self) != self->busy)
    waytator_video_annotate_refresh(self);
}

static void
waytator_video_annotate_end_draw(WaytatorVideoAnnotate    *self,
                                 const WaytatorVideoState *state,
                                 const WaytatorVideoPlace *place)
{
  WaytatorStroke *stroke = g_steal_pointer(&self->stroke);
  g_autoptr(WaytatorVideoObject) object = NULL;
  const gint64 time = self->time;
  gint64 start;
  gint64 end;
  guint id;

  self->press = WAYTATOR_VIDEO_PRESS_NONE;
  self->moved = FALSE;

  if (waytator_tool_is_shape(stroke->tool)) {
    WaytatorPoint from = g_array_index(stroke->points, WaytatorPoint, 0);
    WaytatorPoint to = g_array_index(stroke->points, WaytatorPoint, stroke->points->len - 1);

    //nothing to see and nothing to press on again
    waytator_video_place_point_to_target(place, &from.x, &from.y);
    waytator_video_place_point_to_target(place, &to.x, &to.y);
    if (hypot(to.x - from.x, to.y - from.y) < WAYTATOR_ANNOTATE_DRAG_THRESHOLD) {
      waytator_stroke_free(stroke);
      waytator_video_view_set_draft(self->view, NULL);
      waytator_video_annotate_select(self, NULL, 0);
      waytator_video_annotate_refresh(self);
      return;
    }
  } else {
    double x = self->last_x;
    double y = self->last_y;

    waytator_video_annotate_to_picture(place, &x, &y);
    waytator_stroke_add_release_point(stroke, x, y);
  }

  waytator_video_state_get_new_object_times(state, stroke->tool, time, &start, &end);
  object = waytator_video_object_new(stroke);
  self->changing++;
  id = waytator_video_edit_add_object(self->edit, object, start, end);
  self->changing--;
  waytator_video_view_finish_draft(self->view, id);
  waytator_video_annotate_select_drawn(self, id, time);
  waytator_video_annotate_refresh(self);
}

//puts what the view shows of a drag into the edit, the very same objects, so nothing is drawn afresh for it
static void
waytator_video_annotate_keep_dragged(WaytatorVideoAnnotate *self)
{
  g_autoptr(GArray) objects = g_steal_pointer(&self->dragged);

  if (objects != NULL) {
    g_autofree guint *ids = g_new(guint, objects->len);
    g_autofree WaytatorVideoObject **changed = g_new(WaytatorVideoObject *, objects->len);

    for (guint i = 0; i < objects->len; i++) {
      const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(objects, i);

      ids[i] = placed->id;
      changed[i] = placed->object;
    }
    self->changing++;
    waytator_video_edit_set_objects(self->edit, ids, changed, objects->len);
    self->changing--;
  }
  waytator_video_view_set_dragged(self->view, NULL, FALSE);
}

static void
waytator_video_annotate_remember_selected_spot(WaytatorVideoAnnotate *self)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_annotate_get_state(self);

  for (guint i = 0; i < self->selected->len; i++) {
    const WaytatorVideoPlacedObject *placed =
      waytator_video_objects_find(waytator_video_state_get_objects(state), g_array_index(self->selected, guint, i));

    if (placed != NULL) {
      const WaytatorVideoPlace place = waytator_video_annotate_get_object_place(self, state, placed);

      waytator_video_annotate_remember_spot(self, &place, waytator_video_object_get_stroke(placed->object));
    }
  }
}

static void waytator_video_annotate_begin_writing(WaytatorVideoAnnotate *self,
                                                  double                 x,
                                                  double                 y,
                                                  gboolean               centered);

//let go of without having moved. a second click on a text or keys opens it, as does a first one with the tool it was
//made with
//of several that are selected a click means the one it lands on, or the word that is a stroke of. what is selected isn't
//let go of any sooner, since the same press can begin to pull all of it along
static void
waytator_video_annotate_pick_one(WaytatorVideoAnnotate    *self,
                                 const WaytatorVideoState *state,
                                 const WaytatorVideoPlace *place)
{
  g_autoptr(GArray) showing = waytator_video_annotate_get_showing(self, state);
  g_autoptr(GArray) ids = g_array_new(FALSE, FALSE, sizeof(guint));
  const WaytatorSelectMetrics metrics = waytator_annotate_get_metrics(waytator_video_place_get_scale(place),
                                                                      self->press_is_touch);
  const WaytatorVideoPlacedObject *picked;
  double x = self->press_x;
  double y = self->press_y;

  waytator_video_place_point_to_source(place, &x, &y);
  picked = waytator_video_annotate_pick(showing, WAYTATOR_TOOL_SELECT, x, y, metrics.reach);
  if (picked == NULL)
    return;

  waytator_video_annotate_add_chip(state, picked->id, ids);
  waytator_video_annotate_select(self, (const guint *) ids->data, ids->len);
}

static void
waytator_video_annotate_clicked(WaytatorVideoAnnotate *self,
                                guint32                time)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_annotate_get_state(self);
  const WaytatorVideoPlacedObject *placed = NULL;
  const guint last_id = self->click_id;
  int double_click_time = 400;

  self->click_id = 0;
  if (self->selected->len == 1)
    placed = waytator_video_objects_find(waytator_video_state_get_objects(state),
                                         g_array_index(self->selected, guint, 0));
  if (placed == NULL)
    return;

  g_object_get(gtk_widget_get_settings(GTK_WIDGET(self->view)), "gtk-double-click-time", &double_click_time, NULL);
  if (waytator_video_object_get_stroke(placed->object)->tool == self->style.tool
      || (last_id == placed->id && time - self->click_time <= (guint32) double_click_time)) {
    waytator_video_annotate_write_object(self, placed->id);
    return;
  }

  self->click_id = placed->id;
  self->click_time = time;
}

static void
waytator_video_annotate_end_press(WaytatorVideoAnnotate *self,
                                  guint32                time)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_annotate_get_state(self);
  const WaytatorVideoPress press = self->press;
  WaytatorVideoPlace place;

  if (press == WAYTATOR_VIDEO_PRESS_NONE)
    return;

  if (waytator_video_edit_is_locked(self->edit) || !waytator_video_view_get_place(self->view, &place)) {
    waytator_video_annotate_call_off_press(self);
    return;
  }

  if (press == WAYTATOR_VIDEO_PRESS_DRAW) {
    waytator_video_annotate_end_draw(self, state, &place);
  } else if (press == WAYTATOR_VIDEO_PRESS_PUT) {
    double x = self->press_x;
    double y = self->press_y;

    waytator_video_annotate_drop_press(self);
    waytator_video_annotate_to_picture(&place, &x, &y);
    waytator_video_annotate_begin_writing(self, x, y, FALSE);
  } else if (self->moved) {
    self->press = WAYTATOR_VIDEO_PRESS_NONE;
    self->moved = FALSE;
    self->click_id = 0;
    g_clear_pointer(&self->originals, g_array_unref);
    waytator_video_annotate_keep_dragged(self);
    waytator_video_view_set_guides(self->view, FALSE, FALSE);
    waytator_video_annotate_remember_selected_spot(self);
    waytator_video_annotate_refresh(self);
  } else if (self->holds_outside) {
    //a click there is one on nothing
    waytator_video_annotate_drop_press(self);
    waytator_video_annotate_select(self, NULL, 0);
    waytator_video_annotate_refresh(self);
  } else {
    waytator_video_annotate_drop_press(self);
    if (self->style.tool == WAYTATOR_TOOL_SELECT && self->selected->len > 1)
      waytator_video_annotate_pick_one(self, state, &place);
    waytator_video_annotate_refresh(self);
    waytator_video_annotate_clicked(self, time);
  }
}

//--- the gestures

static WaytatorPenInput
waytator_video_annotate_classify(GdkEvent *event)
{
  GdkDeviceTool *tool = gdk_event_get_device_tool(event);
  GdkDevice *device = gdk_event_get_device(event);

  return waytator_pen_input_classify(tool != NULL,
                                     tool != NULL ? gdk_device_tool_get_tool_type(tool) : GDK_DEVICE_TOOL_TYPE_UNKNOWN,
                                     device != NULL ? gdk_device_get_source(device) : GDK_SOURCE_KEYBOARD,
                                     gdk_event_get_pointer_emulated(event),
                                     gdk_event_get_time(event));
}

//what the pen presses with, or -1 where that makes no difference
static double
waytator_video_annotate_get_pressure(WaytatorVideoAnnotate *self,
                                     GtkEventController    *controller)
{
  GdkEvent *event = gtk_event_controller_get_current_event(controller);
  GdkDeviceTool *tool;
  double pressure = 0.0;
  gboolean has_axis;

  if (!self->pen_pressure || event == NULL)
    return -1.0;

  has_axis = gdk_event_get_axis(event, GDK_AXIS_PRESSURE, &pressure);
  tool = gdk_event_get_device_tool(event);
  return waytator_tool_event_pressure(self->stroke != NULL ? self->stroke->tool : self->style.tool,
                                      has_axis,
                                      pressure,
                                      tool != NULL ? gdk_device_tool_get_axes(tool) : GDK_AXIS_FLAG_PRESSURE);
}

static gboolean
waytator_video_annotate_is_snap_held(WaytatorVideoAnnotate *self,
                                     GtkEventController    *controller)
{
  return self->snap_modifiers != 0
      && (gtk_event_controller_get_current_event_state(controller) & self->snap_modifiers) == self->snap_modifiers;
}

static void
waytator_video_annotate_drag_begin(GtkGestureDrag        *gesture,
                                   double                 x,
                                   double                 y,
                                   WaytatorVideoAnnotate *self)
{
  g_autoptr(WaytatorVideoAnnotate) alive = g_object_ref(self);
  GdkEvent *event = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(gesture));

  gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
  //there is nothing for a pen's other end to rub out here, and it is turned round for anything but drawing
  if (self->style.tool != WAYTATOR_TOOL_SELECT
      && event != NULL
      && waytator_video_annotate_classify(event) == WAYTATOR_PEN_INPUT_ERASER)
    return;

  waytator_video_annotate_begin_press(self,
                                      x,
                                      y,
                                      gtk_gesture_single_get_current_sequence(GTK_GESTURE_SINGLE(gesture)) != NULL,
                                      waytator_video_annotate_get_pressure(self, GTK_EVENT_CONTROLLER(gesture)));
}

static void
waytator_video_annotate_drag_update(GtkGestureDrag        *gesture,
                                    double                 offset_x,
                                    double                 offset_y,
                                    WaytatorVideoAnnotate *self)
{
  g_autoptr(WaytatorVideoAnnotate) alive = g_object_ref(self);

  waytator_video_annotate_continue_press(self,
                                         self->press_x + offset_x,
                                         self->press_y + offset_y,
                                         waytator_video_annotate_get_pressure(self, GTK_EVENT_CONTROLLER(gesture)),
                                         waytator_video_annotate_is_snap_held(self, GTK_EVENT_CONTROLLER(gesture)));
}

//also comes after a cancel, when there is no press left for it. the drag has been to where it is let go by now
static void
waytator_video_annotate_drag_end(GtkGestureDrag        *gesture,
                                 double                 offset_x,
                                 double                 offset_y,
                                 WaytatorVideoAnnotate *self)
{
  g_autoptr(WaytatorVideoAnnotate) alive = g_object_ref(self);

  (void) offset_x;
  (void) offset_y;

  if (self->press != WAYTATOR_VIDEO_PRESS_NONE)
    waytator_video_annotate_end_press(self, gtk_event_controller_get_current_event_time(GTK_EVENT_CONTROLLER(gesture)));
}

//GTK drops a drag when another button is pressed, a pen's barrel button too, and when it finds the button up without
//having seen it let go. what was drawn by then is kept, like any other. when the touch itself is taken away, the window
//goes or something else grabs the pointer, it was never let go and nothing is kept
static void
waytator_video_annotate_drag_cancelled(GtkGesture            *gesture,
                                       GdkEventSequence      *sequence,
                                       WaytatorVideoAnnotate *self)
{
  g_autoptr(WaytatorVideoAnnotate) alive = g_object_ref(self);
  GdkEvent *event = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(gesture));
  const GdkEventType type = event != NULL ? gdk_event_get_event_type(event) : GDK_DELETE;

  (void) sequence;

  if (type == GDK_BUTTON_PRESS || type == GDK_BUTTON_RELEASE || type == GDK_MOTION_NOTIFY)
    waytator_video_annotate_end_press(self, gdk_event_get_time(event));
  else
    waytator_video_annotate_call_off_press(self);
}

//gives up the touches the gesture has. dropped rather than turned away: a gesture holding a point of one device ignores
//every other until that point ends, and a resting palm would keep the pen from drawing
static void
waytator_video_annotate_drop_fingers(WaytatorVideoAnnotate *self)
{
  if (self->press != WAYTATOR_VIDEO_PRESS_NONE) {
    if (!self->press_is_touch)
      return;
    waytator_video_annotate_call_off_press(self);
  }

  if (g_hash_table_size(self->fingers) > 0)
    gtk_event_controller_reset(GTK_EVENT_CONTROLLER(self->gesture));
}

//ahead of the gesture, so a touch it returns TRUE for never gets there. a palm is ignored, and a second finger calls off
//what the first one does, as it does over an image: neither draws again before all of them are up
static gboolean
waytator_video_annotate_touched(GtkEventControllerLegacy *controller,
                                GdkEvent                 *event,
                                WaytatorVideoAnnotate    *self)
{
  g_autoptr(WaytatorVideoAnnotate) alive = g_object_ref(self);
  GdkEventSequence *sequence = gdk_event_get_event_sequence(event);
  GtkNative *native = gtk_widget_get_native(GTK_WIDGET(self->view));
  gboolean ignored;

  (void) controller;

  //a popover over the video is a surface of its own, with its own controls
  if (native == NULL || gdk_event_get_surface(event) != gtk_native_get_surface(native))
    return FALSE;

  switch (gdk_event_get_event_type(event)) {
  case GDK_TOUCH_BEGIN:
    //an id is used again once its touch has ended
    g_hash_table_remove(self->fingers, sequence);
    g_hash_table_remove(self->idle_fingers, sequence);
    if (self->palm != NULL && waytator_palm_rejection_touch_begin(self->palm, sequence, g_get_monotonic_time()))
      return TRUE;

    g_hash_table_add(self->fingers, sequence);
    if (g_hash_table_size(self->fingers) == 1)
      return FALSE;
    waytator_video_annotate_drop_fingers(self);
    g_hash_table_add(self->idle_fingers, sequence);
    return TRUE;
  case GDK_TOUCH_UPDATE:
    return (self->palm != NULL && waytator_palm_rejection_touch_event(self->palm, sequence, FALSE))
        || g_hash_table_contains(self->idle_fingers, sequence);
  case GDK_TOUCH_END:
  case GDK_TOUCH_CANCEL:
    ignored = self->palm != NULL && waytator_palm_rejection_touch_event(self->palm, sequence, TRUE);
    g_hash_table_remove(self->fingers, sequence);
    return g_hash_table_remove(self->idle_fingers, sequence) || ignored;
  default:
    return FALSE;
  }
}

static void
waytator_video_annotate_pointer_moved(GtkEventControllerMotion *controller,
                                      double                    x,
                                      double                    y,
                                      WaytatorVideoAnnotate    *self)
{
  GdkEvent *event = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(controller));

  if (event != NULL) {
    const WaytatorPenInput input = waytator_video_annotate_classify(event);

    if (input == WAYTATOR_PEN_INPUT_NIB || input == WAYTATOR_PEN_INPUT_ERASER)
      self->pointer_is_pen = TRUE;
    else if (input == WAYTATOR_PEN_INPUT_MOUSE)
      self->pointer_is_pen = FALSE;
  }

  self->pointer_in = TRUE;
  self->pointer_x = x;
  self->pointer_y = y;
  waytator_video_annotate_update_cursor(self);
}

static void
waytator_video_annotate_pointer_left(GtkEventControllerMotion *controller,
                                     WaytatorVideoAnnotate    *self)
{
  (void) controller;

  self->pointer_in = FALSE;
}

//--- what happens around it

static void
waytator_video_annotate_edit_changed(WaytatorVideoEdit     *edit,
                                     WaytatorVideoAnnotate *self)
{
  g_autoptr(WaytatorVideoAnnotate) alive = g_object_ref(self);
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(GArray) left = g_array_new(FALSE, FALSE, sizeof(guint));

  //someone else's change: what was under way was begun on what isn't there any more
  if (self->changing == 0)
    waytator_video_annotate_cancel(self);
  if (self->edit != edit)
    return;

  state = waytator_video_edit_get_state(edit);
  for (guint i = 0; i < self->selected->len; i++) {
    const guint id = g_array_index(self->selected, guint, i);

    if (waytator_video_objects_find(waytator_video_state_get_objects(state), id) != NULL)
      g_array_append_val(left, id);
  }
  if (left->len != self->selected->len) {
    const gboolean just_drawn = self->just_drawn;

    waytator_video_annotate_select(self, (const guint *) left->data, left->len);
    self->just_drawn = just_drawn && self->selected->len > 0;
  }
  waytator_video_annotate_refresh(self);
}

static void
waytator_video_annotate_place_changed(WaytatorVideoView     *view,
                                      WaytatorVideoAnnotate *self)
{
  WaytatorVideoPlace place;

  //cropping, closing, or no room for a picture
  if (self->press != WAYTATOR_VIDEO_PRESS_NONE && !waytator_video_view_get_place(view, &place))
    waytator_video_annotate_call_off_press(self);
  waytator_video_annotate_refresh(self);
}

static void
waytator_video_annotate_get_property(GObject    *object,
                                     guint       id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
  WaytatorVideoAnnotate *self = WAYTATOR_VIDEO_ANNOTATE(object);

  switch (id) {
  case PROP_BUSY:
    g_value_set_boolean(value, waytator_video_annotate_is_busy(self));
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, pspec);
  }
}

static void
waytator_video_annotate_dispose(GObject *object)
{
  WaytatorVideoAnnotate *self = WAYTATOR_VIDEO_ANNOTATE(object);

  if (self->view != NULL) {
    //whoever listened is letting go of this, and may be half gone itself
    g_signal_handlers_destroy(self);
    waytator_video_annotate_set_active(self, FALSE);
    waytator_video_annotate_set_edit(self, NULL);
    g_clear_signal_handler(&self->place_changed_id, self->view);
    gtk_widget_remove_controller(GTK_WIDGET(self->view), GTK_EVENT_CONTROLLER(g_steal_pointer(&self->gesture)));
    gtk_widget_remove_controller(GTK_WIDGET(self->view), g_steal_pointer(&self->touches));
    gtk_widget_remove_controller(GTK_WIDGET(self->view), g_steal_pointer(&self->motion));
  }
  g_clear_handle_id(&self->warm_up_id, g_source_remove);
  g_clear_object(&self->dot_cursor);
  g_clear_object(&self->nib_cursor);
  g_clear_object(&self->view);

  G_OBJECT_CLASS(waytator_video_annotate_parent_class)->dispose(object);
}

static void
waytator_video_annotate_finalize(GObject *object)
{
  WaytatorVideoAnnotate *self = WAYTATOR_VIDEO_ANNOTATE(object);

  g_array_unref(self->selected);
  g_array_unref(self->marked);
  g_hash_table_unref(self->fingers);
  g_hash_table_unref(self->idle_fingers);

  G_OBJECT_CLASS(waytator_video_annotate_parent_class)->finalize(object);
}

static void
waytator_video_annotate_class_init(WaytatorVideoAnnotateClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS(klass);

  object_class->get_property = waytator_video_annotate_get_property;
  object_class->dispose = waytator_video_annotate_dispose;
  object_class->finalize = waytator_video_annotate_finalize;

  waytator_video_annotate_properties[PROP_BUSY] =
    g_param_spec_boolean("busy", NULL, NULL, FALSE, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
  g_object_class_install_properties(object_class, N_PROPS, waytator_video_annotate_properties);

  waytator_video_annotate_signals[SIGNAL_SELECTION_CHANGED] = g_signal_new("selection-changed",
                                                                           G_TYPE_FROM_CLASS(klass),
                                                                           G_SIGNAL_RUN_LAST,
                                                                           0,
                                                                           NULL,
                                                                           NULL,
                                                                           NULL,
                                                                           G_TYPE_NONE,
                                                                           0);
  waytator_video_annotate_signals[SIGNAL_AREA_CHANGED] = g_signal_new("area-changed",
                                                                      G_TYPE_FROM_CLASS(klass),
                                                                      G_SIGNAL_RUN_LAST,
                                                                      0,
                                                                      NULL,
                                                                      NULL,
                                                                      NULL,
                                                                      G_TYPE_NONE,
                                                                      0);
  waytator_video_annotate_signals[SIGNAL_WRITING_CHANGED] = g_signal_new("writing-changed",
                                                                         G_TYPE_FROM_CLASS(klass),
                                                                         G_SIGNAL_RUN_LAST,
                                                                         0,
                                                                         NULL,
                                                                         NULL,
                                                                         NULL,
                                                                         G_TYPE_NONE,
                                                                         0);
  waytator_video_annotate_signals[SIGNAL_PAUSE] = g_signal_new("pause",
                                                               G_TYPE_FROM_CLASS(klass),
                                                               G_SIGNAL_RUN_LAST,
                                                               0,
                                                               NULL,
                                                               NULL,
                                                               NULL,
                                                               G_TYPE_NONE,
                                                               0);
  waytator_video_annotate_signals[SIGNAL_PRESSED] = g_signal_new("pressed",
                                                                 G_TYPE_FROM_CLASS(klass),
                                                                 G_SIGNAL_RUN_LAST,
                                                                 0,
                                                                 NULL,
                                                                 NULL,
                                                                 NULL,
                                                                 G_TYPE_NONE,
                                                                 0);
  waytator_video_annotate_signals[SIGNAL_SEEK] = g_signal_new("seek",
                                                              G_TYPE_FROM_CLASS(klass),
                                                              G_SIGNAL_RUN_LAST,
                                                              0,
                                                              NULL,
                                                              NULL,
                                                              NULL,
                                                              G_TYPE_NONE,
                                                              1,
                                                              G_TYPE_INT64);
}

static void
waytator_video_annotate_init(WaytatorVideoAnnotate *self)
{
  self->style = (WaytatorVideoAnnotateStyle) { .tool = WAYTATOR_TOOL_SELECT, .size = 1.0 };
  self->selected = g_array_new(FALSE, FALSE, sizeof(guint));
  self->marked = g_array_new(FALSE, FALSE, sizeof(guint));
  self->fingers = g_hash_table_new(NULL, NULL);
  self->idle_fingers = g_hash_table_new(NULL, NULL);
}

WaytatorVideoAnnotate *
waytator_video_annotate_new(WaytatorVideoView *view)
{
  WaytatorVideoAnnotate *self;

  g_return_val_if_fail(WAYTATOR_IS_VIDEO_VIEW(view), NULL);

  self = g_object_new(WAYTATOR_TYPE_VIDEO_ANNOTATE, NULL);
  self->view = g_object_ref(view);
  self->place_changed_id = g_signal_connect(view,
                                            "place-changed",
                                            G_CALLBACK(waytator_video_annotate_place_changed),
                                            self);

  self->gesture = gtk_gesture_drag_new();
  gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(self->gesture), GDK_BUTTON_PRIMARY);
  g_signal_connect(self->gesture, "drag-begin", G_CALLBACK(waytator_video_annotate_drag_begin), self);
  g_signal_connect(self->gesture, "drag-update", G_CALLBACK(waytator_video_annotate_drag_update), self);
  g_signal_connect(self->gesture, "drag-end", G_CALLBACK(waytator_video_annotate_drag_end), self);
  g_signal_connect(self->gesture, "cancel", G_CALLBACK(waytator_video_annotate_drag_cancelled), self);

  self->touches = gtk_event_controller_legacy_new();
  g_signal_connect(self->touches, "event", G_CALLBACK(waytator_video_annotate_touched), self);

  self->motion = gtk_event_controller_motion_new();
  g_signal_connect(self->motion, "enter", G_CALLBACK(waytator_video_annotate_pointer_moved), self);
  g_signal_connect(self->motion, "motion", G_CALLBACK(waytator_video_annotate_pointer_moved), self);
  g_signal_connect(self->motion, "leave", G_CALLBACK(waytator_video_annotate_pointer_left), self);

  //deaf until it is active
  gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(self->gesture), GTK_PHASE_NONE);
  gtk_event_controller_set_propagation_phase(self->touches, GTK_PHASE_NONE);
  gtk_event_controller_set_propagation_phase(self->motion, GTK_PHASE_NONE);
  gtk_widget_add_controller(GTK_WIDGET(view), GTK_EVENT_CONTROLLER(self->gesture));
  gtk_widget_add_controller(GTK_WIDGET(view), self->touches);
  gtk_widget_add_controller(GTK_WIDGET(view), self->motion);
  return self;
}

void
waytator_video_annotate_set_edit(WaytatorVideoAnnotate *self,
                                 WaytatorVideoEdit     *edit)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self));
  g_return_if_fail(edit == NULL || WAYTATOR_IS_VIDEO_EDIT(edit));

  if (self->edit == edit)
    return;

  waytator_video_annotate_cancel(self);
  waytator_video_annotate_select(self, NULL, 0);
  if (self->edit != NULL)
    g_clear_signal_handler(&self->edit_changed_id, self->edit);
  g_set_object(&self->edit, edit);
  self->playing = FALSE;
  memset(self->spots, 0, sizeof self->spots);
  if (edit != NULL)
    self->edit_changed_id = g_signal_connect(edit,
                                             "changed",
                                             G_CALLBACK(waytator_video_annotate_edit_changed),
                                             self);
  waytator_video_annotate_refresh(self);
}

void
waytator_video_annotate_set_active(WaytatorVideoAnnotate *self,
                                   gboolean               active)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self));

  active = active != FALSE;
  if (self->active == active)
    return;

  if (!active) {
    GHashTableIter iter;
    gpointer sequence;

    waytator_video_annotate_cancel(self);
    waytator_video_annotate_select(self, NULL, 0);
    gtk_event_controller_reset(GTK_EVENT_CONTROLLER(self->gesture));
    //their ends won't come by here any more
    g_hash_table_iter_init(&iter, self->fingers);
    while (self->palm != NULL && g_hash_table_iter_next(&iter, &sequence, NULL))
      waytator_palm_rejection_touch_event(self->palm, sequence, TRUE);
    g_hash_table_remove_all(self->fingers);
    g_hash_table_remove_all(self->idle_fingers);
    self->pointer_in = FALSE;
    if (!waytator_video_view_get_cropping(self->view))
      gtk_widget_set_cursor(GTK_WIDGET(self->view), NULL);
  }

  self->active = active;
  gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(self->gesture),
                                             active ? GTK_PHASE_BUBBLE : GTK_PHASE_NONE);
  gtk_event_controller_set_propagation_phase(self->touches, active ? GTK_PHASE_CAPTURE : GTK_PHASE_NONE);
  gtk_event_controller_set_propagation_phase(self->motion, active ? GTK_PHASE_BUBBLE : GTK_PHASE_NONE);
  waytator_video_annotate_refresh(self);
}

gboolean
waytator_video_annotate_get_active(WaytatorVideoAnnotate *self)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self), FALSE);

  return self->active;
}

static gboolean
waytator_video_annotate_warm_up(gpointer user_data)
{
  WaytatorVideoAnnotate *self = WAYTATOR_VIDEO_ANNOTATE(user_data);
  GtkNative *native = gtk_widget_get_native(GTK_WIDGET(self->view));
  GskRenderer *renderer = native != NULL ? gtk_native_get_renderer(native) : NULL;

  self->warm_up_id = 0;
  if (renderer != NULL && gsk_renderer_is_realized(renderer))
    waytator_video_blur_warm_up(renderer);
  return G_SOURCE_REMOVE;
}

void
waytator_video_annotate_set_style(WaytatorVideoAnnotate            *self,
                                  const WaytatorVideoAnnotateStyle *style)
{
  gboolean other_tool;

  g_return_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self));

  other_tool = style->tool != self->style.tool;
  self->style = *style;
  if (other_tool && style->tool == WAYTATOR_TOOL_BLUR && self->warm_up_id == 0)
    self->warm_up_id = g_idle_add_full(G_PRIORITY_LOW, waytator_video_annotate_warm_up, self, NULL);

  if (other_tool) {
    //typed words aren't thrown away for a tool that was picked meanwhile
    waytator_video_annotate_finish_writing(self, TRUE);
    if (style->tool != WAYTATOR_TOOL_SELECT) {
      if (self->press == WAYTATOR_VIDEO_PRESS_DRAG)
        waytator_video_annotate_call_off_press(self);
      waytator_video_annotate_select(self, NULL, 0);
    }
    waytator_video_annotate_refresh(self);
  }
  waytator_video_annotate_update_cursor(self);
}

void
waytator_video_annotate_set_input(WaytatorVideoAnnotate *self,
                                  GdkModifierType        snap_modifiers,
                                  gboolean               pen_pressure)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self));

  self->snap_modifiers = snap_modifiers;
  self->pen_pressure = pen_pressure;
}

void
waytator_video_annotate_set_palm_rejection(WaytatorVideoAnnotate *self,
                                           WaytatorPalmRejection *palm)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self));

  self->palm = palm;
}

void
waytator_video_annotate_call_off_touches(WaytatorVideoAnnotate *self)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self));

  waytator_video_annotate_drop_fingers(self);
}

void
waytator_video_annotate_set_playhead(WaytatorVideoAnnotate *self,
                                     gint64                 time,
                                     gboolean               playing)
{
  g_autoptr(WaytatorVideoState) state = NULL;

  g_return_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self));

  self->playing = playing;
  if (self->edit == NULL)
    return;

  state = waytator_video_annotate_get_state(self);
  if (self->just_drawn && (playing || waytator_video_state_snap_time(state, time) != self->drawn_at))
    waytator_video_annotate_select(self, NULL, 0);
  waytator_video_annotate_refresh(self);
}

const guint *
waytator_video_annotate_get_selected(WaytatorVideoAnnotate *self,
                                     guint                 *n_ids)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self), NULL);

  if (n_ids != NULL)
    *n_ids = self->selected->len;
  return self->selected->len > 0 ? (const guint *) self->selected->data : NULL;
}

void
waytator_video_annotate_set_selected(WaytatorVideoAnnotate *self,
                                     const guint           *ids,
                                     guint                  n_ids)
{
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(GArray) known = g_array_new(FALSE, FALSE, sizeof(guint));

  g_return_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self));

  state = waytator_video_annotate_get_state(self);
  for (guint i = 0; state != NULL && i < n_ids; i++) {
    if (waytator_video_objects_find(waytator_video_state_get_objects(state), ids[i]) != NULL
        && !waytator_video_annotate_ids_have(known, ids[i]))
      g_array_append_val(known, ids[i]);
  }

  if (!waytator_video_annotate_ids_equal(known, self->selected)) {
    //what is dragged is what is selected
    if (self->press == WAYTATOR_VIDEO_PRESS_DRAG)
      waytator_video_annotate_call_off_press(self);
    waytator_video_annotate_select(self, (const guint *) known->data, known->len);
  } else if (self->just_drawn) {
    //chosen by hand by now. when it only comes back from someone who was just told of it, whoever told sets this after
    self->just_drawn = FALSE;
    waytator_video_annotate_refresh(self);
  }
}

guint
waytator_video_annotate_find_at(WaytatorVideoAnnotate *self,
                                double                 x,
                                double                 y)
{
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(GArray) showing = NULL;
  const WaytatorVideoPlacedObject *picked;
  WaytatorVideoPlace place;

  g_return_val_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self), 0);

  if (self->edit == NULL
      || !waytator_video_view_get_place(self->view, &place)
      || !waytator_video_annotate_is_inside(&place, x, y))
    return 0;

  state = waytator_video_annotate_get_state(self);
  showing = waytator_video_annotate_get_showing(self, state);
  waytator_video_place_point_to_source(&place, &x, &y);
  picked = waytator_video_annotate_pick(showing,
                                        WAYTATOR_TOOL_SELECT,
                                        x,
                                        y,
                                        waytator_annotate_get_metrics(waytator_video_place_get_scale(&place),
                                                                      FALSE).reach);
  return picked != NULL ? picked->id : 0;
}

void
waytator_video_annotate_choose(WaytatorVideoAnnotate *self,
                               guint                  id)
{
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(GArray) ids = g_array_new(FALSE, FALSE, sizeof(guint));

  g_return_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self));

  if (self->edit == NULL)
    return;

  state = waytator_video_annotate_get_state(self);
  waytator_video_annotate_add_chip(state, id, ids);
  waytator_video_annotate_set_selected(self, (const guint *) ids->data, ids->len);
}

gboolean
waytator_video_annotate_get_selected_style(WaytatorVideoAnnotate      *self,
                                           WaytatorVideoAnnotateStyle *style)
{
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(GPtrArray) selected = NULL;
  const WaytatorStroke *stroke = NULL;

  g_return_val_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self), FALSE);

  if (self->edit == NULL || self->selected->len == 0)
    return FALSE;

  //a blur is always beneath the others, wherever it is in the list
  state = waytator_video_annotate_get_state(self);
  selected = waytator_video_annotate_filter_selected(self, waytator_video_state_get_objects(state));
  for (guint i = selected->len; i > 0; i--) {
    const WaytatorVideoPlacedObject *placed = g_ptr_array_index(selected, i - 1);

    if (stroke == NULL)
      stroke = waytator_video_object_get_stroke(placed->object);
    if (!waytator_video_object_is_blur(placed->object)) {
      stroke = waytator_video_object_get_stroke(placed->object);
      break;
    }
  }
  if (stroke == NULL)
    return FALSE;

  *style = (WaytatorVideoAnnotateStyle) {
    .tool = stroke->tool,
    .size = stroke->width / waytator_video_annotate_get_size_scale(state),
    .color = { (float) stroke->r, (float) stroke->g, (float) stroke->b, (float) stroke->a },
    .fill_color = { (float) stroke->fill_r, (float) stroke->fill_g, (float) stroke->fill_b, (float) stroke->fill_a },
    .blur_type = stroke->blur_type,
  };
  return TRUE;
}

//whether a key or button that is for the selection finds one it can change now. a drag or something being written has
//hold of it, and so does whatever locked the edit
static gboolean
waytator_video_annotate_can_change(WaytatorVideoAnnotate *self)
{
  return self->edit != NULL
      && self->selected->len > 0
      && self->press == WAYTATOR_VIDEO_PRESS_NONE
      && self->writing == NULL
      && !waytator_video_edit_is_locked(self->edit);
}

//whether such a key has to stop here all the same. a Delete that found the selection in the middle of a drag would go on
//and cut footage out instead
static gboolean
waytator_video_annotate_is_occupied(WaytatorVideoAnnotate *self)
{
  return self->press != WAYTATOR_VIDEO_PRESS_NONE || self->writing != NULL;
}

//puts a changed copy of what is selected into the edit
static gboolean
waytator_video_annotate_set_strokes(WaytatorVideoAnnotate *self,
                                    GPtrArray             *placed,
                                    GPtrArray             *strokes)
{
  g_autofree guint *ids = g_new(guint, MAX(placed->len, 1));
  g_autofree WaytatorVideoObject **objects = g_new(WaytatorVideoObject *, MAX(placed->len, 1));
  gboolean changed;

  for (guint i = 0; i < placed->len; i++) {
    ids[i] = ((const WaytatorVideoPlacedObject *) g_ptr_array_index(placed, i))->id;
    objects[i] = waytator_video_object_new(g_ptr_array_index(strokes, i));
  }
  self->changing++;
  changed = waytator_video_edit_set_objects(self->edit, ids, objects, placed->len);
  self->changing--;
  for (guint i = 0; i < placed->len; i++)
    waytator_video_object_unref(objects[i]);
  return changed;
}

static void
waytator_video_annotate_apply_style(WaytatorStroke                   *stroke,
                                    const WaytatorVideoPlace         *place,
                                    double                            size_scale,
                                    const WaytatorVideoAnnotateStyle *values,
                                    WaytatorVideoAnnotateField        fields)
{
  const double width = stroke->width;
  const gboolean plate = stroke->fill_a > 0.0;
  double x = 0.0;
  double y = 0.0;

  if (waytator_video_annotate_is_words(stroke->tool))
    waytator_video_place_get_anchor(place, stroke, &x, &y);

  if ((fields & WAYTATOR_VIDEO_ANNOTATE_FIELD_SIZE) != 0 && stroke->tool == values->tool)
    stroke->width = values->size * size_scale;
  if ((fields & WAYTATOR_VIDEO_ANNOTATE_FIELD_COLOR) != 0 && stroke->tool != WAYTATOR_TOOL_BLUR) {
    stroke->r = values->color.red;
    stroke->g = values->color.green;
    stroke->b = values->color.blue;
    stroke->a = values->color.alpha;
  }
  if ((fields & WAYTATOR_VIDEO_ANNOTATE_FIELD_FILL_COLOR) != 0 && waytator_annotate_has_fill(stroke->tool, TRUE)) {
    stroke->fill_r = values->fill_color.red;
    stroke->fill_g = values->fill_color.green;
    stroke->fill_b = values->fill_color.blue;
    stroke->fill_a = values->fill_color.alpha;
  }
  if ((fields & WAYTATOR_VIDEO_ANNOTATE_FIELD_BLUR_TYPE) != 0 && stroke->tool == WAYTATOR_TOOL_BLUR)
    stroke->blur_type = values->blur_type;

  //in a mirrored segment a text is mirrored back about the middle of its box, which is another one now
  if (waytator_video_annotate_is_words(stroke->tool) && (stroke->width != width || plate != (stroke->fill_a > 0.0)))
    waytator_video_place_set_anchor(place, stroke, x, y);
}

gboolean
waytator_video_annotate_restyle(WaytatorVideoAnnotate            *self,
                                const WaytatorVideoAnnotateStyle *values,
                                WaytatorVideoAnnotateField        fields)
{
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(GPtrArray) selected = NULL;
  g_autoptr(GPtrArray) strokes = g_ptr_array_new();

  g_return_val_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self), FALSE);

  if (!waytator_video_annotate_can_change(self))
    return FALSE;

  waytator_video_annotate_settle(self);
  state = waytator_video_annotate_get_state(self);
  selected = waytator_video_annotate_filter_selected(self, waytator_video_state_get_objects(state));
  for (guint i = 0; i < selected->len; i++) {
    const WaytatorVideoPlacedObject *placed = g_ptr_array_index(selected, i);
    const WaytatorVideoPlace place = waytator_video_annotate_get_object_place(self, state, placed);
    const WaytatorVideoPlace reach = waytator_video_annotate_get_reach_place(self, state, placed);
    WaytatorStroke *stroke = waytator_stroke_copy(waytator_video_object_get_stroke(placed->object));

    waytator_video_annotate_apply_style(stroke,
                                        &place,
                                        waytator_video_annotate_get_size_scale(state),
                                        values,
                                        fields);
    //smaller words may be out of the picture where the big ones reached into it. what was outside stays there, only its
    //size was asked for
    if (stroke->width != waytator_video_object_get_stroke(placed->object)->width
        && waytator_video_reach_shows(&reach, waytator_video_object_get_stroke(placed->object)))
      waytator_video_reach_bring_in(&reach, &stroke, 1);
    g_ptr_array_add(strokes, stroke);
  }
  return waytator_video_annotate_set_strokes(self, selected, strokes);
}

static gboolean
waytator_video_annotate_settle_later(gpointer user_data)
{
  WaytatorVideoAnnotate *self = WAYTATOR_VIDEO_ANNOTATE(user_data);

  self->settle_id = 0;
  waytator_video_annotate_settle(self);
  return G_SOURCE_REMOVE;
}

//moves copies of what is selected by a step as it looks on screen, and leaves each in reach. in a mirrored segment the
//same step goes the other way on the source, so those that go the same way are held together, and only those
static void
waytator_video_annotate_nudge_strokes(WaytatorVideoAnnotate    *self,
                                      const WaytatorVideoState *state,
                                      const GPtrArray          *selected,
                                      const GPtrArray          *strokes,
                                      int                       right,
                                      int                       down)
{
  for (int way = 0; way < 4; way++) {
    g_autoptr(GPtrArray) together = g_ptr_array_new();
    WaytatorVideoPlace reach;
    double dx = 0.0;
    double dy = 0.0;

    for (guint i = 0; i < selected->len; i++) {
      const WaytatorVideoPlacedObject *placed = g_ptr_array_index(selected, i);
      const WaytatorVideoPlace place = waytator_video_annotate_get_object_place(self, state, placed);

      if ((place.flip_horizontal != FALSE) != ((way & 1) != 0) || (place.flip_vertical != FALSE) != ((way & 2) != 0))
        continue;
      dx = right;
      dy = down;
      waytator_video_place_step_to_source(&place, &dx, &dy);
      reach = waytator_video_annotate_get_reach_place(self, state, placed);
      g_ptr_array_add(together, g_ptr_array_index(strokes, i));
    }
    if (together->len == 0)
      continue;

    waytator_video_reach_bring_in(&reach, (WaytatorStroke *const *) together->pdata, together->len);
    waytator_video_reach_hold_step(&reach,
                                   (const WaytatorStroke *const *) together->pdata,
                                   together->len,
                                   &dx,
                                   &dy);
    for (guint i = 0; i < together->len; i++)
      waytator_stroke_move(g_ptr_array_index(together, i), dx, dy);
  }
}

gboolean
waytator_video_annotate_nudge(WaytatorVideoAnnotate *self,
                              int                    right,
                              int                    down)
{
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(GPtrArray) selected = NULL;
  g_autoptr(GPtrArray) strokes = g_ptr_array_new();

  g_return_val_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self), FALSE);

  if (waytator_video_annotate_is_occupied(self))
    return TRUE;
  if (!waytator_video_annotate_can_change(self))
    return FALSE;

  if (!self->nudging) {
    self->nudging = TRUE;
    waytator_video_edit_begin_group(self->edit);
  }

  state = waytator_video_annotate_get_state(self);
  selected = waytator_video_annotate_filter_selected(self, waytator_video_state_get_objects(state));
  for (guint i = 0; i < selected->len; i++) {
    const WaytatorVideoPlacedObject *placed = g_ptr_array_index(selected, i);

    g_ptr_array_add(strokes, waytator_stroke_copy(waytator_video_object_get_stroke(placed->object)));
  }
  waytator_video_annotate_nudge_strokes(self, state, selected, strokes, right, down);
  waytator_video_annotate_set_strokes(self, selected, strokes);
  waytator_video_annotate_remember_selected_spot(self);

  g_clear_handle_id(&self->settle_id, g_source_remove);
  self->settle_id = g_timeout_add(WAYTATOR_VIDEO_ANNOTATE_NUDGE_PAUSE, waytator_video_annotate_settle_later, self);
  return TRUE;
}

void
waytator_video_annotate_settle(WaytatorVideoAnnotate *self)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self));

  g_clear_handle_id(&self->settle_id, g_source_remove);
  if (!self->nudging)
    return;

  self->nudging = FALSE;
  waytator_video_edit_end_group(self->edit);
}

gboolean
waytator_video_annotate_delete(WaytatorVideoAnnotate *self)
{
  g_autoptr(GArray) ids = NULL;
  gboolean deleted;

  g_return_val_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self), FALSE);

  if (waytator_video_annotate_is_occupied(self))
    return TRUE;
  if (!waytator_video_annotate_can_change(self))
    return FALSE;

  waytator_video_annotate_settle(self);
  ids = g_array_copy(self->selected);
  self->changing++;
  deleted = waytator_video_edit_remove_objects(self->edit, (const guint *) ids->data, ids->len);
  self->changing--;
  return deleted;
}

//a copy of what lies outside the picture altogether would be one more that nobody sees, so it comes to its edge
static void
waytator_video_annotate_bring_in_copies(WaytatorVideoAnnotate *self,
                                        const guint           *copies,
                                        guint                  n_copies)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_annotate_get_state(self);
  g_autoptr(GPtrArray) placed = g_ptr_array_new();
  g_autoptr(GPtrArray) strokes = g_ptr_array_new();
  WaytatorVideoPlace place;

  for (guint i = 0; i < n_copies; i++) {
    const WaytatorVideoPlacedObject *copy =
      waytator_video_objects_find(waytator_video_state_get_objects(state), copies[i]);
    const WaytatorStroke *stroke;

    if (copy == NULL)
      continue;
    stroke = waytator_video_object_get_stroke(copy->object);
    place = waytator_video_annotate_get_reach_place(self, state, copy);
    if (waytator_video_reach_shows(&place, stroke))
      continue;
    g_ptr_array_add(placed, (gpointer) copy);
    g_ptr_array_add(strokes, waytator_stroke_copy(stroke));
  }
  if (placed->len == 0)
    return;

  waytator_video_reach_bring_in(&place, (WaytatorStroke *const *) strokes->pdata, strokes->len);
  waytator_video_annotate_set_strokes(self, placed, strokes);
}

gboolean
waytator_video_annotate_duplicate(WaytatorVideoAnnotate *self)
{
  g_autoptr(WaytatorVideoAnnotate) alive = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autofree guint *copies = NULL;
  gint64 start = G_MAXINT64;
  gboolean just_drawn;
  gboolean duplicated;
  guint n_ids;

  g_return_val_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self), FALSE);

  if (waytator_video_annotate_is_occupied(self))
    return TRUE;
  if (!waytator_video_annotate_can_change(self))
    return FALSE;

  alive = g_object_ref(self);
  just_drawn = self->just_drawn;
  n_ids = self->selected->len;
  waytator_video_annotate_settle(self);
  copies = g_new0(guint, n_ids);
  self->changing++;
  waytator_video_edit_begin_group(self->edit);
  duplicated = waytator_video_edit_duplicate_objects(self->edit, (const guint *) self->selected->data, n_ids, copies);
  if (duplicated)
    waytator_video_annotate_bring_in_copies(self, copies, n_ids);
  waytator_video_edit_end_group(self->edit);
  self->changing--;
  if (!duplicated)
    return FALSE;

  state = waytator_video_annotate_get_state(self);
  for (guint i = 0; i < n_ids; i++) {
    const WaytatorVideoPlacedObject *placed =
      waytator_video_objects_find(waytator_video_state_get_objects(state), copies[i]);

    if (placed != NULL)
      start = MIN(start, placed->start);
  }
  waytator_video_annotate_set_selected(self, copies, n_ids);
  g_signal_emit(self, waytator_video_annotate_signals[SIGNAL_SEEK], 0, start);

  //the copy of what was just drawn is as fresh as that was, and is let go of once the playhead goes on from here
  if (just_drawn && self->selected->len > 0) {
    self->just_drawn = TRUE;
    self->drawn_at = waytator_video_view_get_position(self->view);
  }
  return TRUE;
}

gboolean
waytator_video_annotate_escape(WaytatorVideoAnnotate *self)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self), FALSE);

  if (waytator_video_annotate_is_occupied(self)) {
    waytator_video_annotate_cancel(self);
    return TRUE;
  }
  if (self->selected->len == 0)
    return FALSE;

  waytator_video_annotate_select(self, NULL, 0);
  return TRUE;
}

void
waytator_video_annotate_cancel(WaytatorVideoAnnotate *self)
{
  g_autoptr(WaytatorVideoAnnotate) alive = NULL;

  g_return_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self));

  alive = g_object_ref(self);
  waytator_video_annotate_settle(self);
  waytator_video_annotate_call_off_press(self);
  waytator_video_annotate_finish_writing(self, FALSE);
}

//--- writing

//puts what is written where it belongs at the size it has by now
static void
waytator_video_annotate_anchor_writing(WaytatorVideoAnnotate    *self,
                                       const WaytatorVideoPlace *place)
{
  double x = self->anchor_x;
  double y = self->anchor_y;
  WaytatorSelectArea area;

  if (!self->writing_centered) {
    waytator_video_place_point_to_target(place, &x, &y);
    waytator_video_place_set_anchor(place, self->writing, x, y);
    return;
  }

  x = place->x + place->width / 2.0;
  y = place->y + place->height * WAYTATOR_VIDEO_ANNOTATE_LOW;
  waytator_video_place_set_anchor(place, self->writing, x, y);
  waytator_video_annotate_get_words_area(self->writing, place, &area);
  //big ones move up, so they stay in the picture
  y = MIN(y,
          place->y + place->height * (1.0 - WAYTATOR_VIDEO_ANNOTATE_LOW_MARGIN) - (area.bottom - area.top) / 2.0);
  waytator_video_place_set_anchor(place,
                                  self->writing,
                                  2.0 * x - (area.left + area.right) / 2.0,
                                  y + place->y + place->height * WAYTATOR_VIDEO_ANNOTATE_LOW
                                    - (area.top + area.bottom) / 2.0);
}

//the same, and where it can be got at: words that begin at the very edge of the picture, or that hung into it and got
//shorter, move in as far as that takes
static void
waytator_video_annotate_lay_out_writing(WaytatorVideoAnnotate    *self,
                                        const WaytatorVideoPlace *place,
                                        const WaytatorVideoPlace *reach)
{
  waytator_video_annotate_anchor_writing(self, place);
  waytator_video_reach_bring_in(reach, &self->writing, 1);
}

//has the view show what is written, in place of the object it changes
static void
waytator_video_annotate_show_writing(WaytatorVideoAnnotate *self)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_annotate_get_state(self);
  const WaytatorVideoPlacedObject *placed =
    waytator_video_objects_find(waytator_video_state_get_objects(state), self->writing_id);
  const WaytatorVideoPlace place = waytator_video_annotate_get_object_place(self, state, placed);
  const WaytatorVideoPlace reach = waytator_video_annotate_get_reach_place(self, state, placed);

  if (placed == NULL) {
    waytator_video_annotate_lay_out_writing(self, &place, &reach);
    waytator_video_view_set_draft(self->view, self->writing);
    return;
  }

  //back at what it said, it is the object it was, to the last bit
  if (g_strcmp0(self->writing->text, self->writing_before) == 0) {
    waytator_stroke_free(self->writing);
    self->writing = waytator_stroke_copy(waytator_video_object_get_stroke(placed->object));
  } else {
    waytator_video_annotate_lay_out_writing(self, &place, &reach);
  }

  {
    g_autoptr(WaytatorVideoObject) object = waytator_video_object_new(waytator_stroke_copy(self->writing));
    GArray *objects = waytator_video_objects_new();

    waytator_video_objects_add(objects, placed->id, placed->start, placed->end, object);
    waytator_video_annotate_set_dragged(self, objects, FALSE);
  }
}

static void
waytator_video_annotate_tell_writing(WaytatorVideoAnnotate *self)
{
  waytator_video_annotate_refresh(self);
  g_signal_emit(self, waytator_video_annotate_signals[SIGNAL_WRITING_CHANGED], 0);
}

//a new one at a point of the source, or low in the middle of the picture
static void
waytator_video_annotate_begin_writing(WaytatorVideoAnnotate *self,
                                      double                 x,
                                      double                 y,
                                      gboolean               centered)
{
  g_autoptr(WaytatorVideoAnnotate) alive = g_object_ref(self);
  g_autoptr(WaytatorVideoState) state = waytator_video_annotate_get_state(self);
  const WaytatorVideoPlace place = waytator_video_annotate_get_object_place(self, state, NULL);

  //another tool can have been picked between the press and letting go
  if (!waytator_video_annotate_is_words(self->style.tool))
    return;

  self->writing = waytator_video_annotate_new_stroke(self, state);
  self->writing->text = g_strdup("");
  self->writing->rotation = waytator_video_place_get_upright_rotation(&place);
  self->writing_id = 0;
  self->writing_centered = centered;
  self->anchor_x = x;
  self->anchor_y = y;
  self->time = waytator_video_view_get_position(self->view);
  waytator_video_annotate_show_writing(self);
  waytator_video_annotate_tell_writing(self);
}

gboolean
waytator_video_annotate_write_new(WaytatorVideoAnnotate *self)
{
  g_autoptr(WaytatorVideoAnnotate) alive = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  g_autoptr(GArray) showing = NULL;
  const WaytatorVideoPlacedObject *there;
  const WaytatorVideoSpot *spot;
  WaytatorVideoPlace place;
  gint64 start;
  gint64 end;
  double x;
  double y;

  g_return_val_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self), FALSE);

  if (!self->active
      || self->edit == NULL
      || waytator_video_edit_is_locked(self->edit)
      || waytator_video_annotate_is_occupied(self)
      || !waytator_video_annotate_is_words(self->style.tool))
    return FALSE;

  alive = g_object_ref(self);
  waytator_video_annotate_settle(self);
  if (!waytator_video_annotate_pause(self)
      || waytator_video_annotate_is_occupied(self)
      || !waytator_video_annotate_is_words(self->style.tool)
      || !waytator_video_view_get_place(self->view, &place))
    return FALSE;

  spot = waytator_video_annotate_get_spot(self, self->style.tool);
  //low in the middle until there is one, which is where waytator_video_annotate_anchor_writing centers it
  x = place.x + place.width * (spot->known ? spot->across : 0.5);
  y = place.y + place.height * (spot->known ? spot->down : WAYTATOR_VIDEO_ANNOTATE_LOW);
  waytator_video_place_point_to_source(&place, &x, &y);

  //another one at the same place and moment would only hide it. one from a little earlier is let be, though it still shows:
  //shortcuts pressed one after the other are often closer together than they stay. a text begins on its baseline, right at
  //the edge of its ink, so it takes some reach to find the one it was the spot of
  state = waytator_video_annotate_get_state(self);
  showing = waytator_video_annotate_get_showing(self, state);
  waytator_video_state_get_new_object_times(state,
                                            self->style.tool,
                                            waytator_video_view_get_position(self->view),
                                            &start,
                                            &end);
  there = waytator_video_annotate_pick(showing,
                                       self->style.tool,
                                       x,
                                       y,
                                       waytator_annotate_get_metrics(waytator_video_place_get_scale(&place), FALSE).reach);
  if (there != NULL && there->start == start)
    return waytator_video_annotate_write_object(self, there->id);

  waytator_video_annotate_begin_writing(self, x, y, !spot->known);
  return TRUE;
}

gboolean
waytator_video_annotate_write_object(WaytatorVideoAnnotate *self,
                                     guint                  id)
{
  g_autoptr(WaytatorVideoAnnotate) alive = NULL;
  g_autoptr(WaytatorVideoState) state = NULL;
  const WaytatorVideoPlacedObject *placed;
  WaytatorVideoPlace place;

  g_return_val_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self), FALSE);

  if (!self->active || self->edit == NULL || waytator_video_edit_is_locked(self->edit))
    return FALSE;

  state = waytator_video_annotate_get_state(self);
  placed = waytator_video_objects_find(waytator_video_state_get_objects(state), id);
  if (placed == NULL || !waytator_video_annotate_is_words(waytator_video_object_get_stroke(placed->object)->tool))
    return FALSE;
  if (self->writing != NULL && self->writing_id == id)
    return TRUE;

  alive = g_object_ref(self);
  waytator_video_annotate_settle(self);
  waytator_video_annotate_call_off_press(self);
  waytator_video_annotate_finish_writing(self, TRUE);
  if (!waytator_video_annotate_pause(self))
    return FALSE;
  if (!waytator_video_annotate_is_showing(self, state, id))
    g_signal_emit(self, waytator_video_annotate_signals[SIGNAL_SEEK], 0, placed->start);

  //anything can have happened to it while the video was stopped and moved
  g_clear_pointer(&state, waytator_video_state_unref);
  state = waytator_video_annotate_get_state(self);
  placed = state != NULL ? waytator_video_objects_find(waytator_video_state_get_objects(state), id) : NULL;
  if (!self->active || placed == NULL || waytator_video_annotate_is_occupied(self))
    return FALSE;

  waytator_video_annotate_select(self, &id, 1);
  if (self->edit == NULL || waytator_video_annotate_is_occupied(self))
    return FALSE;

  place = waytator_video_annotate_get_object_place(self, state, placed);
  self->writing = waytator_stroke_copy(waytator_video_object_get_stroke(placed->object));
  self->writing_id = id;
  self->writing_before = g_strdup(self->writing->text);
  self->writing_centered = FALSE;
  waytator_video_place_get_anchor(&place, self->writing, &self->anchor_x, &self->anchor_y);
  waytator_video_place_point_to_source(&place, &self->anchor_x, &self->anchor_y);
  waytator_video_annotate_tell_writing(self);
  return TRUE;
}

void
waytator_video_annotate_set_text(WaytatorVideoAnnotate *self,
                                 const char            *text)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self));

  if (self->writing == NULL)
    return;
  if (text == NULL)
    text = "";
  if (g_strcmp0(self->writing->text, text) == 0)
    return;

  //text can be the very one it has now
  {
    char *before = self->writing->text;

    self->writing->text = g_strdup(text);
    g_free(before);
  }
  waytator_video_annotate_show_writing(self);
  waytator_video_annotate_refresh(self);
}

//the words as they are kept, NULL when there is nothing in them. a shortcut is written its one way, which draws the same
static char *
waytator_video_annotate_get_kept_text(const WaytatorStroke *stroke)
{
  g_autofree char *stripped = NULL;

  if (stroke->tool == WAYTATOR_TOOL_KEYS) {
    g_autoptr(GArray) keys = waytator_keys_parse(stroke->text != NULL ? stroke->text : "");

    return waytator_keys_print(keys);
  }

  stripped = g_strstrip(g_strdup(stroke->text != NULL ? stroke->text : ""));
  return *stripped != '\0' ? g_strdup(stroke->text) : NULL;
}

static void
waytator_video_annotate_keep_new_words(WaytatorVideoAnnotate *self)
{
  g_autoptr(WaytatorVideoState) state = waytator_video_annotate_get_state(self);
  const WaytatorVideoPlace place = waytator_video_annotate_get_object_place(self, state, NULL);
  WaytatorStroke *stroke = g_steal_pointer(&self->writing);
  g_autoptr(WaytatorVideoObject) object = NULL;
  const gint64 time = self->time;
  gint64 start;
  gint64 end;
  guint id;

  //one that was centered leaves the next one to be centered too
  if (!self->writing_centered)
    waytator_video_annotate_remember_spot(self, &place, stroke);
  waytator_video_state_get_new_object_times(state, stroke->tool, time, &start, &end);
  object = waytator_video_object_new(stroke);
  self->changing++;
  id = waytator_video_edit_add_object(self->edit, object, start, end);
  self->changing--;
  waytator_video_view_finish_draft(self->view, id);
  waytator_video_annotate_select_drawn(self, id, time);
}

void
waytator_video_annotate_finish_writing(WaytatorVideoAnnotate *self,
                                       gboolean               keep)
{
  g_autoptr(WaytatorVideoAnnotate) alive = NULL;
  g_autofree char *text = NULL;

  g_return_if_fail(WAYTATOR_IS_VIDEO_ANNOTATE(self));

  if (self->writing == NULL)
    return;

  alive = g_object_ref(self);
  if (keep)
    text = waytator_video_annotate_get_kept_text(self->writing);

  if (!keep || (text == NULL && self->writing_id == 0)) {
    waytator_video_annotate_drop_writing(self);
  } else if (text == NULL) {
    const guint id = self->writing_id;

    waytator_video_annotate_drop_writing(self);
    self->changing++;
    waytator_video_edit_remove_objects(self->edit, &id, 1);
    self->changing--;
  } else {
    if (g_strcmp0(text, self->writing->text) != 0) {
      g_free(self->writing->text);
      self->writing->text = g_strdup(text);
      waytator_video_annotate_show_writing(self);
    }
    if (self->writing_id == 0) {
      waytator_video_annotate_keep_new_words(self);
    } else {
      g_clear_pointer(&self->writing, waytator_stroke_free);
      g_clear_pointer(&self->writing_before, g_free);
      self->writing_id = 0;
      waytator_video_annotate_keep_dragged(self);
    }
    self->writing_area = (GdkRectangle) { 0 };
  }
  waytator_video_annotate_tell_writing(self);
}
