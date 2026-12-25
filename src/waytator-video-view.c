#include "waytator-video-view.h"

#include <math.h>

#include "waytator-annotate.h"
#include "waytator-stroke.h"
#include "waytator-video-blur.h"
#include "waytator-video-overlay.h"

//room around the picture while cropping, so the handles on its edges can be grabbed
#define WAYTATOR_VIDEO_VIEW_CROP_MARGIN 24.0
//how much more than its smallest height the picture would like while annotating
#define WAYTATOR_VIDEO_VIEW_DRAWING_HEIGHT 160
#define WAYTATOR_VIDEO_VIEW_HANDLE_REACH 14.0
#define WAYTATOR_VIDEO_VIEW_HANDLE_SIZE 10.0
//the smallest crop, in pixels of the source
#define WAYTATOR_VIDEO_VIEW_MIN_CROP 16.0

//what shows this long after the playhead is drawn before it is due, and what showed a moment ago is kept, for a step back
#define WAYTATOR_VIDEO_VIEW_AHEAD (2 * WAYTATOR_VIDEO_SECOND)
#define WAYTATOR_VIDEO_VIEW_BEHIND (WAYTATOR_VIDEO_SECOND / 2)
//how far the playhead gets before that is worked out again
#define WAYTATOR_VIDEO_VIEW_AHEAD_STEP (WAYTATOR_VIDEO_SECOND / 4)
//pictures drawn before they are due take up no more than this together, and are asked for a few at a time to keep to it
#define WAYTATOR_VIDEO_VIEW_AHEAD_BUDGET (WAYTATOR_VIDEO_OVERLAY_BUDGET / 2)
#define WAYTATOR_VIDEO_VIEW_AHEAD_AT_ONCE 4
//a line that is being drawn is drawn in parts of this many points, so only the last one is ever drawn again
#define WAYTATOR_VIDEO_VIEW_PART_POINTS 64
//what reaches out of the box of a selection: the handles and the outline around them
#define WAYTATOR_VIDEO_VIEW_SELECTION_MARGIN 12.0
//what the knob takes over the picture, that turns what is selected at its top edge
#define WAYTATOR_VIDEO_VIEW_KNOB_ROOM 44.0

typedef enum {
  WAYTATOR_VIDEO_GRAB_NONE = 0,
  WAYTATOR_VIDEO_GRAB_LEFT = 1 << 0,
  WAYTATOR_VIDEO_GRAB_RIGHT = 1 << 1,
  WAYTATOR_VIDEO_GRAB_TOP = 1 << 2,
  WAYTATOR_VIDEO_GRAB_BOTTOM = 1 << 3,
  WAYTATOR_VIDEO_GRAB_MOVE = 1 << 4,
  WAYTATOR_VIDEO_GRAB_NEW = 1 << 5,
} WaytatorVideoGrab;

//a rectangle in the picture as it looks after the rotation, which is how it is shown while cropping
typedef struct {
  double left;
  double top;
  double right;
  double bottom;
} WaytatorVideoBox;

//an object drawn for a place in pixels of the screen, or one to be drawn. the worker makes the layer, and nothing else
//in it changes once it is handed over
typedef struct {
  guint id;
  //counts up with every one asked for, to tell which of two shows the object as it is later
  guint serial;
  //only for later, nothing on screen waits for it
  gboolean ahead;
  WaytatorVideoObject *object;
  WaytatorVideoPlace place;
  //NULL when there is nothing to see of it there
  WaytatorVideoLayer *layer;
  //of the layer, and kept with it so its pixels go to the gpu once. made on the main thread
  GdkTexture *texture;
} WaytatorVideoPicture;

//draws the objects on a thread of its own, since a long line takes longer than a frame has
typedef struct {
  WaytatorVideoView *view;
  GThread *thread;
  GMutex mutex;
  GCond cond;
  gboolean quit;
  //WaytatorVideoPicture without a layer, what is on screen first. what is asked for later takes the place of all of them
  GQueue wanted;
  //the ones that are drawn, for the main thread, which the source of that id is about to take
  GPtrArray *drawn;
  guint drawn_id;
} WaytatorVideoWorker;

//some of the points of a line that is being drawn
typedef struct {
  WaytatorVideoLayer *layer;
  GdkTexture *texture;
} WaytatorVideoPart;

//a stroke that is in no edit yet
typedef struct {
  WaytatorVideoObject *object;
  //the object it became in the edit, whose place it holds until that is drawn. 0 while it is still a draft
  guint id;
  //a line is drawn in parts: WaytatorVideoPart, how many of them won't change any more, and what they are drawn for
  GArray *parts;
  guint n_done;
  WaytatorVideoPlace place;
} WaytatorVideoDraft;

struct _WaytatorVideoView {
  GtkWidget parent_instance;

  WaytatorVideoEdit *edit;
  gulong edit_changed_id;
  WaytatorVideoState *state;
  GdkTexture *texture;
  //the id of the segment the texture is from
  guint segment;
  gint64 position;
  int orientation;
  gboolean cropping;
  gboolean annotating;
  //the height kept free under the picture, 0 unless annotating
  int reserved;

  //the objects of the edit showing at the position, and what stands in for some of them, NULL when nothing is dragged
  GArray *showing;
  GArray *dragged;
  gboolean dragged_moved;
  WaytatorVideoDraft *draft;
  //WaytatorVideoDraft, the ones in the edit that aren't drawn from there yet
  GPtrArray *finished;
  //of guint
  GArray *selected;
  gboolean guide_down;
  gboolean guide_across;
  //what a pen would put down under the pointer, nothing while it has no width
  graphene_rect_t nib;
  gboolean nib_round;
  GdkRGBA nib_color;
  WaytatorVideoBlurCache blurs;

  //NULL until there is something to draw
  WaytatorVideoWorker *worker;
  guint serial;
  //whether the worker may still have something to do
  gboolean drawing;
  //WaytatorVideoPicture, the ones in use now or soon
  GPtrArray *pictures;
  //the picture last shown for an object, by its id, which stands in until there is one of it as it is
  GHashTable *shown;
  //WaytatorVideoPicture without layers, the objects around the position and the places they show in, NULL when they have
  //to be worked out again. and the position and the place of the frame it was done for
  GPtrArray *around;
  gint64 around_position;
  WaytatorVideoPlace around_place;
  gboolean backwards;

  //the marks of the selection as last drawn, and what of
  GPtrArray *marked;
  WaytatorVideoPlace marks_place;
  GdkTexture *marks;
  graphene_rect_t marks_area;

  //what "place-changed" last told of
  gboolean has_place;
  WaytatorVideoPlace place;
  guint place_id;
  GdkSurface *surface;

  GtkGesture *crop_gesture;
  WaytatorVideoGrab grab;
  WaytatorVideoBox grab_box;
  //where the drag started, on the view and on the turned picture
  double press_x;
  double press_y;
  double grab_x;
  double grab_y;
};

G_DEFINE_FINAL_TYPE(WaytatorVideoView, waytator_video_view, GTK_TYPE_WIDGET)

enum {
  SIGNAL_PLACE_CHANGED,
  N_SIGNALS,
};

static guint waytator_video_view_signals[N_SIGNALS];

static void waytator_video_view_update(WaytatorVideoView *self);

static void
waytator_video_view_get_upright_size(WaytatorVideoView *self,
                                     double            *width,
                                     double            *height)
{
  *width = waytator_video_state_get_source_width(self->state);
  *height = waytator_video_state_get_source_height(self->state);
}

//the size the picture takes once rotated, with nothing cropped
static void
waytator_video_view_get_turned_size(WaytatorVideoView *self,
                                    double            *width,
                                    double            *height)
{
  double upright_width;
  double upright_height;

  waytator_video_view_get_upright_size(self, &upright_width, &upright_height);
  if (waytator_video_state_get_rotation(self->state) % 2 == 1) {
    *width = upright_height;
    *height = upright_width;
  } else {
    *width = upright_width;
    *height = upright_height;
  }
}

//a point of the upright picture, where the rotation takes it
static void
waytator_video_view_turn_point(WaytatorVideoView *self,
                               double             x,
                               double             y,
                               double            *turned_x,
                               double            *turned_y)
{
  double width;
  double height;

  waytator_video_view_get_upright_size(self, &width, &height);
  switch (waytator_video_state_get_rotation(self->state)) {
  case 1:
    *turned_x = height - y;
    *turned_y = x;
    break;
  case 2:
    *turned_x = width - x;
    *turned_y = height - y;
    break;
  case 3:
    *turned_x = y;
    *turned_y = width - x;
    break;
  default:
    *turned_x = x;
    *turned_y = y;
  }
}

static void
waytator_video_view_unturn_point(WaytatorVideoView *self,
                                 double             turned_x,
                                 double             turned_y,
                                 double            *x,
                                 double            *y)
{
  double width;
  double height;

  waytator_video_view_get_upright_size(self, &width, &height);
  switch (waytator_video_state_get_rotation(self->state)) {
  case 1:
    *x = turned_y;
    *y = height - turned_x;
    break;
  case 2:
    *x = width - turned_x;
    *y = height - turned_y;
    break;
  case 3:
    *x = width - turned_y;
    *y = turned_x;
    break;
  default:
    *x = turned_x;
    *y = turned_y;
  }
}

static WaytatorVideoBox
waytator_video_view_crop_box(WaytatorVideoView *self)
{
  const WaytatorVideoCrop crop = waytator_video_state_get_crop(self->state);
  WaytatorVideoBox box;
  double x1;
  double y1;
  double x2;
  double y2;

  waytator_video_view_turn_point(self, crop.x, crop.y, &x1, &y1);
  waytator_video_view_turn_point(self, crop.x + crop.width, crop.y + crop.height, &x2, &y2);
  box.left = MIN(x1, x2);
  box.right = MAX(x1, x2);
  box.top = MIN(y1, y2);
  box.bottom = MAX(y1, y2);
  return box;
}

