#include "waytator-video-blur.h"

#include <math.h>

static void
waytator_video_blur_cells_clear(WaytatorVideoBlurCells *cells)
{
  g_clear_object(&cells->picture);
  g_clear_object(&cells->texture);
}

void
waytator_video_blur_cache_clear(WaytatorVideoBlurCache *cache)
{
  g_clear_object(&cache->frame);
  for (guint i = 0; i < G_N_ELEMENTS(cache->levels); i++)
    waytator_video_blur_cells_clear(&cache->levels[i]);
}

//the renderers that draw on the gpu, which enlarge a scale node smoothly up to its edges. the others leave see-through
//pixels there. the type they have in common isn't public, and if it ever goes the way that works everywhere is taken
static gboolean
waytator_video_blur_is_gpu(GskRenderer *renderer)
{
  const GType gpu = g_type_from_name("GskGpuRenderer");

  return gpu != G_TYPE_INVALID && G_TYPE_CHECK_INSTANCE_TYPE(renderer, gpu);
}

//gets the picture ready to be shrunk to one pixel for each cell without leaving anything out. on the gpu that takes a
//size to be halved all the way: it shrinks by halves, and where one comes out uneven it passes over whole rows, as with a
//picture 1080 high. cairo averages when it shrinks by 16 at most and picks out single pixels beyond that, so there it is
//a step on the way
static void
waytator_video_blur_cells_prepare(WaytatorVideoBlurCells      *cells,
                                  GskRenderer                 *renderer,
                                  GdkTexture                  *frame,
                                  int                          columns,
                                  int                          rows,
                                  const cairo_rectangle_int_t *area)
{
  const gboolean gpu = waytator_video_blur_is_gpu(renderer);
  const int width = gdk_texture_get_width(frame);
  const int height = gdk_texture_get_height(frame);
  //how much smaller the picture may get in this step. the gpu goes by the two nearest pixels here, which is hardly at all
  const double most = gpu ? 17.0 / 16.0 : 12.0;
  const cairo_rectangle_int_t whole_area = { 0, 0, columns, rows };
  guint halvings = 0;

  if (cells->picture != NULL) {
    cairo_rectangle_int_t both;

    gdk_rectangle_union(&cells->area, area, &both);
    if (gdk_rectangle_equal(&cells->area, &both))
      return;
    waytator_video_blur_cells_clear(cells);
    //the same frame with a box that has moved, so the video stands still and the box may well go on. with all of the picture
    //this was the last time
    area = &whole_area;
  }

  while (width > (columns << halvings) * most || height > (rows << halvings) * most)
    halvings++;

  if (columns << halvings == width && rows << halvings == height) {
    cells->area = whole_area;
    cells->picture = g_object_ref(frame);
  } else {
    const graphene_rect_t whole = GRAPHENE_RECT_INIT(0, 0, columns << halvings, rows << halvings);
    const graphene_rect_t part = GRAPHENE_RECT_INIT(area->x << halvings,
                                                    area->y << halvings,
                                                    area->width << halvings,
                                                    area->height << halvings);
    const GskScalingFilter filter = gpu ? GSK_SCALING_FILTER_LINEAR : GSK_SCALING_FILTER_TRILINEAR;
    g_autoptr(GskRenderNode) node = gsk_texture_scale_node_new(frame, &whole, filter);

    //this waits for the gpu, so it is done once for all blurs of a frame and with no more of the picture than they need:
    //the whole of a 4K one can take half the time there is for a frame
    cells->area = *area;
    cells->picture = gsk_renderer_render_texture(renderer, node, &part);
  }
}

//the picture averaged down to one pixel for each cell of the area
static GdkTexture *
waytator_video_blur_cells_get_texture(WaytatorVideoBlurCells *cells,
                                      GskRenderer            *renderer)
{
  if (cells->texture == NULL) {
    const graphene_rect_t bounds = GRAPHENE_RECT_INIT(0, 0, cells->area.width, cells->area.height);
    g_autoptr(GskRenderNode) node = gsk_texture_scale_node_new(cells->picture, &bounds, GSK_SCALING_FILTER_TRILINEAR);

    cells->texture = gsk_renderer_render_texture(renderer, node, &bounds);
  }

  return cells->texture;
}

