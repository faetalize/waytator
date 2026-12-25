//the blurs of the preview, drawn offscreen by every renderer there is. a Wayland display only lends its GPU here,
//nothing is shown on it. without one a Broadway display of the test's own stands in, which can only draw with cairo
#include <gio/gio.h>
#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <math.h>
#include <signal.h>
#include <sys/prctl.h>

#include "waytator-video-blur.h"

//how far from a true average a cell may be, of 255. every halving rounds once more
#define TEST_AVERAGE_OFF 4.0

typedef struct {
  const char *name;
  GskRenderer *renderer;
} TestRenderer;

static TestRenderer test_renderers[] = { { "gl", NULL }, { "vulkan", NULL }, { "cairo", NULL } };

//one picture as it was decoded, and how it is shown: the size is the upright one
typedef struct {
  GdkTexture *frame;
  int width;
  int height;
  int orientation;
  int rotation;
  gboolean flip_horizontal;
  gboolean flip_vertical;
  double scale;
} TestPicture;

typedef struct {
  guint32 *pixels;
  int width;
  int height;
} TestDrawn;

static void
test_drawn_clear(TestDrawn *drawn)
{
  g_clear_pointer(&drawn->pixels, g_free);
}

G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC(TestDrawn, test_drawn_clear)

static void
test_add_blur(GArray *objects,
              double  size,
              int     blur_type,
              double  left,
              double  top,
              double  right,
              double  bottom)
{
  const WaytatorPoint points[] = { { left, top, 1.0 }, { right, bottom, 1.0 } };
  WaytatorStroke *stroke = g_new0(WaytatorStroke, 1);
  g_autoptr(WaytatorVideoObject) object = NULL;

  stroke->tool = WAYTATOR_TOOL_BLUR;
  stroke->width = size;
  stroke->blur_type = blur_type;
  stroke->points = g_array_new(FALSE, FALSE, sizeof(WaytatorPoint));
  g_array_append_vals(stroke->points, points, 2);
  object = waytator_video_object_new(stroke);
  waytator_video_objects_add(objects, objects->len + 1, 0, 1, object);
}

//the size of the picture as it is shown, in pixels of its own
static void
test_shown_size(const TestPicture *picture,
                double            *width,
                double            *height)
{
  *width = picture->rotation % 2 == 1 ? picture->height : picture->width;
  *height = picture->rotation % 2 == 1 ? picture->width : picture->height;
}

//only the blurs, over a plain color and under the same turns and clip as in the view, so whatever they leave uncovered
//shows the color
static TestDrawn
test_draw(GskRenderer            *renderer,
          const TestPicture      *picture,
          WaytatorVideoBlurCache *cache,
          const GArray           *objects,
          const GdkRGBA          *background)
{
  GtkSnapshot *snapshot = gtk_snapshot_new();
  g_autoptr(GskRenderNode) node = NULL;
  g_autoptr(GdkTexture) texture = NULL;
  TestDrawn drawn;
  double shown_width;
  double shown_height;

  test_shown_size(picture, &shown_width, &shown_height);
  shown_width *= picture->scale;
  shown_height *= picture->scale;
  drawn.width = (int) ceil(shown_width);
  drawn.height = (int) ceil(shown_height);
  gtk_snapshot_append_color(snapshot, background, &GRAPHENE_RECT_INIT(0, 0, drawn.width, drawn.height));
  gtk_snapshot_push_clip(snapshot, &GRAPHENE_RECT_INIT(0, 0, shown_width, shown_height));
  gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(shown_width / 2.0, shown_height / 2.0));
  gtk_snapshot_scale(snapshot,
                     picture->scale * (picture->flip_horizontal ? -1.0 : 1.0),
                     picture->scale * (picture->flip_vertical ? -1.0 : 1.0));
  gtk_snapshot_rotate(snapshot, 90.0f * picture->rotation);
  gtk_snapshot_translate(snapshot, &GRAPHENE_POINT_INIT(-picture->width / 2.0, -picture->height / 2.0));
  waytator_video_blur_snapshot(snapshot, renderer, cache, picture->frame, picture->width, picture->height,
                               picture->orientation, objects);
  gtk_snapshot_pop(snapshot);

  node = gtk_snapshot_free_to_node(snapshot);
  texture = gsk_renderer_render_texture(renderer, node, &GRAPHENE_RECT_INIT(0, 0, drawn.width, drawn.height));
  drawn.pixels = g_new(guint32, (gsize) drawn.width * drawn.height);
  gdk_texture_download(texture, (guchar *) drawn.pixels, (gsize) drawn.width * 4);
  return drawn;
}

