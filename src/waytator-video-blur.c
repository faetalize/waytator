#include "waytator-video-blur.h"

void
waytator_video_blur_cache_clear(WaytatorVideoBlurCache *cache)
{
  g_clear_object(&cache->frame);
  for (guint i = 0; i < G_N_ELEMENTS(cache->cells); i++)
    g_clear_object(&cache->cells[i]);
}

//the renderers that draw on the gpu, which enlarge a scale node smoothly up to its edges. the others leave see-through
//pixels there. the type they have in common isn't public, and if it ever goes the way that works everywhere is taken
static gboolean
waytator_video_blur_can_inline(GskRenderer *renderer)
{
  const GType gpu = g_type_from_name("GskGpuRenderer");

  return gpu != G_TYPE_INVALID && G_TYPE_CHECK_INSTANCE_TYPE(renderer, gpu);
}

//the whole frame averaged down to one pixel for each cell. every blur with cells of that size shares it wherever it
//lies, so moving one needs no new one
static GdkTexture *
waytator_video_blur_get_texture(WaytatorVideoBlurCache *cache,
                                GskRenderer            *renderer,
                                guint                   level,
                                int                     columns,
                                int                     rows)
{
  if (cache->cells[level] == NULL) {
    const graphene_rect_t bounds = GRAPHENE_RECT_INIT(0, 0, columns, rows);
    g_autoptr(GskRenderNode) node = gsk_texture_scale_node_new(cache->frame, &bounds, GSK_SCALING_FILTER_TRILINEAR);

    //this waits for the gpu, so a frame has it made once and not for every blur
    cache->cells[level] = gsk_renderer_render_texture(renderer, node, &bounds);
  }

  return cache->cells[level];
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

//the snapshot is in pixels of the frame as it was decoded
static void
waytator_video_blur_append(GtkSnapshot            *snapshot,
                           GskRenderer            *renderer,
                           WaytatorVideoBlurCache *cache,
                           int                     frame_width,
                           int                     frame_height,
                           guint                   level,
                           gboolean                pixelate)
{
  const graphene_rect_t whole = GRAPHENE_RECT_INIT(0, 0, frame_width, frame_height);
  int columns;
  int rows;

  waytator_video_blur_get_cells(level, frame_width, frame_height, &columns, &rows);
  if (pixelate || !waytator_video_blur_can_inline(renderer)) {
    GdkTexture *cells = waytator_video_blur_get_texture(cache, renderer, level, columns, rows);

    //cairo carries the outermost cells on past the edges of a plain texture, which is a smooth blur, but fades a scale
    //node out over the last pixel. so there the smooth one goes under a pixelated one too
    if (!waytator_video_blur_can_inline(renderer))
      gtk_snapshot_append_texture(snapshot, cells, &whole);
    if (pixelate)
      gtk_snapshot_append_scaled_texture(snapshot, cells, GSK_SCALING_FILTER_NEAREST, &whole);
    return;
  }

  //a scale node is drawn with one pixel to each unit of its own space, and whatever enlarges it from there does so
  //smoothly. in a space of one unit to a cell that is the blur, without another pass or a wait
  gtk_snapshot_save(snapshot);
  gtk_snapshot_scale(snapshot, (float) frame_width / columns, (float) frame_height / rows);
  gtk_snapshot_append_scaled_texture(snapshot,
                                     cache->frame,
                                     GSK_SCALING_FILTER_TRILINEAR,
                                     &GRAPHENE_RECT_INIT(0, 0, columns, rows));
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
  for (guint level = 0; level < G_N_ELEMENTS(cache->cells); level++) {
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
      waytator_video_blur_append(snapshot, renderer, cache, frame_width, frame_height, level, stroke->blur_type == 1);
      gtk_snapshot_pop(snapshot);
      gtk_snapshot_restore(snapshot);
    }
  }
}

void
waytator_video_blur_warm_up(GskRenderer *renderer)
{
  //any picture will do, it is getting ready to average one that takes the time
  const int size = 256;
  g_autoptr(GBytes) pixels = g_bytes_new_take(g_malloc0((gsize) size * size * 4), (gsize) size * size * 4);
  WaytatorVideoBlurCache cache = {
    .frame = gdk_memory_texture_new(size, size, GDK_MEMORY_DEFAULT, pixels, (gsize) size * 4),
  };

  waytator_video_blur_get_texture(&cache, renderer, 4, size >> 4, size >> 4);
  waytator_video_blur_cache_clear(&cache);
}