//the box of a blur inside the picture, on the frame as it was decoded. FALSE when none of the picture is in it
static gboolean
waytator_video_blur_get_box(const WaytatorStroke *stroke,
                            int                   width,
                            int                   height,
                            int                   orientation,
                            graphene_rect_t      *box)
{
  const WaytatorPoint *first;
  const WaytatorPoint *last;
  double left;
  double top;
  double right;
  double bottom;

  if (stroke->points == NULL || stroke->points->len == 0)
    return FALSE;

  first = &g_array_index(stroke->points, WaytatorPoint, 0);
  last = &g_array_index(stroke->points, WaytatorPoint, stroke->points->len - 1);
  left = MAX(MIN(first->x, last->x), 0.0);
  top = MAX(MIN(first->y, last->y), 0.0);
  right = MIN(MAX(first->x, last->x), width);
  bottom = MIN(MAX(first->y, last->y), height);
  if (left >= right || top >= bottom)
    return FALSE;

  switch (orientation) {
  case 1:
    graphene_rect_init(box, top, width - right, bottom - top, right - left);
    break;
  case 2:
    graphene_rect_init(box, width - right, height - bottom, right - left, bottom - top);
    break;
  case 3:
    graphene_rect_init(box, height - bottom, left, bottom - top, right - left);
    break;
  default:
    graphene_rect_init(box, left, top, right - left, bottom - top);
    break;
  }
  return TRUE;
}

//the cells a box needs: those it lies on, and one more all round for a smooth blur to go on to
static cairo_rectangle_int_t
waytator_video_blur_get_area(const graphene_rect_t *box,
                             int                    frame_width,
                             int                    frame_height,
                             int                    columns,
                             int                    rows)
{
  const double across = (double) columns / frame_width;
  const double down = (double) rows / frame_height;
  const int left = MAX((int) floor(box->origin.x * across) - 1, 0);
  const int top = MAX((int) floor(box->origin.y * down) - 1, 0);
  const int right = MIN((int) ceil((box->origin.x + box->size.width) * across) + 1, columns);
  const int bottom = MIN((int) ceil((box->origin.y + box->size.height) * down) + 1, rows);

  return (cairo_rectangle_int_t) { left, top, right - left, bottom - top };
}

//the snapshot is in pixels of the frame as it was decoded
static void
waytator_video_blur_append(GtkSnapshot            *snapshot,
                           GskRenderer            *renderer,
                           WaytatorVideoBlurCells *cells,
                           int                     frame_width,
                           int                     frame_height,
                           int                     columns,
                           int                     rows,
                           gboolean                pixelate)
{
  const gboolean gpu = waytator_video_blur_is_gpu(renderer);
  const cairo_rectangle_int_t *area = &cells->area;
  const float across = (float) frame_width / columns;
  const float down = (float) frame_height / rows;

  if (pixelate || !gpu) {
    const graphene_rect_t bounds = GRAPHENE_RECT_INIT(area->x * across,
                                                      area->y * down,
                                                      area->width * across,
                                                      area->height * down);
    GdkTexture *texture = waytator_video_blur_cells_get_texture(cells, renderer);

    //cairo carries the outermost cells on past the edges of a plain texture, which is a smooth blur, but fades a scale
    //node out over the last pixel. so there the smooth one goes under a pixelated one too
    if (!gpu)
      gtk_snapshot_append_texture(snapshot, texture, &bounds);
    if (pixelate)
      gtk_snapshot_append_scaled_texture(snapshot, texture, GSK_SCALING_FILTER_NEAREST, &bounds);
    return;
  }

  //a scale node is drawn with one pixel to each unit of its own space, and whatever enlarges it from there does so
  //smoothly. in a space of one unit to a cell that is the blur, without another pass to wait for
  gtk_snapshot_save(snapshot);
  gtk_snapshot_scale(snapshot, across, down);
  gtk_snapshot_append_scaled_texture(snapshot,
                                     cells->picture,
                                     GSK_SCALING_FILTER_TRILINEAR,
                                     &GRAPHENE_RECT_INIT(area->x, area->y, area->width, area->height));
  gtk_snapshot_restore(snapshot);
}