//the point of the upright picture under the middle of a pixel
static void
test_to_upright(const TestPicture *picture,
                int                x,
                int                y,
                double            *upright_x,
                double            *upright_y)
{
  double shown_width;
  double shown_height;
  double turned_x;
  double turned_y;

  test_shown_size(picture, &shown_width, &shown_height);
  turned_x = (x + 0.5) / picture->scale;
  turned_y = (y + 0.5) / picture->scale;
  if (picture->flip_horizontal)
    turned_x = shown_width - turned_x;
  if (picture->flip_vertical)
    turned_y = shown_height - turned_y;

  switch (picture->rotation) {
  case 1:
    *upright_x = turned_y;
    *upright_y = picture->height - turned_x;
    break;
  case 2:
    *upright_x = picture->width - turned_x;
    *upright_y = picture->height - turned_y;
    break;
  case 3:
    *upright_x = picture->width - turned_y;
    *upright_y = turned_x;
    break;
  default:
    *upright_x = turned_x;
    *upright_y = turned_y;
    break;
  }
}

//how far a point is inside the box of a blur, negative outside
static double
test_depth(const GArray *objects,
           guint         index,
           double        x,
           double        y)
{
  const WaytatorStroke *stroke = waytator_video_object_get_stroke(waytator_video_objects_get(objects, index)->object);
  const WaytatorPoint *points = (const WaytatorPoint *) stroke->points->data;

  return MIN(MIN(x - MIN(points[0].x, points[1].x), MAX(points[0].x, points[1].x) - x),
             MIN(y - MIN(points[0].y, points[1].y), MAX(points[0].y, points[1].y) - y));
}

static int
test_difference(guint32 first,
                guint32 second)
{
  int difference = 0;

  for (int shift = 0; shift < 32; shift += 8)
    difference = MAX(difference, abs((int) (first >> shift & 0xff) - (int) (second >> shift & 0xff)));
  return difference;
}

static GdkTexture *
test_texture_new(guint32 *pixels,
                 int      width,
                 int      height)
{
  g_autoptr(GBytes) bytes = g_bytes_new_take(pixels, (gsize) width * height * 4);

  return gdk_memory_texture_new(width, height, GDK_MEMORY_DEFAULT, bytes, (gsize) width * 4);
}

//a frame, of any one color per block of pixels given by a function of the block
static GdkTexture *
test_frame_new(int width,
               int height,
               int block,
               guint32 (*color)(int column, int row))
{
  guint32 *pixels = g_new(guint32, (gsize) width * height);

  for (int y = 0; y < height; y++) {
    for (int x = 0; x < width; x++)
      pixels[(gsize) y * width + x] = color(x / block, y / block);
  }
  return test_texture_new(pixels, width, height);
}

static guint32
test_any_color(int column,
               int row)
{
  const guint32 mixed = ((guint32) column * 73856093u) ^ ((guint32) row * 19349663u);

  return 0xff000000u | (mixed * 1274126177u >> 8);
}