//where the turned picture sits in the widget while cropping, and how far it is scaled
static void
waytator_video_view_crop_layout(WaytatorVideoView *self,
                                double            *origin_x,
                                double            *origin_y,
                                double            *scale)
{
  const double width = gtk_widget_get_width(GTK_WIDGET(self)) - 2 * WAYTATOR_VIDEO_VIEW_CROP_MARGIN;
  const double height = gtk_widget_get_height(GTK_WIDGET(self)) - 2 * WAYTATOR_VIDEO_VIEW_CROP_MARGIN;
  double turned_width;
  double turned_height;

  waytator_video_view_get_turned_size(self, &turned_width, &turned_height);
  *scale = MAX(MIN(width / turned_width, height / turned_height), 0.0001);
  *origin_x = (gtk_widget_get_width(GTK_WIDGET(self)) - turned_width * *scale) / 2.0;
  *origin_y = (gtk_widget_get_height(GTK_WIDGET(self)) - turned_height * *scale) / 2.0;
}

//draws the decoded texture into the upright picture's space. the texture is stretched over the decoded
//picture's size, so a smaller copy of the frame lands in the same place
static void
waytator_video_view_append_upright(WaytatorVideoView *self,
                                   GtkSnapshot       *snapshot,
                                   GdkTexture        *texture)
{
  double width;
  double height;
  double texture_width;
  double texture_height;

  waytator_video_view_get_upright_size(self, &width, &height);
  texture_width = self->orientation % 2 == 1 ? height : width;
  texture_height = self->orientation % 2 == 1 ? width : height;
  gtk_snapshot_save(snapshot);
  gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(width / 2.0, height / 2.0));
  gtk_snapshot_rotate(snapshot, 90.0f * self->orientation);
  gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(-texture_width / 2.0, -texture_height / 2.0));
  gtk_snapshot_append_scaled_texture(snapshot,
                                     texture,
                                     GSK_SCALING_FILTER_LINEAR,
                                     &GRAPHENE_RECT_INIT(0, 0, texture_width, texture_height));
  gtk_snapshot_restore(snapshot);
}

//the segment the picture is from, or once that is gone the one at the position. NULL when there is none at all
static const WaytatorVideoSegment *
waytator_video_view_get_segment(WaytatorVideoView *self)
{
  const int index = waytator_video_state_find_segment(self->state, self->segment);

  if (index >= 0)
    return waytator_video_state_get_segment(self->state, index);
  if (waytator_video_state_get_n_segments(self->state) == 0)
    return NULL;
  return waytator_video_state_get_segment(self->state, waytator_video_state_segment_at(self->state, self->position));
}

//where the result shows, as big as it fits in the middle of the room there is over what is kept free at the bottom. while
//annotating, height it leaves over goes to the knob first. it is never made smaller for that: a picture to draw on is
//worth more than the knob of the few things right at its top, which can be pulled down to turn them
static WaytatorVideoPlace
waytator_video_view_segment_place(WaytatorVideoView          *self,
                                  const WaytatorVideoSegment *segment)
{
  const double width = gtk_widget_get_width(GTK_WIDGET(self));
  const double height = MAX(gtk_widget_get_height(GTK_WIDGET(self)) - self->reserved, 0);
  const double knob_room = self->annotating ? WAYTATOR_VIDEO_VIEW_KNOB_ROOM : 0.0;
  int output_width;
  int output_height;
  double scale;
  double spare;

  waytator_video_state_get_output_size(self->state, &output_width, &output_height);
  scale = MIN(width / output_width, height / output_height);
  spare = height - output_height * scale;
  return waytator_video_place_new_output(self->state,
                                         segment,
                                         (width - output_width * scale) / 2.0,
                                         MAX(spare / 2.0, MIN(spare, knob_room)),
                                         output_width * scale,
                                         output_height * scale);
}

static WaytatorVideoPlace
waytator_video_view_output_place(WaytatorVideoView *self)
{
  return waytator_video_view_segment_place(self, waytator_video_view_get_segment(self));
}

//where the whole picture shows while cropping
static WaytatorVideoPlace
waytator_video_view_cropping_place(WaytatorVideoView *self)
{
  double origin_x;
  double origin_y;
  double scale;
  double turned_width;
  double turned_height;

  waytator_video_view_crop_layout(self, &origin_x, &origin_y, &scale);
  waytator_video_view_get_turned_size(self, &turned_width, &turned_height);
  return waytator_video_place_new_cropping(self->state, origin_x, origin_y, turned_width * scale, turned_height * scale);
}

static WaytatorVideoPlace
waytator_video_view_shown_place(WaytatorVideoView *self)
{
  return self->cropping ? waytator_video_view_cropping_place(self) : waytator_video_view_output_place(self);
}

//tells of another place, unless a layout is under way, see waytator_video_view_size_allocate
static void
waytator_video_view_check_place(WaytatorVideoView *self)
{
  WaytatorVideoPlace place;
  const gboolean has_place = waytator_video_view_get_place(self, &place);

  if (gtk_widget_in_destruction(GTK_WIDGET(self)))
    return;
  if (has_place == self->has_place && (!has_place || waytator_video_place_equal(&place, &self->place)))
    return;

  self->has_place = has_place;
  if (has_place)
    self->place = place;
  g_signal_emit(self, waytator_video_view_signals[SIGNAL_PLACE_CHANGED], 0);
}

//----- the pictures of the objects

static void
waytator_video_picture_clear(gpointer data)
{
  WaytatorVideoPicture *picture = data;

  g_clear_pointer(&picture->object, waytator_video_object_unref);
  g_clear_pointer(&picture->layer, waytator_video_layer_unref);
  g_clear_object(&picture->texture);
}

static void
waytator_video_picture_unref(gpointer data)
{
  g_atomic_rc_box_release_full(data, waytator_video_picture_clear);
}

static WaytatorVideoPicture *
waytator_video_picture_new(guint                     id,
                           WaytatorVideoObject      *object,
                           const WaytatorVideoPlace *place)
{
  WaytatorVideoPicture *picture = g_atomic_rc_box_new0(WaytatorVideoPicture);

  picture->id = id;
  picture->object = waytator_video_object_ref(object);
  picture->place = *place;
  return picture;
}

static gboolean
waytator_video_picture_is_of(const WaytatorVideoPicture *picture,
                             const WaytatorVideoObject  *object,
                             const WaytatorVideoPlace   *place)
{
  return picture->object == object && waytator_video_place_equal(&picture->place, place);
}

//the pixels of a layer, which last as long as the texture does
static GdkTexture *
waytator_video_layer_get_texture(WaytatorVideoLayer *layer)
{
  const int width = cairo_image_surface_get_width(layer->surface);
  const int height = cairo_image_surface_get_height(layer->surface);
  const int stride = cairo_image_surface_get_stride(layer->surface);
  g_autoptr(GBytes) bytes = g_bytes_new_with_free_func(cairo_image_surface_get_data(layer->surface),
                                                       (gsize) stride * height,
                                                       (GDestroyNotify) waytator_video_layer_unref,
                                                       waytator_video_layer_ref(layer));

  return gdk_memory_texture_new(width, height, GDK_MEMORY_DEFAULT, bytes, stride);
}

static gsize
waytator_video_picture_get_size(const WaytatorVideoPicture *picture)
{
  if (picture->layer == NULL)
    return 0;
  return (gsize) cairo_image_surface_get_stride(picture->layer->surface)
       * cairo_image_surface_get_height(picture->layer->surface);
}

static gboolean waytator_video_view_take_drawn(gpointer user_data);

static gpointer
waytator_video_worker_run(gpointer user_data)
{
  WaytatorVideoWorker *worker = user_data;
  g_autoptr(WaytatorVideoOverlay) overlay = waytator_video_overlay_new(WAYTATOR_VIDEO_OVERLAY_BUDGET);

  g_mutex_lock(&worker->mutex);
  while (!worker->quit) {
    WaytatorVideoPicture *picture = g_queue_pop_head(&worker->wanted);

    if (picture == NULL) {
      g_cond_wait(&worker->cond, &worker->mutex);
      continue;
    }

    g_mutex_unlock(&worker->mutex);
    picture->layer = waytator_video_overlay_get(overlay, picture->object, &picture->place);
    g_mutex_lock(&worker->mutex);

    g_ptr_array_add(worker->drawn, picture);
    //before the next frame is put together, so it can have it
    if (worker->drawn_id == 0 && !worker->quit)
      worker->drawn_id = g_idle_add_full(G_PRIORITY_HIGH_IDLE, waytator_video_view_take_drawn, worker->view, NULL);
  }
  g_mutex_unlock(&worker->mutex);
  return NULL;
}

static WaytatorVideoWorker *
waytator_video_worker_new(WaytatorVideoView *view)
{
  WaytatorVideoWorker *worker = g_new0(WaytatorVideoWorker, 1);

  worker->view = view;
  worker->drawn = g_ptr_array_new_with_free_func(waytator_video_picture_unref);
  g_queue_init(&worker->wanted);
  g_mutex_init(&worker->mutex);
  g_cond_init(&worker->cond);
  worker->thread = g_thread_new("waytator-objects", waytator_video_worker_run, worker);
  return worker;
}

//waits for the object being drawn, which is over in a moment. what else was wanted is dropped
static void
waytator_video_worker_free(WaytatorVideoWorker *worker)
{
  g_mutex_lock(&worker->mutex);
  worker->quit = TRUE;
  g_cond_signal(&worker->cond);
  g_mutex_unlock(&worker->mutex);
  g_thread_join(worker->thread);

  g_clear_handle_id(&worker->drawn_id, g_source_remove);
  g_queue_clear_full(&worker->wanted, waytator_video_picture_unref);
  g_ptr_array_unref(worker->drawn);
  g_mutex_clear(&worker->mutex);
  g_cond_clear(&worker->cond);
  g_free(worker);
}

//a view's place in pixels of the screen, which is what objects are drawn for, or they would come out soft wherever the
//screen's scale or the view's place on its window isn't whole
typedef struct {
  double origin_x;
  double origin_y;
  double scale;
  WaytatorVideoPlace place;
} WaytatorVideoPixels;