void
waytator_video_blur_snapshot(GtkSnapshot            *snapshot,
                             GskRenderer            *renderer,
                             WaytatorVideoBlurCache *cache,
                             GdkTexture             *frame,
                             int                     width,
                             int                     height,
                             int                     orientation,
                             const GArray           *objects)
{
  const int turn = ((orientation % 4) + 4) % 4;
  const int frame_width = turn % 2 == 1 ? height : width;
  const int frame_height = turn % 2 == 1 ? width : height;

  if (cache->frame != frame) {
    waytator_video_blur_cache_clear(cache);
    cache->frame = g_object_ref(frame);
  }

  //the finest cells first, so that where two blurs overlap the coarser one shows, whichever was drawn later: a weak one
  //over a strong one would otherwise bring back what that hides. the export goes by the same order
  for (guint level = 0; level < G_N_ELEMENTS(cache->levels); level++) {
    WaytatorVideoBlurCells *cells = &cache->levels[level];
    cairo_rectangle_int_t area = { 0 };
    int columns;
    int rows;

    waytator_video_blur_get_cells(level, frame_width, frame_height, &columns, &rows);
    for (guint i = 0; i < objects->len; i++) {
      const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(objects, i);
      const WaytatorStroke *stroke = waytator_video_object_get_stroke(placed->object);
      graphene_rect_t box;

      if (waytator_video_object_is_blur(placed->object)
          && waytator_video_blur_get_level(stroke) == level
          && waytator_video_blur_get_box(stroke, width, height, turn, &box)) {
        const cairo_rectangle_int_t needed = waytator_video_blur_get_area(&box, frame_width, frame_height, columns, rows);

        if (area.width == 0)
          area = needed;
        else
          gdk_rectangle_union(&area, &needed, &area);
      }
    }
    if (area.width == 0)
      continue;
    waytator_video_blur_cells_prepare(cells, renderer, frame, columns, rows, &area);

    for (guint i = 0; i < objects->len; i++) {
      const WaytatorVideoPlacedObject *placed = waytator_video_objects_get(objects, i);
      const WaytatorStroke *stroke = waytator_video_object_get_stroke(placed->object);
      graphene_rect_t box;

      if (!waytator_video_object_is_blur(placed->object)
          || waytator_video_blur_get_level(stroke) != level
          || !waytator_video_blur_get_box(stroke, width, height, turn, &box))
        continue;

      gtk_snapshot_save(snapshot);
      gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(width / 2.0f, height / 2.0f));
      gtk_snapshot_rotate(snapshot, 90.0f * turn);
      gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(-frame_width / 2.0f, -frame_height / 2.0f));
      //clipped inside the turn: around it, GSK 4.24 draws too little of a scale node and leaves half a cell at the edge
      //of the picture uncovered
      gtk_snapshot_push_clip(snapshot, &box);
      waytator_video_blur_append(snapshot, renderer, cells, frame_width, frame_height, columns, rows,
                                 stroke->blur_type == 1);
      gtk_snapshot_pop(snapshot);
      gtk_snapshot_restore(snapshot);
    }
  }
}

void
waytator_video_blur_warm_up(GskRenderer *renderer)
{
  //any picture will do, it is getting ready to average one that takes the time. of a size that doesn't halve evenly, to
  //go through both steps
  const int size = 250;
  const int n_cells = size >> 4;
  g_autoptr(GBytes) pixels = g_bytes_new_take(g_malloc0((gsize) size * size * 4), (gsize) size * size * 4);
  g_autoptr(GdkTexture) frame = gdk_memory_texture_new(size, size, GDK_MEMORY_DEFAULT, pixels, (gsize) size * 4);
  WaytatorVideoBlurCells cells = { 0 };

  waytator_video_blur_cells_prepare(&cells, renderer, frame, n_cells, n_cells,
                                    &(cairo_rectangle_int_t) { 0, 0, n_cells, n_cells });
  waytator_video_blur_cells_get_texture(&cells, renderer);
  waytator_video_blur_cells_clear(&cells);
}