//every pixel inside a box is the same whatever is under it, and none outside the boxes is touched. for every turn of the
//decoded picture, every turn and flip of the edit, and a box in each corner, along each edge and in the middle, of
//both kinds of blur. a hole here would show what someone meant to hide
static void
test_covers(gconstpointer data)
{
  const TestRenderer *test = data;
  //a big picture with sides that no size of cell divides, shown smaller, and a small one shown bigger
  static const struct {
    int width;
    int height;
    double scale;
  } sizes[] = { { 3838, 2158, 0.2 }, { 333, 187, 1.3 } };
  const GdkRGBA backgrounds[] = { { 1, 0, 1, 1 }, { 0, 1, 0, 1 } };
  const guint32 colors[] = { 0xffff00ff, 0xff00ff00 };

  if (test->renderer == NULL) {
    g_test_skip("no display with such a renderer");
    return;
  }

  for (guint size = 0; size < G_N_ELEMENTS(sizes); size++) {
    const double w = sizes[size].width;
    const double h = sizes[size].height;
    g_autoptr(GdkTexture) upright = test_frame_new(sizes[size].width, sizes[size].height, 3, test_any_color);
    g_autoptr(GdkTexture) sideways = test_frame_new(sizes[size].height, sizes[size].width, 3, test_any_color);

    for (int kind = 0; kind < 4; kind++) {
      g_autoptr(GArray) objects = waytator_video_objects_new();
      WaytatorVideoBlurCache caches[2] = { 0 };

      //the first kind of boxes is where the edges of the picture are, the other in between them, apart from each other
      if (kind / 2 == 0) {
        test_add_blur(objects, 32, kind % 2, 0, 0, w * 0.31, h * 0.27);
        test_add_blur(objects, 64, kind % 2, w * 0.72, -5, w + 9, h * 0.3);
        test_add_blur(objects, 16, kind % 2, w, h, w * 0.66, h * 0.61);
        test_add_blur(objects, 128, kind % 2, 0, h * 0.7, w * 0.28, h);
      } else {
        test_add_blur(objects, 64, kind % 2, w * 0.4, 0, w * 0.62, h * 0.21);
        test_add_blur(objects, 32, kind % 2, w * 0.81, h * 0.4, w, h * 0.7);
        test_add_blur(objects, 128, kind % 2, w * 0.37, h * 0.8, w * 0.6, h);
        test_add_blur(objects, 16, kind % 2, 0, h * 0.35, w * 0.2, h * 0.62);
        test_add_blur(objects, 32, kind % 2, w * 0.41, h * 0.4, w * 0.6, h * 0.55);
      }

      for (int turn = 0; turn < 4 * 4 * 4; turn++) {
        const TestPicture picture = {
          .frame = turn % 2 == 1 ? sideways : upright,
          .width = sizes[size].width,
          .height = sizes[size].height,
          .orientation = turn % 4,
          .rotation = turn / 4 % 4,
          .flip_horizontal = (turn / 16 & 1) != 0,
          .flip_vertical = (turn / 16 & 2) != 0,
          .scale = sizes[size].scale,
        };
        g_auto(TestDrawn) over_first = test_draw(test->renderer, &picture, &caches[turn % 2], objects, &backgrounds[0]);
        g_auto(TestDrawn) over_second = test_draw(test->renderer, &picture, &caches[turn % 2], objects, &backgrounds[1]);
        guint inside = 0;
        guint holes = 0;
        guint spills = 0;

        for (int y = 0; y < over_first.height; y++) {
          for (int x = 0; x < over_first.width; x++) {
            const gsize at = (gsize) y * over_first.width + x;
            double depth = -G_MAXDOUBLE;
            double upright_x;
            double upright_y;
            double edge;

            test_to_upright(&picture, x, y, &upright_x, &upright_y);
            for (guint i = 0; i < objects->len; i++)
              depth = MAX(depth, test_depth(objects, i, upright_x, upright_y));
            //a pixel the end of the picture runs through is only partly picture
            edge = MIN(MIN(upright_x, w - upright_x), MIN(upright_y, h - upright_y)) * picture.scale;
            depth *= picture.scale;

            if (depth > 0.55 && edge > 0.55) {
              inside++;
              holes += test_difference(over_first.pixels[at], over_second.pixels[at]) > 3;
            } else if (depth < -0.55) {
              spills += over_first.pixels[at] != colors[0] || over_second.pixels[at] != colors[1];
            }
          }
        }

        g_test_message("%dx%d kind %d orientation %d rotation %d flips %d: %u inside, %u holes, %u spills",
                       picture.width, picture.height, kind, picture.orientation, picture.rotation, turn / 16,
                       inside, holes, spills);
        g_assert_cmpuint(inside, >, 10000);
        g_assert_cmpuint(holes, ==, 0);
        g_assert_cmpuint(spills, ==, 0);
      }
      waytator_video_blur_cache_clear(&caches[0]);
      waytator_video_blur_cache_clear(&caches[1]);
    }
  }
}

//rows of every shade in no order, each three pixels high
static guint32
test_stripes(int column,
             int row)
{
  (void) column;

  return test_any_color(0, row / 3);
}

static guint32
test_stripes_down(int column,
                  int row)
{
  return test_stripes(row, column);
}

//lines as thin as those of a letter, a pixel lower in every column, so that there is one at each height of a cell
static guint32
test_stairs(int column,
            int row)
{
  return (row + column / 20) % 24 < 2 ? 0xffffffff : 0xff000000;
}

//how much of each pixel along one side of a picture belongs to which cell
static double
test_share(int pixel,
           int cell,
           double size)
{
  return MAX(0.0, MIN(pixel + 1.0, (cell + 1) * size) - MAX((double) pixel, cell * size));
}