static WaytatorVideoPixels
waytator_video_view_to_pixels(WaytatorVideoView        *self,
                              const WaytatorVideoPlace *place)
{
  GtkNative *native = gtk_widget_get_native(GTK_WIDGET(self));
  GdkSurface *surface = native != NULL ? gtk_native_get_surface(native) : NULL;
  WaytatorVideoPixels pixels = { .scale = 1.0 };
  graphene_point_t origin;

  if (surface != NULL
      && gtk_widget_compute_point(GTK_WIDGET(self), GTK_WIDGET(native), &GRAPHENE_POINT_INIT(0, 0), &origin)) {
    double native_x;
    double native_y;

    gtk_native_get_surface_transform(native, &native_x, &native_y);
    pixels.origin_x = origin.x + native_x;
    pixels.origin_y = origin.y + native_y;
    pixels.scale = gdk_surface_get_scale(surface);
  }
  pixels.place = waytator_video_place_to_pixels(place, pixels.origin_x, pixels.origin_y, pixels.scale);
  return pixels;
}

static WaytatorVideoPicture *
waytator_video_view_find_picture(WaytatorVideoView         *self,
                                 const WaytatorVideoObject *object,
                                 const WaytatorVideoPlace  *place)
{
  for (guint i = 0; i < self->pictures->len; i++) {
    WaytatorVideoPicture *picture = g_ptr_array_index(self->pictures, i);

    if (waytator_video_picture_is_of(picture, object, place))
      return picture;
  }
  return NULL;
}

//an object as it shows now, dragged or not
static WaytatorVideoObject *
waytator_video_view_get_shown_object(WaytatorVideoView               *self,
                                     const WaytatorVideoPlacedObject *placed)
{
  const WaytatorVideoPlacedObject *dragged = self->dragged != NULL
                                           ? waytator_video_objects_find(self->dragged, placed->id)
                                           : NULL;

  return dragged != NULL ? dragged->object : placed->object;
}

//the picture an object shows with while it is only moved: that of the object it was moved from, at another place. NULL
//when there is none, or when the edge of the picture cut some or all of it off that would now have to show
static WaytatorVideoPicture *
waytator_video_view_find_moved(WaytatorVideoView               *self,
                               const WaytatorVideoPlacedObject *placed,
                               const WaytatorVideoPlace        *place)
{
  WaytatorVideoPicture *picture = self->dragged_moved
                                ? waytator_video_view_find_picture(self, placed->object, place)
                                : NULL;

  return picture != NULL && picture->layer != NULL && !picture->layer->clipped ? picture : NULL;
}

static void
waytator_video_view_forget_around(WaytatorVideoView *self)
{
  g_clear_pointer(&self->around, g_ptr_array_unref);
}

//the objects that show just before and after the position, each with the place it has in its own segment, which can be
//flipped another way than the one showing. those that are due first come first
static void
waytator_video_view_look_around(WaytatorVideoView        *self,
                                const WaytatorVideoPlace *shown_place)
{
  const gint64 duration = waytator_video_state_get_duration(self->state);
  const gint64 first = self->position - (self->backwards ? WAYTATOR_VIDEO_VIEW_AHEAD : WAYTATOR_VIDEO_VIEW_BEHIND);
  const gint64 last = self->position + (self->backwards ? WAYTATOR_VIDEO_VIEW_BEHIND : WAYTATOR_VIDEO_VIEW_AHEAD);
  guint first_index;
  guint last_index;

  if (self->around != NULL
      && ABS(self->position - self->around_position) < WAYTATOR_VIDEO_VIEW_AHEAD_STEP
      && waytator_video_place_equal(&self->around_place, shown_place))
    return;

  waytator_video_view_forget_around(self);
  self->around_place = *shown_place;
  self->around = g_ptr_array_new_with_free_func(waytator_video_picture_unref);
  self->around_position = self->position;
  if (waytator_video_state_get_n_segments(self->state) == 0)
    return;

  first_index = waytator_video_state_segment_at(self->state, CLAMP(first, 0, duration));
  last_index = waytator_video_state_segment_at(self->state, CLAMP(last, 0, duration));
  for (guint i = 0; i <= last_index - first_index; i++) {
    const guint index = self->backwards ? last_index - i : first_index + i;
    const gint64 start = MAX(first, waytator_video_state_get_segment_start(self->state, index));
    const gint64 end = MIN(last, waytator_video_state_get_segment_end(self->state, index));
    g_autoptr(GArray) objects = waytator_video_state_objects_between(self->state, start, end);
    WaytatorVideoPlace place;

    if (objects->len == 0)
      continue;

    place = self->cropping
          ? waytator_video_view_cropping_place(self)
          : waytator_video_view_segment_place(self, waytator_video_state_get_segment(self->state, index));
    place = waytator_video_view_to_pixels(self, &place).place;
    for (guint n = 0; n < objects->len; n++) {
      const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(objects, n);

      if (!waytator_video_object_is_blur(placed->object))
        g_ptr_array_add(self->around, waytator_video_picture_new(placed->id, placed->object, &place));
    }
  }
}

//has the worker draw an object, unless there is a picture of it. TRUE when it has to
static gboolean
waytator_video_view_want(WaytatorVideoView        *self,
                         GQueue                   *wanted,
                         GPtrArray                *kept,
                         guint                     id,
                         WaytatorVideoObject      *object,
                         const WaytatorVideoPlace *place,
                         gboolean                  ahead)
{
  WaytatorVideoPicture *picture = waytator_video_view_find_picture(self, object, place);

  if (picture != NULL) {
    if (!g_ptr_array_find(kept, picture, NULL))
      g_ptr_array_add(kept, g_atomic_rc_box_acquire(picture));
    return FALSE;
  }

  for (GList *link = wanted->head; link != NULL; link = link->next) {
    if (waytator_video_picture_is_of(link->data, object, place))
      return FALSE;
  }
  picture = waytator_video_picture_new(id, object, place);
  picture->serial = ++self->serial;
  picture->ahead = ahead;
  g_queue_push_tail(wanted, picture);
  return TRUE;
}

//keeps the pictures of what shows now and soon, lets the others go and has the missing ones drawn. costs next to
//nothing when nothing changed, so it is done with every frame
static void
waytator_video_view_update_pictures(WaytatorVideoView        *self,
                                    const WaytatorVideoPlace *place)
{
  g_autoptr(GPtrArray) kept = NULL;
  GQueue wanted = G_QUEUE_INIT;
  gsize ahead_size = 0;
  guint n_ahead = 0;

  if (waytator_video_state_get_objects(self->state)->len == 0
      && self->draft == NULL
      && self->pictures->len == 0
      && !self->drawing)
    return;

  kept = g_ptr_array_new_with_free_func(waytator_video_picture_unref);
  for (guint i = 0; i < self->showing->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(self->showing, i);
    WaytatorVideoObject *shown = waytator_video_view_get_shown_object(self, placed);

    if (!waytator_video_object_is_blur(shown)
        && (shown == placed->object || waytator_video_view_find_moved(self, placed, place) == NULL))
      waytator_video_view_want(self, &wanted, kept, placed->id, shown, place, FALSE);
  }
  if (self->draft != NULL && self->draft->parts == NULL && !waytator_video_object_is_blur(self->draft->object))
    waytator_video_view_want(self, &wanted, kept, 0, self->draft->object, place, FALSE);

  //what shows now is among these as the edit has it, and so kept while it is dragged: a move is shown with it, and it is
  //back at once when the drag is called off
  waytator_video_view_look_around(self, place);
  for (guint i = 0; i < self->around->len; i++) {
    const WaytatorVideoPicture *soon = g_ptr_array_index(self->around, i);
    const WaytatorVideoPicture *picture = waytator_video_view_find_picture(self, soon->object, &soon->place);

    if (picture != NULL)
      ahead_size += waytator_video_picture_get_size(picture);
    else if (n_ahead == WAYTATOR_VIDEO_VIEW_AHEAD_AT_ONCE || ahead_size > WAYTATOR_VIDEO_VIEW_AHEAD_BUDGET)
      continue;
    n_ahead += waytator_video_view_want(self, &wanted, kept, soon->id, soon->object, &soon->place, TRUE);
  }

  g_ptr_array_unref(self->pictures);
  self->pictures = g_steal_pointer(&kept);

  if (g_queue_is_empty(&wanted) && !self->drawing)
    return;

  if (self->worker == NULL)
    self->worker = waytator_video_worker_new(self);
  self->drawing = !g_queue_is_empty(&wanted);
  g_mutex_lock(&self->worker->mutex);
  g_queue_clear_full(&self->worker->wanted, waytator_video_picture_unref);
  self->worker->wanted = wanted;
  g_cond_signal(&self->worker->cond);
  g_mutex_unlock(&self->worker->mutex);
}

//makes a picture stand in for its object from now on
static void
waytator_video_view_show_picture(WaytatorVideoView    *self,
                                 guint                 id,
                                 WaytatorVideoPicture *picture)
{
  if (g_hash_table_lookup(self->shown, GUINT_TO_POINTER(id)) != picture)
    g_hash_table_insert(self->shown, GUINT_TO_POINTER(id), g_atomic_rc_box_acquire(picture));
}

//takes what the worker has drawn. a picture that something later was asked for in place of still shows how far a drag
//has got, or one that goes on faster than it can be drawn would seem to stand still
static gboolean
waytator_video_view_take_drawn(gpointer user_data)
{
  WaytatorVideoView *self = WAYTATOR_VIDEO_VIEW(user_data);
  g_autoptr(GPtrArray) drawn = NULL;
  gboolean on_screen = FALSE;

  g_mutex_lock(&self->worker->mutex);
  drawn = g_steal_pointer(&self->worker->drawn);
  self->worker->drawn = g_ptr_array_new_with_free_func(waytator_video_picture_unref);
  self->worker->drawn_id = 0;
  g_mutex_unlock(&self->worker->mutex);

  for (guint i = 0; i < drawn->len; i++) {
    WaytatorVideoPicture *picture = g_ptr_array_index(drawn, i);
    const WaytatorVideoPicture *shown;

    //asked for again while it was being drawn
    if (waytator_video_view_find_picture(self, picture->object, &picture->place) != NULL)
      continue;

    if (picture->layer != NULL)
      picture->texture = waytator_video_layer_get_texture(picture->layer);
    g_ptr_array_add(self->pictures, g_atomic_rc_box_acquire(picture));
    if (picture->ahead)
      continue;

    on_screen = TRUE;
    if (picture->id != 0
        ? waytator_video_objects_find(self->showing, picture->id) == NULL
        : self->draft == NULL || self->draft->parts != NULL)
      continue;
    //what the edit has can come after a step of a drag that was asked for later
    shown = g_hash_table_lookup(self->shown, GUINT_TO_POINTER(picture->id));
    if (shown == NULL || (gint) (picture->serial - shown->serial) > 0)
      waytator_video_view_show_picture(self, picture->id, picture);
  }

  if (on_screen)
    gtk_widget_queue_draw(GTK_WIDGET(self));
  waytator_video_view_update(self);
  return G_SOURCE_REMOVE;
}