//what every cell of a picture comes to, worked out from each of its pixels. three channels to a cell
static double *
test_average(guint32 (*color)(int column, int row),
             int       width,
             int       height,
             int       columns,
             int       rows)
{
  const double across = (double) width / columns;
  const double down = (double) height / rows;
  double *cells = g_new0(double, (gsize) columns * rows * 3);

  for (int y = 0; y < height; y++) {
    for (int x = 0; x < width; x++) {
      const guint32 pixel = color(x, y);

      for (int row = (int) (y / down); row < rows && row * down < y + 1; row++) {
        for (int column = (int) (x / across); column < columns && column * across < x + 1; column++) {
          const double share = test_share(x, column, across) * test_share(y, row, down) / (across * down);

          for (int i = 0; i < 3; i++)
            cells[(row * columns + column) * 3 + i] += share * (pixel >> (8 * i) & 0xff);
        }
      }
    }
  }
  return cells;
}

//every cell is the average of all of its pixels, at any size of picture and whatever the way they are shrunk: a line of
//text that counts for more than the next one, or not at all, isn't what the export makes of it and flickers when it
//scrolls. compared all over the picture with an average worked out one pixel at a time
static void
test_true_averages(gconstpointer data)
{
  const TestRenderer *test = data;
  static const int sizes[][2] = {
    { 1920, 1080 }, { 1366, 768 }, { 1280, 720 }, { 3840, 2160 }, { 1367, 769 }, { 853, 479 }, { 1080, 1919 },
  };
  static guint32 (*const patterns[])(int column, int row) = { test_stripes, test_stripes_down, test_stairs };

  if (test->renderer == NULL) {
    g_test_skip("no display with such a renderer");
    return;
  }

  for (guint size = 0; size < G_N_ELEMENTS(sizes); size++) {
    const int width = sizes[size][0];
    const int height = sizes[size][1];

    for (guint pattern = 0; pattern < G_N_ELEMENTS(patterns); pattern++) {
      g_autoptr(GdkTexture) frame = test_frame_new(width, height, 1, patterns[pattern]);
      const TestPicture picture = { .frame = frame, .width = width, .height = height, .scale = 1.0 };
      WaytatorVideoBlurCache cache = { 0 };

      for (guint level = 4; level < 7; level++) {
        int columns;
        int rows;
        g_autofree double *cells = NULL;

        waytator_video_blur_get_cells(level, width, height, &columns, &rows);
        cells = test_average(patterns[pattern], width, height, columns, rows);
        for (int blur_type = 0; blur_type < 2; blur_type++) {
          g_autoptr(GArray) objects = waytator_video_objects_new();
          g_auto(TestDrawn) drawn = { 0 };
          double worst = 0.0;
          double total = 0.0;
          guint n = 0;

          test_add_blur(objects, 1 << level, blur_type, 0, 0, width, height);
          drawn = test_draw(test->renderer, &picture, &cache, objects, &(GdkRGBA) { 1, 0, 0, 1 });
          //steps that share nothing with a cell, so they come by every place in one
          for (int y = 1; y < height; y += 7) {
            for (int x = 1; x < width; x += 11) {
              const double column = (x + 0.5) * columns / width;
              const double row = (y + 0.5) * rows / height;
              const double smooth_column = CLAMP(column - 0.5, 0, columns - 1);
              const double smooth_row = CLAMP(row - 0.5, 0, rows - 1);
              const int first_column = (int) smooth_column;
              const int first_row = (int) smooth_row;

              //right at the edge of a cell either side will do
              if (blur_type == 1
                  && (fabs(column - round(column)) * width / columns < 1.1
                      || fabs(row - round(row)) * height / rows < 1.1))
                continue;

              for (int i = 0; i < 3; i++) {
                double expected = 0.0;
                double off;

                if (blur_type == 1) {
                  expected = cells[((int) row * columns + (int) column) * 3 + i];
                } else {
                  for (int part = 0; part < 4; part++) {
                    const int next_column = MIN(first_column + part % 2, columns - 1);
                    const int next_row = MIN(first_row + part / 2, rows - 1);
                    const double right = smooth_column - first_column;
                    const double below = smooth_row - first_row;

                    expected += cells[(next_row * columns + next_column) * 3 + i]
                              * (part % 2 == 1 ? right : 1.0 - right) * (part / 2 == 1 ? below : 1.0 - below);
                  }
                }
                off = fabs((drawn.pixels[(gsize) y * width + x] >> (8 * i) & 0xff) - expected);
                worst = MAX(worst, off);
                total += off;
                n++;
              }
            }
          }
          g_test_message("%dx%d pattern %u cells of %d type %d: %.2f off, %.1f at most",
                         width, height, pattern, 1 << level, blur_type, total / n, worst);
          g_assert_cmpfloat(worst, <=, TEST_AVERAGE_OFF);
        }
      }
      waytator_video_blur_cache_clear(&cache);
    }
  }
}