//appends a texture where matrix takes its pixels, on a snapshot in pixels of the screen
static void
waytator_video_view_append_pixels(GtkSnapshot          *snapshot,
                                  GdkTexture           *texture,
                                  const cairo_matrix_t *matrix)
{
  const graphene_rect_t bounds = GRAPHENE_RECT_INIT(0, 0, gdk_texture_get_width(texture), gdk_texture_get_height(texture));
  const gboolean only_moved = fabs(matrix->xx - 1.0) < 1e-6
                           && fabs(matrix->yy - 1.0) < 1e-6
                           && fabs(matrix->xy) < 1e-6
                           && fabs(matrix->yx) < 1e-6;

  gtk_snapshot_save(snapshot);
  if (only_moved) {
    //on whole pixels, or it would go soft while it is dragged
    gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(round(matrix->x0), round(matrix->y0)));
  } else {
    const double across = hypot(matrix->xx, matrix->yx);
    const double down = (matrix->xx * matrix->yy - matrix->xy * matrix->yx) / MAX(across, 1e-9);

    //taken apart into steps that gsk knows, a plain matrix counts as one in three dimensions, which cairo can't draw. it
    //has no slant to lose, only turns, mirrors and scales
    gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(matrix->x0, matrix->y0));
    gtk_snapshot_rotate(snapshot, atan2(matrix->yx, matrix->xx) * 180.0 / G_PI);
    gtk_snapshot_scale(snapshot, across, down);
  }
  gtk_snapshot_append_texture(snapshot, texture, &bounds);
  gtk_snapshot_restore(snapshot);
}

static void
waytator_video_view_append_picture(GtkSnapshot                *snapshot,
                                   const WaytatorVideoPicture *picture,
                                   const WaytatorVideoObject  *object,
                                   const WaytatorVideoPlace   *place)
{
  cairo_matrix_t matrix;

  if (picture->layer == NULL)
    return;

  matrix = waytator_video_layer_get_matrix(picture->layer,
                                           waytator_video_object_get_stroke(picture->object),
                                           waytator_video_object_get_stroke(object),
                                           place);
  waytator_video_view_append_pixels(snapshot, picture->texture, &matrix);
}

//----- a stroke that is being drawn

static void
waytator_video_part_clear(gpointer data)
{
  WaytatorVideoPart *part = data;

  g_clear_pointer(&part->layer, waytator_video_layer_unref);
  g_clear_object(&part->texture);
}

static void
waytator_video_draft_free(gpointer data)
{
  WaytatorVideoDraft *draft = data;

  g_clear_pointer(&draft->object, waytator_video_object_unref);
  g_clear_pointer(&draft->parts, g_array_unref);
  g_free(draft);
}

//draws the parts of a line that there are points for since the last time. each starts on the point the one before it
//ends on, so they join up, and all but the last stay as they are
static void
waytator_video_draft_update_parts(WaytatorVideoDraft       *draft,
                                  const WaytatorVideoPlace *place)
{
  const WaytatorStroke *stroke = waytator_video_object_get_stroke(draft->object);
  const guint n_points = stroke->points->len;

  if (!waytator_video_place_equal(&draft->place, place)) {
    draft->place = *place;
    draft->n_done = 0;
  }
  g_array_set_size(draft->parts, draft->n_done);

  for (guint first = draft->n_done * WAYTATOR_VIDEO_VIEW_PART_POINTS; first < n_points;) {
    const guint n = MIN(WAYTATOR_VIDEO_VIEW_PART_POINTS + 1, n_points - first);
    WaytatorVideoPart part = { waytator_video_layer_new_part(stroke, first, n, place), NULL };

    if (part.layer != NULL)
      part.texture = waytator_video_layer_get_texture(part.layer);
    g_array_append_val(draft->parts, part);

    //the last point can still move, so a part isn't done before there is one after it
    if (first + n == n_points)
      break;
    draft->n_done = draft->parts->len;
    first += WAYTATOR_VIDEO_VIEW_PART_POINTS;
  }
}

static void
waytator_video_draft_snapshot(const WaytatorVideoDraft *draft,
                              GtkSnapshot              *snapshot,
                              const WaytatorVideoPlace *place)
{
  const WaytatorStroke *stroke = waytator_video_object_get_stroke(draft->object);
  const double opacity = waytator_stroke_get_opacity(stroke);

  if (opacity < 1.0)
    gtk_snapshot_push_opacity(snapshot, opacity);
  for (guint i = 0; i < draft->parts->len; i++) {
    const WaytatorVideoPart *part = &g_array_index(draft->parts, WaytatorVideoPart, i);
    cairo_matrix_t matrix;

    if (part->layer == NULL)
      continue;
    matrix = waytator_video_layer_get_matrix(part->layer, stroke, stroke, place);
    waytator_video_view_append_pixels(snapshot, part->texture, &matrix);
  }
  if (opacity < 1.0)
    gtk_snapshot_pop(snapshot);
}

//the one that became the object of that id and still stands in for it
static WaytatorVideoDraft *
waytator_video_view_find_finished(WaytatorVideoView *self,
                                  guint              id)
{
  for (guint i = 0; i < self->finished->len; i++) {
    WaytatorVideoDraft *draft = g_ptr_array_index(self->finished, i);

    if (draft->id == id)
      return draft;
  }
  return NULL;
}

//----- drawing

static void
waytator_video_view_snapshot_blurs(WaytatorVideoView *self,
                                   GtkSnapshot       *snapshot,
                                   GdkTexture        *texture)
{
  GtkNative *native = gtk_widget_get_native(GTK_WIDGET(self));
  GskRenderer *renderer = native != NULL ? gtk_native_get_renderer(native) : NULL;
  g_autoptr(GArray) blurs = waytator_video_objects_new();

  if (renderer == NULL)
    return;

  if (self->draft != NULL && waytator_video_object_is_blur(self->draft->object))
    waytator_video_objects_add(blurs, 0, 0, 0, self->draft->object);
  for (guint i = 0; i < self->showing->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(self->showing, i);
    WaytatorVideoObject *object = waytator_video_view_get_shown_object(self, placed);

    if (waytator_video_object_is_blur(object))
      waytator_video_objects_add(blurs, placed->id, placed->start, placed->end, object);
  }

  waytator_video_blur_snapshot(snapshot,
                               renderer,
                               &self->blurs,
                               texture,
                               waytator_video_state_get_source_width(self->state),
                               waytator_video_state_get_source_height(self->state),
                               self->orientation,
                               blurs);
}

static void
waytator_video_view_snapshot_object(WaytatorVideoView               *self,
                                    GtkSnapshot                     *snapshot,
                                    const WaytatorVideoPlacedObject *placed,
                                    const WaytatorVideoPlace        *place)
{
  WaytatorVideoObject *object = waytator_video_view_get_shown_object(self, placed);
  WaytatorVideoPicture *picture = waytator_video_view_find_picture(self, object, place);

  if (picture == NULL && object != placed->object)
    picture = waytator_video_view_find_moved(self, placed, place);
  if (picture != NULL) {
    WaytatorVideoDraft *draft = waytator_video_view_find_finished(self, placed->id);

    if (draft != NULL)
      g_ptr_array_remove(self->finished, draft);
    waytator_video_view_show_picture(self, placed->id, picture);
  } else {
    const WaytatorVideoDraft *draft = waytator_video_view_find_finished(self, placed->id);

    if (draft != NULL) {
      waytator_video_draft_snapshot(draft, snapshot, place);
      return;
    }
    picture = g_hash_table_lookup(self->shown, GUINT_TO_POINTER(placed->id));
  }

  if (picture != NULL)
    waytator_video_view_append_picture(snapshot, picture, object, place);
}

//everything drawn over the picture, clipped to it by the caller
static void
waytator_video_view_snapshot_objects(WaytatorVideoView         *self,
                                     GtkSnapshot               *snapshot,
                                     const WaytatorVideoPixels *pixels)
{
  gtk_snapshot_save(snapshot);
  gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(-pixels->origin_x, -pixels->origin_y));
  gtk_snapshot_scale(snapshot, 1.0 / pixels->scale, 1.0 / pixels->scale);

  for (guint i = 0; i < self->showing->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(self->showing, i);

    if (!waytator_video_object_is_blur(placed->object))
      waytator_video_view_snapshot_object(self, snapshot, placed, &pixels->place);
  }

  if (self->draft != NULL && self->draft->parts != NULL) {
    waytator_video_draft_update_parts(self->draft, &pixels->place);
    waytator_video_draft_snapshot(self->draft, snapshot, &pixels->place);
  } else if (self->draft != NULL && !waytator_video_object_is_blur(self->draft->object)) {
    const WaytatorVideoPicture *picture = waytator_video_view_find_picture(self, self->draft->object, &pixels->place);

    if (picture == NULL)
      picture = g_hash_table_lookup(self->shown, GUINT_TO_POINTER(0));
    if (picture != NULL)
      waytator_video_view_append_picture(snapshot, picture, self->draft->object, &pixels->place);
  }
  gtk_snapshot_restore(snapshot);
}

//the frame and everything on it. part is what of the source fills the place, before it is turned
static void
waytator_video_view_snapshot_picture(WaytatorVideoView        *self,
                                     GtkSnapshot              *snapshot,
                                     GdkTexture               *texture,
                                     const WaytatorVideoPlace *place,
                                     const WaytatorVideoCrop  *part)
{
  const WaytatorVideoPixels pixels = waytator_video_view_to_pixels(self, place);
  const double scale = place->width / (place->rotation % 2 == 1 ? part->height : part->width);

  waytator_video_view_update_pictures(self, &pixels.place);

  //clipped where it shows rather than inside the turns, so the clip never needs to be turned itself
  gtk_snapshot_push_clip(snapshot, &GRAPHENE_RECT_INIT(place->x, place->y, place->width, place->height));
  gtk_snapshot_save(snapshot);
  gtk_snapshot_translate(snapshot,
                         &GRAPHENE_POINT_INIT(place->x + place->width / 2.0, place->y + place->height / 2.0));
  gtk_snapshot_scale(snapshot,
                     scale * (place->flip_horizontal ? -1.0f : 1.0f),
                     scale * (place->flip_vertical ? -1.0f : 1.0f));
  gtk_snapshot_rotate(snapshot, 90.0f * place->rotation);
  gtk_snapshot_translate(snapshot,
                         &GRAPHENE_POINT_INIT(-part->width / 2.0 - part->x, -part->height / 2.0 - part->y));
  waytator_video_view_append_upright(self, snapshot, texture);
  waytator_video_view_snapshot_blurs(self, snapshot, texture);
  gtk_snapshot_restore(snapshot);

  waytator_video_view_snapshot_objects(self, snapshot, &pixels);
  gtk_snapshot_pop(snapshot);
}

//whether these are the strokes the marks were drawn for
static gboolean
waytator_video_view_marks_are_of(WaytatorVideoView        *self,
                                 GPtrArray                *objects,
                                 const WaytatorVideoPlace *place)
{
  if (self->marked == NULL
      || self->marked->len != objects->len
      || !waytator_video_place_equal(&self->marks_place, place))
    return FALSE;

  for (guint i = 0; i < objects->len; i++) {
    if (g_ptr_array_index(self->marked, i) != g_ptr_array_index(objects, i))
      return FALSE;
  }
  return TRUE;
}

static void
waytator_video_view_forget_marks(WaytatorVideoView *self)
{
  g_clear_pointer(&self->marked, g_ptr_array_unref);
  g_clear_object(&self->marks);
}

//the box and the handles of the selection. kept as a texture as long as it is the same, since gsk would draw cairo's
//part of a snapshot afresh for every frame that plays under it
static void
waytator_video_view_snapshot_selection(WaytatorVideoView        *self,
                                       GtkSnapshot              *snapshot,
                                       const WaytatorVideoPlace *place)
{
  const WaytatorVideoPixels pixels = waytator_video_view_to_pixels(self, place);
  g_autoptr(GPtrArray) objects = g_ptr_array_new_with_free_func((GDestroyNotify) waytator_video_object_unref);

  for (guint i = 0; i < self->showing->len; i++) {
    const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(self->showing, i);

    for (guint n = 0; n < self->selected->len; n++) {
      if (g_array_index(self->selected, guint, n) == placed->id)
        g_ptr_array_add(objects, waytator_video_object_ref(waytator_video_view_get_shown_object(self, placed)));
    }
  }

  if (!waytator_video_view_marks_are_of(self, objects, &pixels.place)) {
    g_autoptr(GPtrArray) strokes = g_ptr_array_new();
    WaytatorSelectArea area;
    gboolean has_area;

    for (guint i = 0; i < objects->len; i++)
      g_ptr_array_add(strokes, (gpointer) waytator_video_object_get_stroke(g_ptr_array_index(objects, i)));

    waytator_video_view_forget_marks(self);
    has_area = strokes->len == 1
             ? waytator_annotate_get_selection_area(g_ptr_array_index(strokes, 0), &place->to_target, &area)
             : strokes->len > 1
             && waytator_annotate_get_group_area((const WaytatorStroke *const *) strokes->pdata, strokes->len,
                                                 &place->to_target, &area);
    if (has_area) {
      const WaytatorSelectArea box = area;
      double left;
      double top;
      int width;
      int height;

      //no more than the view, on whole pixels of the screen
      area.left = MAX(area.left - WAYTATOR_VIDEO_VIEW_SELECTION_MARGIN, 0.0);
      area.top = MAX(area.top - WAYTATOR_VIDEO_VIEW_SELECTION_MARGIN, 0.0);
      area.right = MIN(area.right + WAYTATOR_VIDEO_VIEW_SELECTION_MARGIN, gtk_widget_get_width(GTK_WIDGET(self)));
      area.bottom = MIN(area.bottom + WAYTATOR_VIDEO_VIEW_SELECTION_MARGIN, gtk_widget_get_height(GTK_WIDGET(self)));
      left = floor((area.left + pixels.origin_x) * pixels.scale);
      top = floor((area.top + pixels.origin_y) * pixels.scale);
      width = (int) ceil((area.right + pixels.origin_x) * pixels.scale - left);
      height = (int) ceil((area.bottom + pixels.origin_y) * pixels.scale - top);

      if (width > 0 && height > 0) {
        cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
        cairo_t *cr = cairo_create(surface);
        const int stride = cairo_image_surface_get_stride(surface);
        g_autoptr(GBytes) bytes = NULL;

        cairo_translate(cr, -left, -top);
        cairo_scale(cr, pixels.scale, pixels.scale);
        cairo_translate(cr, pixels.origin_x, pixels.origin_y);
        if (strokes->len == 1)
          waytator_annotate_draw_selection(cr, g_ptr_array_index(strokes, 0), &place->to_target);
        else
          waytator_annotate_draw_group(cr, &box);
        cairo_destroy(cr);
        cairo_surface_flush(surface);

        bytes = g_bytes_new_with_free_func(cairo_image_surface_get_data(surface),
                                           (gsize) stride * height,
                                           (GDestroyNotify) cairo_surface_destroy,
                                           surface);
        self->marks = gdk_memory_texture_new(width, height, GDK_MEMORY_DEFAULT, bytes, stride);
        graphene_rect_init(&self->marks_area, left, top, width, height);
      }
    }
    self->marked = g_steal_pointer(&objects);
    self->marks_place = pixels.place;
  }

  if (self->marks == NULL)
    return;

  gtk_snapshot_save(snapshot);
  gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(-pixels.origin_x, -pixels.origin_y));
  gtk_snapshot_scale(snapshot, 1.0 / pixels.scale, 1.0 / pixels.scale);
  gtk_snapshot_append_texture(snapshot, self->marks, &self->marks_area);
  gtk_snapshot_restore(snapshot);
}

//light with a dark edge, so they show on any picture
static void
waytator_video_view_snapshot_guides(WaytatorVideoView        *self,
                                    GtkSnapshot              *snapshot,
                                    const WaytatorVideoPlace *place)
{
  const GdkRGBA light = { 1, 1, 1, 0.95f };
  const GdkRGBA dark = { 0, 0, 0, 0.45f };
  const double x = floor(place->x + place->width / 2.0);
  const double y = floor(place->y + place->height / 2.0);

  if (self->guide_down) {
    gtk_snapshot_append_color(snapshot, &dark, &GRAPHENE_RECT_INIT(x - 1, place->y, 3, place->height));
    gtk_snapshot_append_color(snapshot, &light, &GRAPHENE_RECT_INIT(x, place->y, 1, place->height));
  }
  if (self->guide_across) {
    gtk_snapshot_append_color(snapshot, &dark, &GRAPHENE_RECT_INIT(place->x, y - 1, place->width, 3));
    gtk_snapshot_append_color(snapshot, &light, &GRAPHENE_RECT_INIT(place->x, y, place->width, 1));
  }
}

static void
waytator_video_view_snapshot_nib(WaytatorVideoView        *self,
                                 GtkSnapshot              *snapshot,
                                 const WaytatorVideoPlace *place)
{
  if (self->nib.size.width <= 0)
    return;

  gtk_snapshot_push_clip(snapshot, &GRAPHENE_RECT_INIT(place->x, place->y, place->width, place->height));
  if (self->nib_round) {
    GskRoundedRect round;

    gsk_rounded_rect_init_from_rect(&round, &self->nib, self->nib.size.width / 2);
    gtk_snapshot_push_rounded_clip(snapshot, &round);
  }
  gtk_snapshot_append_color(snapshot, &self->nib_color, &self->nib);
  if (self->nib_round)
    gtk_snapshot_pop(snapshot);
  gtk_snapshot_pop(snapshot);
}