static guint32
test_cell_color(int column,
                int row)
{
  return 0xff000000u | (guint32) (40 + column * 25) << 16 | (guint32) (40 + row * 30) << 8 | (guint32) ((column + row) % 2 * 200);
}

//the cells are where they are in the file, 16 pixels each from the top left of the decoded picture, and don't follow
//the box: a frame with one color for each of them comes out as it was
static void
test_cells_belong_to_the_picture(gconstpointer data)
{
  const TestRenderer *test = data;
  const int size = 16;

  if (test->renderer == NULL) {
    g_test_skip("no display with such a renderer");
    return;
  }

  for (int orientation = 0; orientation < 4; orientation++) {
    const gboolean sideways = orientation % 2 == 1;
    g_autoptr(GdkTexture) frame = test_frame_new(8 * size, 6 * size, size, test_cell_color);
    g_autoptr(GArray) objects = waytator_video_objects_new();
    WaytatorVideoBlurCache cache = { 0 };
    const TestPicture picture = {
      .frame = frame,
      .width = (sideways ? 6 : 8) * size,
      .height = (sideways ? 8 : 6) * size,
      .orientation = orientation,
      .scale = 1.0,
    };
    //what puts a decoded pixel where it is upright turns it back too, seen as another turned picture
    const TestPicture decoded = {
      .width = 8 * size,
      .height = 6 * size,
      .rotation = orientation,
      .scale = 1.0,
    };
    g_auto(TestDrawn) drawn = { 0 };

    test_add_blur(objects, size, 1, 7, 5, picture.width - 11, picture.height - 3);
    drawn = test_draw(test->renderer, &picture, &cache, objects, &(GdkRGBA) { 0, 0, 0, 1 });
    for (int y = 6; y < picture.height - 4; y++) {
      for (int x = 8; x < picture.width - 12; x++) {
        double decoded_x;
        double decoded_y;
        guint32 expected;

        test_to_upright(&decoded, x, y, &decoded_x, &decoded_y);
        expected = test_cell_color((int) decoded_x / size, (int) decoded_y / size);
        g_assert_cmpint(test_difference(drawn.pixels[y * drawn.width + x], expected), <=, 2);
      }
    }
    waytator_video_blur_cache_clear(&cache);
  }
}

static guint32
test_checks(int column,
            int row)
{
  return (column + row) % 2 == 0 ? 0xffffffff : 0xff000000;
}

//a pattern finer than the cells is gone, in both kinds of blur
static void
test_hides(gconstpointer data)
{
  const TestRenderer *test = data;

  if (test->renderer == NULL) {
    g_test_skip("no display with such a renderer");
    return;
  }

  for (int blur_type = 0; blur_type < 2; blur_type++) {
    g_autoptr(GdkTexture) frame = test_frame_new(320, 256, 4, test_checks);
    g_autoptr(GArray) objects = waytator_video_objects_new();
    WaytatorVideoBlurCache cache = { 0 };
    const TestPicture picture = { .frame = frame, .width = 320, .height = 256, .scale = 1.0 };
    g_auto(TestDrawn) drawn = { 0 };

    test_add_blur(objects, 16, blur_type, 0, 0, 320, 256);
    drawn = test_draw(test->renderer, &picture, &cache, objects, &(GdkRGBA) { 1, 0, 0, 1 });
    for (int i = 0; i < 320 * 256; i++)
      g_assert_cmpint(test_difference(drawn.pixels[i], 0xff808080), <=, 3);
    waytator_video_blur_cache_clear(&cache);
  }
}