//the crop over the whole picture
static void
waytator_video_view_snapshot_cropping(WaytatorVideoView *self,
                                      GtkSnapshot       *snapshot)
{
  const WaytatorVideoBox box = waytator_video_view_crop_box(self);
  const GdkRGBA shade = { 0, 0, 0, 0.55f };
  const GdkRGBA line = { 1, 1, 1, 0.9f };
  const GdkRGBA thirds = { 1, 1, 1, 0.3f };
  double origin_x;
  double origin_y;
  double scale;
  double turned_width;
  double turned_height;
  graphene_rect_t picture;
  graphene_rect_t kept;

  waytator_video_view_crop_layout(self, &origin_x, &origin_y, &scale);
  waytator_video_view_get_turned_size(self, &turned_width, &turned_height);
  picture = GRAPHENE_RECT_INIT(origin_x, origin_y, turned_width * scale, turned_height * scale);
  kept = GRAPHENE_RECT_INIT(origin_x + box.left * scale,
                            origin_y + box.top * scale,
                            (box.right - box.left) * scale,
                            (box.bottom - box.top) * scale);

  //what is cut away is shaded, all four sides of the crop
  gtk_snapshot_append_color(snapshot, &shade,
                            &GRAPHENE_RECT_INIT(picture.origin.x, picture.origin.y,
                                                picture.size.width, kept.origin.y - picture.origin.y));
  gtk_snapshot_append_color(snapshot, &shade,
                            &GRAPHENE_RECT_INIT(picture.origin.x, kept.origin.y + kept.size.height,
                                                picture.size.width,
                                                picture.origin.y + picture.size.height
                                                - kept.origin.y - kept.size.height));
  gtk_snapshot_append_color(snapshot, &shade,
                            &GRAPHENE_RECT_INIT(picture.origin.x, kept.origin.y,
                                                kept.origin.x - picture.origin.x, kept.size.height));
  gtk_snapshot_append_color(snapshot, &shade,
                            &GRAPHENE_RECT_INIT(kept.origin.x + kept.size.width, kept.origin.y,
                                                picture.origin.x + picture.size.width
                                                - kept.origin.x - kept.size.width,
                                                kept.size.height));

  for (int i = 1; i < 3; i++) {
    gtk_snapshot_append_color(snapshot, &thirds,
                              &GRAPHENE_RECT_INIT(kept.origin.x + kept.size.width * i / 3.0, kept.origin.y,
                                                  1, kept.size.height));
    gtk_snapshot_append_color(snapshot, &thirds,
                              &GRAPHENE_RECT_INIT(kept.origin.x, kept.origin.y + kept.size.height * i / 3.0,
                                                  kept.size.width, 1));
  }

  {
    const GskRoundedRect border = GSK_ROUNDED_RECT_INIT(kept.origin.x, kept.origin.y,
                                                        kept.size.width, kept.size.height);
    const float widths[4] = { 1.5f, 1.5f, 1.5f, 1.5f };
    const GdkRGBA colors[4] = { line, line, line, line };

    gtk_snapshot_append_border(snapshot, &border, widths, colors);
  }

  //the corners take a handle each, the edges one in their middle
  for (int row = 0; row < 3; row++) {
    for (int column = 0; column < 3; column++) {
      const double x = kept.origin.x + kept.size.width * column / 2.0;
      const double y = kept.origin.y + kept.size.height * row / 2.0;
      const double size = WAYTATOR_VIDEO_VIEW_HANDLE_SIZE;
      GskRoundedRect handle;

      if (row == 1 && column == 1)
        continue;

      gsk_rounded_rect_init_from_rect(&handle,
                                      &GRAPHENE_RECT_INIT(x - size / 2.0, y - size / 2.0, size, size),
                                      size / 2.0);
      gtk_snapshot_push_rounded_clip(snapshot, &handle);
      gtk_snapshot_append_color(snapshot, &line, &handle.bounds);
      gtk_snapshot_pop(snapshot);
    }
  }
}

static void
waytator_video_view_snapshot(GtkWidget   *widget,
                             GtkSnapshot *snapshot)
{
  WaytatorVideoView *self = WAYTATOR_VIDEO_VIEW(widget);
  WaytatorVideoPlace place;
  WaytatorVideoCrop part;

  if (self->state == NULL)
    return;

  place = waytator_video_view_shown_place(self);
  if (self->cropping)
    part = (WaytatorVideoCrop) { 0, 0, place.source_width, place.source_height };
  else
    part = waytator_video_state_get_crop(self->state);
  if (self->texture != NULL && place.width > 0 && place.height > 0)
    waytator_video_view_snapshot_picture(self, snapshot, self->texture, &place, &part);

  if (self->cropping) {
    waytator_video_view_snapshot_cropping(self, snapshot);
  } else if (place.width > 0 && place.height > 0) {
    waytator_video_view_snapshot_guides(self, snapshot, &place);
    if (self->annotating && self->selected->len > 0)
      waytator_video_view_snapshot_selection(self, snapshot, &place);
    if (self->annotating)
      waytator_video_view_snapshot_nib(self, snapshot, &place);
  }
}

static WaytatorVideoGrab
waytator_video_view_hit(WaytatorVideoView *self,
                        double             x,
                        double             y)
{
  const WaytatorVideoBox box = waytator_video_view_crop_box(self);
  const double reach = WAYTATOR_VIDEO_VIEW_HANDLE_REACH;
  WaytatorVideoGrab grab = WAYTATOR_VIDEO_GRAB_NONE;
  double origin_x;
  double origin_y;
  double scale;
  double left;
  double top;
  double right;
  double bottom;
  gboolean within_x;
  gboolean within_y;

  waytator_video_view_crop_layout(self, &origin_x, &origin_y, &scale);
  left = origin_x + box.left * scale;
  right = origin_x + box.right * scale;
  top = origin_y + box.top * scale;
  bottom = origin_y + box.bottom * scale;
  within_x = x > left - reach && x < right + reach;
  within_y = y > top - reach && y < bottom + reach;

  if (within_y && fabs(x - left) < reach)
    grab |= WAYTATOR_VIDEO_GRAB_LEFT;
  else if (within_y && fabs(x - right) < reach)
    grab |= WAYTATOR_VIDEO_GRAB_RIGHT;
  if (within_x && fabs(y - top) < reach)
    grab |= WAYTATOR_VIDEO_GRAB_TOP;
  else if (within_x && fabs(y - bottom) < reach)
    grab |= WAYTATOR_VIDEO_GRAB_BOTTOM;

  if (grab != WAYTATOR_VIDEO_GRAB_NONE)
    return grab;
  if (x > left && x < right && y > top && y < bottom)
    return WAYTATOR_VIDEO_GRAB_MOVE;
  return WAYTATOR_VIDEO_GRAB_NEW;
}

static const char *
waytator_video_view_grab_cursor(WaytatorVideoGrab grab)
{
  switch ((int) grab) {
  case WAYTATOR_VIDEO_GRAB_LEFT | WAYTATOR_VIDEO_GRAB_TOP:
  case WAYTATOR_VIDEO_GRAB_RIGHT | WAYTATOR_VIDEO_GRAB_BOTTOM:
    return "nwse-resize";
  case WAYTATOR_VIDEO_GRAB_RIGHT | WAYTATOR_VIDEO_GRAB_TOP:
  case WAYTATOR_VIDEO_GRAB_LEFT | WAYTATOR_VIDEO_GRAB_BOTTOM:
    return "nesw-resize";
  case WAYTATOR_VIDEO_GRAB_LEFT:
  case WAYTATOR_VIDEO_GRAB_RIGHT:
    return "ew-resize";
  case WAYTATOR_VIDEO_GRAB_TOP:
  case WAYTATOR_VIDEO_GRAB_BOTTOM:
    return "ns-resize";
  case WAYTATOR_VIDEO_GRAB_MOVE:
    return "move";
  default:
    return "crosshair";
  }
}

static void
waytator_video_view_motion(GtkEventControllerMotion *controller,
                           double                    x,
                           double                    y,
                           gpointer                  user_data)
{
  WaytatorVideoView *self = WAYTATOR_VIDEO_VIEW(user_data);

  (void) controller;

  if (!self->cropping || self->state == NULL || self->grab != WAYTATOR_VIDEO_GRAB_NONE)
    return;

  gtk_widget_set_cursor_from_name(GTK_WIDGET(self),
                                  waytator_video_view_grab_cursor(waytator_video_view_hit(self, x, y)));
}

//the turned picture's point under the widget's point, kept on the picture
static void
waytator_video_view_turned_point(WaytatorVideoView *self,
                                 double             x,
                                 double             y,
                                 double            *turned_x,
                                 double            *turned_y)
{
  double origin_x;
  double origin_y;
  double scale;
  double width;
  double height;

  waytator_video_view_crop_layout(self, &origin_x, &origin_y, &scale);
  waytator_video_view_get_turned_size(self, &width, &height);
  *turned_x = CLAMP((x - origin_x) / scale, 0.0, width);
  *turned_y = CLAMP((y - origin_y) / scale, 0.0, height);
}

static void
waytator_video_view_crop_begin(GtkGestureDrag *gesture,
                               double          x,
                               double          y,
                               gpointer        user_data)
{
  WaytatorVideoView *self = WAYTATOR_VIDEO_VIEW(user_data);

  if (!self->cropping || self->edit == NULL) {
    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_DENIED);
    return;
  }

  gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
  self->grab = waytator_video_view_hit(self, x, y);
  self->press_x = x;
  self->press_y = y;
  self->grab_box = waytator_video_view_crop_box(self);
  waytator_video_view_turned_point(self, x, y, &self->grab_x, &self->grab_y);
  waytator_video_edit_begin_group(self->edit);
}

static void
waytator_video_view_crop_update(GtkGestureDrag *gesture,
                                double          offset_x,
                                double          offset_y,
                                gpointer        user_data)
{
  WaytatorVideoView *self = WAYTATOR_VIDEO_VIEW(user_data);
  WaytatorVideoBox box = self->grab_box;
  WaytatorVideoCrop crop;
  double x;
  double y;
  double width;
  double height;
  double x1;
  double y1;
  double x2;
  double y2;

  (void) gesture;

  if (self->grab == WAYTATOR_VIDEO_GRAB_NONE)
    return;

  waytator_video_view_turned_point(self, self->press_x + offset_x, self->press_y + offset_y, &x, &y);
  waytator_video_view_get_turned_size(self, &width, &height);

  if (self->grab == WAYTATOR_VIDEO_GRAB_NEW) {
    box.left = MIN(self->grab_x, x);
    box.right = MAX(self->grab_x, x);
    box.top = MIN(self->grab_y, y);
    box.bottom = MAX(self->grab_y, y);
  } else if (self->grab == WAYTATOR_VIDEO_GRAB_MOVE) {
    const double dx = CLAMP(x - self->grab_x, -box.left, width - box.right);
    const double dy = CLAMP(y - self->grab_y, -box.top, height - box.bottom);

    box.left += dx;
    box.right += dx;
    box.top += dy;
    box.bottom += dy;
  } else {
    const double min = WAYTATOR_VIDEO_VIEW_MIN_CROP;

    if ((self->grab & WAYTATOR_VIDEO_GRAB_LEFT) != 0)
      box.left = MIN(x, box.right - min);
    if ((self->grab & WAYTATOR_VIDEO_GRAB_RIGHT) != 0)
      box.right = MAX(x, box.left + min);
    if ((self->grab & WAYTATOR_VIDEO_GRAB_TOP) != 0)
      box.top = MIN(y, box.bottom - min);
    if ((self->grab & WAYTATOR_VIDEO_GRAB_BOTTOM) != 0)
      box.bottom = MAX(y, box.top + min);
  }

  //a tap on the picture makes no crop at all
  if (box.right - box.left < WAYTATOR_VIDEO_VIEW_MIN_CROP || box.bottom - box.top < WAYTATOR_VIDEO_VIEW_MIN_CROP)
    return;

  waytator_video_view_unturn_point(self, box.left, box.top, &x1, &y1);
  waytator_video_view_unturn_point(self, box.right, box.bottom, &x2, &y2);
  crop.x = (int) round(MIN(x1, x2));
  crop.y = (int) round(MIN(y1, y2));
  crop.width = (int) round(fabs(x2 - x1));
  crop.height = (int) round(fabs(y2 - y1));
  waytator_video_edit_set_crop(self->edit, &crop);
}