//a blur goes from cell to cell without a step anywhere, a pixelated one is flat inside each and jumps between them
static void
test_smooth_or_flat(gconstpointer data)
{
  const TestRenderer *test = data;

  if (test->renderer == NULL) {
    g_test_skip("no display with such a renderer");
    return;
  }

  for (int blur_type = 0; blur_type < 2; blur_type++) {
    g_autoptr(GdkTexture) frame = test_frame_new(512, 384, 32, test_checks);
    g_autoptr(GArray) objects = waytator_video_objects_new();
    WaytatorVideoBlurCache cache = { 0 };
    const TestPicture picture = { .frame = frame, .width = 512, .height = 384, .scale = 2.0 };
    g_auto(TestDrawn) drawn = { 0 };
    int steepest = 0;
    int moving = 0;

    test_add_blur(objects, 32, blur_type, 0, 0, 512, 384);
    drawn = test_draw(test->renderer, &picture, &cache, objects, &(GdkRGBA) { 1, 0, 0, 1 });
    for (int x = 0; x < drawn.width - 1; x++) {
      const int step = test_difference(drawn.pixels[100 * drawn.width + x], drawn.pixels[100 * drawn.width + x + 1]);

      steepest = MAX(steepest, step);
      moving += step > 0;
    }
    if (blur_type == 1) {
      //enlarged with the rest of the picture, so an edge can take two or three pixels
      g_assert_cmpint(steepest, >, 80);
      g_assert_cmpint(moving, <=, 15 * 3);
    } else {
      //white to black over the 64 pixels a cell takes here
      g_assert_cmpint(steepest, <=, 8);
      g_assert_cmpint(moving, >, 400);
    }
    waytator_video_blur_cache_clear(&cache);
  }
}

//where blurs overlap the coarsest one shows, however they are stacked, so a light one drawn over a strong one doesn't
//uncover anything. of two alike the upper one shows
static void
test_coarsest_shows(gconstpointer data)
{
  const TestRenderer *test = data;

  if (test->renderer == NULL) {
    g_test_skip("no display with such a renderer");
    return;
  }

  for (int blur_type = 0; blur_type < 2; blur_type++) {
    g_autoptr(GdkTexture) frame = test_frame_new(512, 384, 16, test_any_color);
    g_autoptr(GArray) alone = waytator_video_objects_new();
    g_autoptr(GArray) under = waytator_video_objects_new();
    g_autoptr(GArray) over = waytator_video_objects_new();
    const TestPicture picture = { .frame = frame, .width = 512, .height = 384, .scale = 1.0 };
    const GdkRGBA black = { 0, 0, 0, 1 };
    WaytatorVideoBlurCache cache = { 0 };
    g_auto(TestDrawn) expected = { 0 };
    g_auto(TestDrawn) drawn_under = { 0 };
    g_auto(TestDrawn) drawn_over = { 0 };

    test_add_blur(alone, 128, 1 - blur_type, 100, 80, 400, 300);
    test_add_blur(under, 128, 1 - blur_type, 100, 80, 400, 300);
    test_add_blur(under, 16, blur_type, 0, 0, 512, 384);
    test_add_blur(over, 128, blur_type, 100, 80, 400, 300);
    test_add_blur(over, 16, blur_type, 0, 0, 512, 384);
    test_add_blur(over, 128, 1 - blur_type, 100, 80, 400, 300);
    expected = test_draw(test->renderer, &picture, &cache, alone, &black);
    drawn_under = test_draw(test->renderer, &picture, &cache, under, &black);
    drawn_over = test_draw(test->renderer, &picture, &cache, over, &black);
    for (int y = 81; y < 299; y++) {
      for (int x = 101; x < 399; x++) {
        g_assert_cmpint(test_difference(drawn_under.pixels[y * 512 + x], expected.pixels[y * 512 + x]), <=, 1);
        g_assert_cmpint(test_difference(drawn_over.pixels[y * 512 + x], expected.pixels[y * 512 + x]), <=, 1);
      }
    }
    //beside it the light one shows
    g_assert_cmpint(test_difference(drawn_under.pixels[40 * 512 + 40], expected.pixels[40 * 512 + 40]), >, 20);
    waytator_video_blur_cache_clear(&cache);
  }
}

//a box dragged over a paused video shows wherever it goes what a blur of the whole picture shows there, right up to its
//edges
static void
test_moves_on_a_frame(gconstpointer data)
{
  const TestRenderer *test = data;
  const int width = 1000;
  const int height = 562;
  static const double places[][2] = { { 400, 200 }, { 395, 190 }, { 100, 60 }, { 700, 400 }, { 0, 0 } };

  if (test->renderer == NULL) {
    g_test_skip("no display with such a renderer");
    return;
  }

  for (int blur_type = 0; blur_type < 2; blur_type++) {
    g_autoptr(GdkTexture) frame = test_frame_new(width, height, 3, test_any_color);
    const TestPicture picture = { .frame = frame, .width = width, .height = height, .scale = 1.0 };
    const GdkRGBA black = { 0, 0, 0, 1 };
    g_autoptr(GArray) everywhere = waytator_video_objects_new();
    WaytatorVideoBlurCache cache = { 0 };
    WaytatorVideoBlurCache other = { 0 };
    g_auto(TestDrawn) expected = { 0 };

    test_add_blur(everywhere, 32, blur_type, 0, 0, width, height);
    expected = test_draw(test->renderer, &picture, &other, everywhere, &black);
    waytator_video_blur_cache_clear(&other);

    for (guint i = 0; i < G_N_ELEMENTS(places); i++) {
      g_autoptr(GArray) objects = waytator_video_objects_new();
      g_auto(TestDrawn) moved = { 0 };

      //two of them, so what is ready for the one that stays has to grow
      test_add_blur(objects, 32, blur_type, 420, 220, 500, 300);
      test_add_blur(objects, 32, blur_type, places[i][0], places[i][1], places[i][0] + 210, places[i][1] + 130);
      moved = test_draw(test->renderer, &picture, &cache, objects, &black);
      for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
          if (MAX(test_depth(objects, 0, x + 0.5, y + 0.5), test_depth(objects, 1, x + 0.5, y + 0.5)) > 0.0)
            g_assert_cmpint(test_difference(moved.pixels[y * width + x], expected.pixels[y * width + x]), <=, 2);
        }
      }
    }
    waytator_video_blur_cache_clear(&cache);
  }
}

//a frame drawn again uses the cells it has, and the next one lets go of it, also when nothing is blurred by then
static void
test_holds_one_frame(gconstpointer data)
{
  const TestRenderer *test = data;
  GdkTexture *frame = test_frame_new(320, 256, 4, test_any_color);
  g_autoptr(GdkTexture) next = test_frame_new(320, 256, 4, test_checks);
  g_autoptr(GArray) objects = waytator_video_objects_new();
  g_autoptr(GArray) nothing = waytator_video_objects_new();
  const GdkRGBA black = { 0, 0, 0, 1 };
  TestPicture picture = { .frame = frame, .width = 320, .height = 256, .scale = 1.0 };
  WaytatorVideoBlurCache cache = { 0 };
  g_auto(TestDrawn) drawn = { 0 };
  g_auto(TestDrawn) again = { 0 };
  g_auto(TestDrawn) after = { 0 };
  GdkTexture *cells;

  g_object_add_weak_pointer(G_OBJECT(frame), (gpointer *) &frame);
  if (test->renderer == NULL) {
    g_object_unref(frame);
    g_test_skip("no display with such a renderer");
    return;
  }

  test_add_blur(objects, 16, 1, 10, 10, 200, 200);
  drawn = test_draw(test->renderer, &picture, &cache, objects, &black);
  cells = cache.levels[4].texture;
  g_assert_nonnull(cells);
  again = test_draw(test->renderer, &picture, &cache, objects, &black);
  g_assert_true(cache.levels[4].texture == cells);

  g_object_unref(frame);
  picture.frame = next;
  after = test_draw(test->renderer, &picture, &cache, nothing, &black);
  g_assert_null(cache.levels[4].texture);
  g_assert_null(cache.levels[4].picture);
  g_assert_true(cache.frame == next);
  g_assert_null(frame);

  waytator_video_blur_cache_clear(&cache);
  g_assert_null(cache.frame);
}

static void
test_warm_up(gconstpointer data)
{
  const TestRenderer *test = data;

  if (test->renderer == NULL) {
    g_test_skip("no display with such a renderer");
    return;
  }
  waytator_video_blur_warm_up(test->renderer);
}

static void
test_die_with_us(gpointer user_data)
{
  (void) user_data;

  prctl(PR_SET_PDEATHSIG, SIGKILL);
}