//lets go of the crop, for whatever way the drag ends. the gesture can go on after this and finds nothing held
static void
waytator_video_view_release_crop(WaytatorVideoView *self)
{
  if (self->grab == WAYTATOR_VIDEO_GRAB_NONE)
    return;

  self->grab = WAYTATOR_VIDEO_GRAB_NONE;
  waytator_video_edit_end_group(self->edit);
}

static void
waytator_video_view_crop_end(GtkGestureDrag *gesture,
                             double          offset_x,
                             double          offset_y,
                             gpointer        user_data)
{
  (void) gesture;
  (void) offset_x;
  (void) offset_y;

  waytator_video_view_release_crop(WAYTATOR_VIDEO_VIEW(user_data));
}

//----- what changes the view

//works out what is missing right away and not with the next frame, so the worker has until then to draw it
static void
waytator_video_view_update(WaytatorVideoView *self)
{
  WaytatorVideoPlace place;

  if (self->state == NULL || self->texture == NULL || !gtk_widget_get_realized(GTK_WIDGET(self)))
    return;

  place = waytator_video_view_shown_place(self);
  if (place.width <= 0 || place.height <= 0)
    return;

  place = waytator_video_view_to_pixels(self, &place).place;
  waytator_video_view_update_pictures(self, &place);
}

static gboolean
waytator_video_view_same_objects(const GArray *first,
                                 const GArray *second)
{
  if (!waytator_video_objects_same(first, second))
    return FALSE;

  for (guint i = 0; i < first->len; i++) {
    if (waytator_video_objects_get(first, i)->id != waytator_video_objects_get(second, i)->id)
      return FALSE;
  }
  return TRUE;
}

static gboolean
waytator_video_view_is_not_showing(gpointer key,
                                   gpointer value,
                                   gpointer user_data)
{
  const WaytatorVideoView *self = user_data;

  (void) value;

  return key != GUINT_TO_POINTER(0)
      && waytator_video_objects_find(self->showing, GPOINTER_TO_UINT(key)) == NULL;
}

//which objects show at the position. TRUE when that is no longer what it was
static gboolean
waytator_video_view_update_showing(WaytatorVideoView *self)
{
  g_autoptr(GArray) showing = NULL;

  if (self->showing->len == 0 && waytator_video_state_get_objects(self->state)->len == 0)
    return FALSE;

  showing = waytator_video_state_objects_at(self->state,
                                            waytator_video_state_snap_time(self->state, self->position));
  if (waytator_video_view_same_objects(self->showing, showing))
    return FALSE;

  g_array_unref(self->showing);
  self->showing = g_steal_pointer(&showing);

  //what doesn't show has nothing standing in for it, or it would come back looking as it did when it last showed
  g_hash_table_foreach_remove(self->shown, waytator_video_view_is_not_showing, self);
  for (guint i = self->finished->len; i > 0; i--) {
    const WaytatorVideoDraft *draft = g_ptr_array_index(self->finished, i - 1);

    if (waytator_video_objects_find(self->showing, draft->id) == NULL)
      g_ptr_array_remove_index(self->finished, i - 1);
  }
  return TRUE;
}

static void
waytator_video_view_edit_changed(WaytatorVideoEdit *edit,
                                 gpointer           user_data)
{
  WaytatorVideoView *self = WAYTATOR_VIDEO_VIEW(user_data);

  g_clear_pointer(&self->state, waytator_video_state_unref);
  self->state = waytator_video_edit_get_state(edit);
  waytator_video_view_forget_around(self);
  waytator_video_view_update_showing(self);
  waytator_video_view_update(self);
  gtk_widget_queue_draw(GTK_WIDGET(self));
  waytator_video_view_check_place(self);
}

//everything made from the objects of one edit
static void
waytator_video_view_forget_objects(WaytatorVideoView *self)
{
  g_clear_pointer(&self->worker, waytator_video_worker_free);
  self->drawing = FALSE;
  g_ptr_array_set_size(self->pictures, 0);
  g_hash_table_remove_all(self->shown);
  waytator_video_view_forget_around(self);
  waytator_video_view_forget_marks(self);
  waytator_video_blur_cache_clear(&self->blurs);

  g_array_set_size(self->showing, 0);
  g_clear_pointer(&self->dragged, g_array_unref);
  self->dragged_moved = FALSE;
  g_clear_pointer(&self->draft, waytator_video_draft_free);
  g_ptr_array_set_size(self->finished, 0);
  g_array_set_size(self->selected, 0);
  self->guide_down = FALSE;
  self->guide_across = FALSE;
  self->nib = GRAPHENE_RECT_INIT(0, 0, 0, 0);
}

void
waytator_video_view_set_edit(WaytatorVideoView *self,
                             WaytatorVideoEdit *edit)
{
  const gboolean was_open = self->edit != NULL;

  g_return_if_fail(WAYTATOR_IS_VIDEO_VIEW(self));

  //the gesture goes on until the pointer lets go, and by then this edit is gone or another one has taken its place
  waytator_video_view_release_crop(self);
  waytator_video_view_forget_objects(self);
  if (self->edit != NULL) {
    g_clear_signal_handler(&self->edit_changed_id, self->edit);
    g_clear_object(&self->edit);
  }
  g_clear_pointer(&self->state, waytator_video_state_unref);

  if (edit != NULL) {
    self->edit = g_object_ref(edit);
    self->position = 0;
    self->state = waytator_video_edit_get_state(edit);
    self->edit_changed_id = g_signal_connect(edit, "changed", G_CALLBACK(waytator_video_view_edit_changed), self);
    waytator_video_view_update_showing(self);
    waytator_video_view_update(self);
  }
  //only then does it ask for another height, and until it is laid out again it hears of no press
  if (was_open != (edit != NULL))
    gtk_widget_queue_resize(GTK_WIDGET(self));
  gtk_widget_queue_draw(GTK_WIDGET(self));
  waytator_video_view_check_place(self);
}

void
waytator_video_view_set_orientation(WaytatorVideoView *self,
                                    int                orientation)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_VIEW(self));

  self->orientation = ((orientation % 4) + 4) % 4;
  gtk_widget_queue_draw(GTK_WIDGET(self));
}

void
waytator_video_view_set_texture(WaytatorVideoView *self,
                                GdkTexture        *texture,
                                guint              segment)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_VIEW(self));

  g_set_object(&self->texture, texture);
  self->segment = segment;
  if (texture == NULL)
    waytator_video_blur_cache_clear(&self->blurs);
  gtk_widget_queue_draw(GTK_WIDGET(self));
  waytator_video_view_check_place(self);
}

void
waytator_video_view_set_position(WaytatorVideoView *self,
                                 gint64             time)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_VIEW(self));

  if (self->position == time)
    return;

  self->backwards = time < self->position;
  self->position = time;
  if (self->state == NULL)
    return;

  //what is coming up is drawn meanwhile, also while a frame that is held keeps the view from being drawn
  if (waytator_video_view_update_showing(self)) {
    gtk_widget_queue_draw(GTK_WIDGET(self));
    waytator_video_view_update(self);
  } else if (self->around == NULL || ABS(time - self->around_position) >= WAYTATOR_VIDEO_VIEW_AHEAD_STEP) {
    waytator_video_view_update(self);
  }
  waytator_video_view_check_place(self);
}

gint64
waytator_video_view_get_position(WaytatorVideoView *self)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_VIEW(self), 0);

  return self->state != NULL ? waytator_video_state_snap_time(self->state, self->position) : 0;
}

void
waytator_video_view_set_cropping(WaytatorVideoView *self,
                                 gboolean           cropping)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_VIEW(self));

  if (self->cropping == cropping)
    return;

  self->cropping = cropping;
  if (!cropping) {
    //a key can end cropping with the button still down
    waytator_video_view_release_crop(self);
    gtk_widget_set_cursor(GTK_WIDGET(self), NULL);
  }
  gtk_widget_queue_draw(GTK_WIDGET(self));
  waytator_video_view_check_place(self);
}

gboolean
waytator_video_view_get_cropping(WaytatorVideoView *self)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_VIEW(self), FALSE);

  return self->cropping;
}

void
waytator_video_view_set_annotating(WaytatorVideoView *self,
                                   gboolean           annotating,
                                   int                reserved)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_VIEW(self));

  reserved = annotating ? MAX(reserved, 0) : 0;
  if (self->annotating == annotating && self->reserved == reserved)
    return;

  self->annotating = annotating;
  if (self->reserved != reserved) {
    self->reserved = reserved;
    gtk_widget_queue_resize(GTK_WIDGET(self));
  }
  gtk_widget_queue_draw(GTK_WIDGET(self));
  waytator_video_view_check_place(self);
}

gboolean
waytator_video_view_get_place(WaytatorVideoView  *self,
                              WaytatorVideoPlace *place)
{
  g_return_val_if_fail(WAYTATOR_IS_VIDEO_VIEW(self), FALSE);

  if (self->state == NULL || self->cropping)
    return FALSE;

  *place = waytator_video_view_output_place(self);
  return place->width > 0 && place->height > 0;
}

void
waytator_video_view_set_dragged(WaytatorVideoView *self,
                                const GArray      *objects,
                                gboolean           moved)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_VIEW(self));

  if (objects == NULL && self->dragged == NULL)
    return;

  g_clear_pointer(&self->dragged, g_array_unref);
  self->dragged = objects != NULL ? waytator_video_objects_copy(objects) : NULL;
  self->dragged_moved = objects != NULL && moved;
  waytator_video_view_update(self);
  gtk_widget_queue_draw(GTK_WIDGET(self));
}