//its sockets go in a folder short enough for their paths
static GSubprocess *
test_start_broadway(const char *folder)
{
  g_autofree char *program = g_find_program_in_path("gtk4-broadwayd");
  g_autofree char *http = g_build_filename(folder, "http", NULL);
  g_autofree char *socket_path = g_build_filename(folder, "broadway6.socket", NULL);
  g_autoptr(GSubprocessLauncher) launcher = NULL;
  g_autoptr(GSubprocess) broadway = NULL;

  if (program == NULL)
    return NULL;

  launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE);
  g_subprocess_launcher_set_child_setup(launcher, test_die_with_us, NULL, NULL);
  g_subprocess_launcher_setenv(launcher, "XDG_RUNTIME_DIR", folder, TRUE);
  broadway = g_subprocess_launcher_spawn(launcher, NULL, program, "--unixsocket", http, ":5", NULL);
  for (int i = 0; broadway != NULL && i < 500; i++) {
    if (g_file_test(socket_path, G_FILE_TEST_EXISTS)) {
      g_setenv("XDG_RUNTIME_DIR", folder, TRUE);
      g_setenv("GDK_BACKEND", "broadway", TRUE);
      g_setenv("BROADWAY_DISPLAY", ":5", TRUE);
      return g_steal_pointer(&broadway);
    }
    g_usleep(10000);
  }
  return NULL;
}

int
main(int    argc,
     char **argv)
{
  static const struct {
    const char *name;
    GTestDataFunc run;
  } tests[] = {
    { "covers", test_covers },
    { "cells-belong-to-the-picture", test_cells_belong_to_the_picture },
    { "true-averages", test_true_averages },
    { "hides", test_hides },
    { "smooth-or-flat", test_smooth_or_flat },
    { "coarsest-shows", test_coarsest_shows },
    { "moves-on-a-frame", test_moves_on_a_frame },
    { "holds-one-frame", test_holds_one_frame },
    { "warm-up", test_warm_up },
  };
  g_autofree char *folder = g_strdup("/tmp/waytator-blur-XXXXXX");
  g_autoptr(GSubprocess) broadway = NULL;
  int result;

  g_setenv("GDK_DEBUG", "no-portals", TRUE);
  g_setenv("GTK_USE_PORTAL", "0", TRUE);
  g_setenv("GTK_A11Y", "none", TRUE);
  g_setenv("GSETTINGS_BACKEND", "memory", TRUE);
  g_setenv("DBUS_SESSION_BUS_ADDRESS", "disabled:", TRUE);
  g_test_init(&argc, &argv, NULL);
  g_assert_nonnull(g_mkdtemp(folder));

  if (g_getenv("WAYLAND_DISPLAY") != NULL)
    g_setenv("GDK_BACKEND", "wayland", TRUE);
  else
    broadway = test_start_broadway(folder);

  if ((g_getenv("WAYLAND_DISPLAY") == NULL && broadway == NULL) || !gtk_init_check()) {
    g_print("1..0 # SKIP no display to draw with, and no gtk4-broadwayd to stand in for one\n");
    result = 77;
  } else {
    test_renderers[0].renderer = gsk_gl_renderer_new();
#ifdef GSK_TYPE_VULKAN_RENDERER
    test_renderers[1].renderer = gsk_vulkan_renderer_new();
#endif
    test_renderers[2].renderer = gsk_cairo_renderer_new();
    for (guint i = 0; i < G_N_ELEMENTS(test_renderers); i++) {
      if (test_renderers[i].renderer != NULL
          && !gsk_renderer_realize_for_display(test_renderers[i].renderer, gdk_display_get_default(), NULL))
        g_clear_object(&test_renderers[i].renderer);
      for (guint n = 0; n < G_N_ELEMENTS(tests); n++) {
        g_autofree char *path = g_strdup_printf("/video-blur/%s/%s", test_renderers[i].name, tests[n].name);

        g_test_add_data_func(path, &test_renderers[i], tests[n].run);
      }
    }
    result = g_test_run();
    for (guint i = 0; i < G_N_ELEMENTS(test_renderers); i++) {
      if (test_renderers[i].renderer != NULL)
        gsk_renderer_unrealize(test_renderers[i].renderer);
      g_clear_object(&test_renderers[i].renderer);
    }
  }

  if (broadway != NULL) {
    g_autofree char *http = g_build_filename(folder, "http", NULL);
    g_autofree char *socket_path = g_build_filename(folder, "broadway6.socket", NULL);

    g_subprocess_force_exit(broadway);
    g_subprocess_wait(broadway, NULL, NULL);
    g_unlink(http);
    g_unlink(socket_path);
  }
  g_rmdir(folder);
  return result;
}