void
waytator_video_view_set_draft(WaytatorVideoView    *self,
                              const WaytatorStroke *stroke)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_VIEW(self));

  if (stroke == NULL) {
    if (self->draft == NULL)
      return;
    g_clear_pointer(&self->draft, waytator_video_draft_free);
    g_hash_table_remove(self->shown, GUINT_TO_POINTER(0));
  } else {
    const gboolean in_parts = stroke->tool == WAYTATOR_TOOL_BRUSH || stroke->tool == WAYTATOR_TOOL_MARKER;

    if (self->draft == NULL) {
      self->draft = g_new0(WaytatorVideoDraft, 1);
      if (in_parts) {
        self->draft->parts = g_array_new(FALSE, FALSE, sizeof(WaytatorVideoPart));
        g_array_set_clear_func(self->draft->parts, waytator_video_part_clear);
      }
    }
    g_clear_pointer(&self->draft->object, waytator_video_object_unref);
    self->draft->object = waytator_video_object_new(waytator_stroke_copy(stroke));
  }

  waytator_video_view_update(self);
  gtk_widget_queue_draw(GTK_WIDGET(self));
}

void
waytator_video_view_finish_draft(WaytatorVideoView *self,
                                 guint              id)
{
  WaytatorVideoDraft *draft;

  g_return_if_fail(WAYTATOR_IS_VIDEO_VIEW(self));

  if (self->draft == NULL)
    return;

  draft = g_steal_pointer(&self->draft);
  if (draft->parts != NULL && waytator_video_objects_find(self->showing, id) != NULL) {
    draft->id = id;
    g_ptr_array_add(self->finished, draft);
  } else {
    WaytatorVideoPicture *picture = g_hash_table_lookup(self->shown, GUINT_TO_POINTER(0));

    if (picture != NULL && waytator_video_objects_find(self->showing, id) != NULL)
      waytator_video_view_show_picture(self, id, picture);
    waytator_video_draft_free(draft);
  }
  g_hash_table_remove(self->shown, GUINT_TO_POINTER(0));
  waytator_video_view_update(self);
  gtk_widget_queue_draw(GTK_WIDGET(self));
}

void
waytator_video_view_set_selected(WaytatorVideoView *self,
                                 const guint       *ids,
                                 guint              n_ids)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_VIEW(self));

  g_array_set_size(self->selected, 0);
  if (n_ids > 0)
    g_array_append_vals(self->selected, ids, n_ids);
  gtk_widget_queue_draw(GTK_WIDGET(self));
}

void
waytator_video_view_set_guides(WaytatorVideoView *self,
                               gboolean           down,
                               gboolean           across)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_VIEW(self));

  if (self->guide_down == down && self->guide_across == across)
    return;

  self->guide_down = down;
  self->guide_across = across;
  gtk_widget_queue_draw(GTK_WIDGET(self));
}

void
waytator_video_view_set_nib(WaytatorVideoView     *self,
                            const graphene_rect_t *area,
                            gboolean               round,
                            const GdkRGBA         *color)
{
  g_return_if_fail(WAYTATOR_IS_VIDEO_VIEW(self));

  if (area == NULL) {
    if (self->nib.size.width <= 0)
      return;
    self->nib = GRAPHENE_RECT_INIT(0, 0, 0, 0);
  } else {
    if (graphene_rect_equal(&self->nib, area) && self->nib_round == round && gdk_rgba_equal(&self->nib_color, color))
      return;
    self->nib = *area;
    self->nib_round = round;
    self->nib_color = *color;
  }
  gtk_widget_queue_draw(GTK_WIDGET(self));
}

//----- the widget

static gboolean
waytator_video_view_laid_out(gpointer user_data)
{
  WaytatorVideoView *self = WAYTATOR_VIDEO_VIEW(user_data);

  self->place_id = 0;
  waytator_video_view_check_place(self);
  return G_SOURCE_REMOVE;
}

static void
waytator_video_view_size_allocate(GtkWidget *widget,
                                  int        width,
                                  int        height,
                                  int        baseline)
{
  WaytatorVideoView *self = WAYTATOR_VIDEO_VIEW(widget);

  GTK_WIDGET_CLASS(waytator_video_view_parent_class)->size_allocate(widget, width, height, baseline);

  //whoever hears of the new place can move other widgets, which a layout doesn't allow until it is over
  if (self->place_id == 0)
    self->place_id = g_idle_add_full(G_PRIORITY_HIGH_IDLE, waytator_video_view_laid_out, self, NULL);
}

static void
waytator_video_view_measure(GtkWidget      *widget,
                            GtkOrientation  orientation,
                            int             for_size,
                            int            *minimum,
                            int            *natural,
                            int            *minimum_baseline,
                            int            *natural_baseline)
{
  const WaytatorVideoView *self = WAYTATOR_VIDEO_VIEW(widget);

  (void) for_size;

  //nothing without a video: every window has a view in it, and one with an image would not get as small as it can
  *minimum = orientation == GTK_ORIENTATION_VERTICAL && self->state != NULL
           ? WAYTATOR_VIDEO_VIEW_MIN_HEIGHT + self->reserved
           : 0;
  //with room to draw on wanted as much as a timeline at its full height, so the two share what a short window has
  *natural = *minimum + (orientation == GTK_ORIENTATION_VERTICAL && self->annotating ? WAYTATOR_VIDEO_VIEW_DRAWING_HEIGHT : 0);
  *minimum_baseline = -1;
  *natural_baseline = -1;
}

static void
waytator_video_view_realize(GtkWidget *widget)
{
  WaytatorVideoView *self = WAYTATOR_VIDEO_VIEW(widget);

  GTK_WIDGET_CLASS(waytator_video_view_parent_class)->realize(widget);

  //a move between screens can change the scale by less than a whole step, which draws no widget afresh by itself
  self->surface = g_object_ref(gtk_native_get_surface(gtk_widget_get_native(widget)));
  g_signal_connect_swapped(self->surface, "notify::scale", G_CALLBACK(gtk_widget_queue_draw), self);
}

static void
waytator_video_view_unrealize(GtkWidget *widget)
{
  WaytatorVideoView *self = WAYTATOR_VIDEO_VIEW(widget);

  g_signal_handlers_disconnect_by_data(self->surface, self);
  g_clear_object(&self->surface);
  //made by a renderer that goes with the window
  waytator_video_blur_cache_clear(&self->blurs);

  GTK_WIDGET_CLASS(waytator_video_view_parent_class)->unrealize(widget);
}

static void
waytator_video_view_dispose(GObject *object)
{
  WaytatorVideoView *self = WAYTATOR_VIDEO_VIEW(object);

  waytator_video_view_set_edit(self, NULL);
  g_clear_handle_id(&self->place_id, g_source_remove);
  g_clear_object(&self->texture);

  G_OBJECT_CLASS(waytator_video_view_parent_class)->dispose(object);
}

static void
waytator_video_view_finalize(GObject *object)
{
  WaytatorVideoView *self = WAYTATOR_VIDEO_VIEW(object);

  g_array_unref(self->showing);
  g_array_unref(self->selected);
  g_ptr_array_unref(self->finished);
  g_ptr_array_unref(self->pictures);
  g_hash_table_unref(self->shown);

  G_OBJECT_CLASS(waytator_video_view_parent_class)->finalize(object);
}

static void
waytator_video_view_class_init(WaytatorVideoViewClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS(klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);

  object_class->dispose = waytator_video_view_dispose;
  object_class->finalize = waytator_video_view_finalize;
  widget_class->measure = waytator_video_view_measure;
  widget_class->size_allocate = waytator_video_view_size_allocate;
  widget_class->snapshot = waytator_video_view_snapshot;
  widget_class->realize = waytator_video_view_realize;
  widget_class->unrealize = waytator_video_view_unrealize;

  waytator_video_view_signals[SIGNAL_PLACE_CHANGED] = g_signal_new("place-changed",
                                                                  G_TYPE_FROM_CLASS(klass),
                                                                  G_SIGNAL_RUN_LAST,
                                                                  0,
                                                                  NULL,
                                                                  NULL,
                                                                  NULL,
                                                                  G_TYPE_NONE,
                                                                  0);
  gtk_widget_class_set_css_name(widget_class, "video-view");
}

static void
waytator_video_view_init(WaytatorVideoView *self)
{
  GtkEventController *motion = gtk_event_controller_motion_new();

  self->showing = waytator_video_objects_new();
  self->selected = g_array_new(FALSE, FALSE, sizeof(guint));
  self->finished = g_ptr_array_new_with_free_func(waytator_video_draft_free);
  self->pictures = g_ptr_array_new_with_free_func(waytator_video_picture_unref);
  self->shown = g_hash_table_new_full(NULL, NULL, NULL, waytator_video_picture_unref);

  gtk_widget_set_hexpand(GTK_WIDGET(self), TRUE);
  gtk_widget_set_vexpand(GTK_WIDGET(self), TRUE);
  gtk_widget_set_overflow(GTK_WIDGET(self), GTK_OVERFLOW_HIDDEN);

  self->crop_gesture = gtk_gesture_drag_new();
  g_signal_connect(self->crop_gesture, "drag-begin", G_CALLBACK(waytator_video_view_crop_begin), self);
  g_signal_connect(self->crop_gesture, "drag-update", G_CALLBACK(waytator_video_view_crop_update), self);
  g_signal_connect(self->crop_gesture, "drag-end", G_CALLBACK(waytator_video_view_crop_end), self);
  gtk_widget_add_controller(GTK_WIDGET(self), GTK_EVENT_CONTROLLER(self->crop_gesture));

  g_signal_connect(motion, "motion", G_CALLBACK(waytator_video_view_motion), self);
  gtk_widget_add_controller(GTK_WIDGET(self), motion);
}

GtkWidget *
waytator_video_view_new(void)
{
  return g_object_new(WAYTATOR_TYPE_VIDEO_VIEW, NULL);
}
