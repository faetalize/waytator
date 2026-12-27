#include "waytator-video-reach.h"

#include <math.h>

#include "waytator-stroke.h"

//how long a piece of a stroke stays in the picture, in units of the target: about as much as a finger or a hurried
//pointer needs
#define WAYTATOR_VIDEO_REACH_GRIP 24.0
//of a big text it is this much of its size, or it could be the empty corner beside a T
#define WAYTATOR_VIDEO_REACH_LETTER 0.7
//what is left of rounding, in source pixels
#define WAYTATOR_VIDEO_REACH_SLACK 1e-6
//an ellipse is followed along this many straight sides
#define WAYTATOR_VIDEO_REACH_SIDES 72
//the most lines across the inside of a box
#define WAYTATOR_VIDEO_REACH_MAX_ROWS 64
//see waytator_video_reach_get_bends, and how closely it is looked between two: this often two thirds of what is left
#define WAYTATOR_VIDEO_REACH_BENDS 6
#define WAYTATOR_VIDEO_REACH_THIRDS 60
//how often several strokes are gone round for a step that does for all of them
#define WAYTATOR_VIDEO_REACH_ROUNDS 64

typedef struct {
  double left;
  double top;
  double right;
  double bottom;
} WaytatorVideoReachBox;

//a straight piece of a stroke that can be pressed: of its line, or across the inside of what is pressed anywhere in its box
typedef struct {
  double from_x;
  double from_y;
  double to_x;
  double to_y;
} WaytatorVideoReachLine;

typedef struct {
  //WaytatorVideoReachLine
  GArray *lines;
  //round all of them
  WaytatorVideoReachBox box;
  //how long a piece of it stays in the picture
  double grip;
  //how the stroke is turned, worked out once for all of its lines: what it is turned about takes all of its points to find
  gboolean turned;
  double pivot_x;
  double pivot_y;
  double cosine;
  double sine;
} WaytatorVideoReachStroke;

static void
waytator_video_reach_stroke_clear(gpointer data)
{
  g_array_unref(((WaytatorVideoReachStroke *) data)->lines);
}

//the part of the source that shows
static WaytatorVideoReachBox
waytator_video_reach_get_picture(const WaytatorVideoPlace *place)
{
  double x = place->x;
  double y = place->y;
  double other_x = place->x + place->width;
  double other_y = place->y + place->height;

  waytator_video_place_point_to_source(place, &x, &y);
  waytator_video_place_point_to_source(place, &other_x, &other_y);
  return (WaytatorVideoReachBox) { MIN(x, other_x), MIN(y, other_y), MAX(x, other_x), MAX(y, other_y) };
}

//the same as waytator_stroke_to_image
static void
waytator_video_reach_turn_point(const WaytatorVideoReachStroke *reach,
                                double                         *x,
                                double                         *y)
{
  double dx;
  double dy;

  if (!reach->turned)
    return;

  dx = *x - reach->pivot_x;
  dy = *y - reach->pivot_y;
  *x = reach->pivot_x + dx * reach->cosine - dy * reach->sine;
  *y = reach->pivot_y + dx * reach->sine + dy * reach->cosine;
}

//between two points as the stroke has them before it is turned
static void
waytator_video_reach_add_line(WaytatorVideoReachStroke *reach,
                              double                    from_x,
                              double                    from_y,
                              double                    to_x,
                              double                    to_y)
{
  WaytatorVideoReachLine line = { from_x, from_y, to_x, to_y };

  waytator_video_reach_turn_point(reach, &line.from_x, &line.from_y);
  waytator_video_reach_turn_point(reach, &line.to_x, &line.to_y);
  reach->box.left = MIN(reach->box.left, MIN(line.from_x, line.to_x));
  reach->box.top = MIN(reach->box.top, MIN(line.from_y, line.to_y));
  reach->box.right = MAX(reach->box.right, MAX(line.from_x, line.to_x));
  reach->box.bottom = MAX(reach->box.bottom, MAX(line.from_y, line.to_y));
  g_array_append_val(reach->lines, line);
}

//lines across the inside of a box or an ellipse, close enough together that a picture lying altogether inside it has one
static void
waytator_video_reach_add_rows(WaytatorVideoReachStroke    *reach,
                              const WaytatorVideoReachBox *box,
                              const WaytatorVideoReachBox *picture,
                              gboolean                     is_ellipse)
{
  const double apart = MIN(picture->right - picture->left, picture->bottom - picture->top) / 4.0;
  const double height = box->bottom - box->top;
  const int n_rows = (int) CLAMP(ceil(height / MAX(apart, 1.0)), 1.0, WAYTATOR_VIDEO_REACH_MAX_ROWS);
  const double center_x = (box->left + box->right) / 2.0;

  for (int row = 0; row <= n_rows; row++) {
    const double down = 2.0 * row / n_rows - 1.0;
    const double half = (box->right - box->left) / 2.0 * (is_ellipse ? sqrt(MAX(1.0 - down * down, 0.0)) : 1.0);
    const double y = box->top + height * row / n_rows;

    waytator_video_reach_add_line(reach, center_x - half, y, center_x + half, y);
  }
}

static void
waytator_video_reach_add_outline(WaytatorVideoReachStroke    *reach,
                                 const WaytatorVideoReachBox *box)
{
  waytator_video_reach_add_line(reach, box->left, box->top, box->right, box->top);
  waytator_video_reach_add_line(reach, box->right, box->top, box->right, box->bottom);
  waytator_video_reach_add_line(reach, box->right, box->bottom, box->left, box->bottom);
  waytator_video_reach_add_line(reach, box->left, box->bottom, box->left, box->top);
}

static void
waytator_video_reach_add_ellipse(WaytatorVideoReachStroke    *reach,
                                 const WaytatorVideoReachBox *box)
{
  const double x = (box->left + box->right) / 2.0;
  const double y = (box->top + box->bottom) / 2.0;
  const double across = (box->right - box->left) / 2.0;
  const double down = (box->bottom - box->top) / 2.0;

  for (int side = 0; side < WAYTATOR_VIDEO_REACH_SIDES; side++) {
    const double from = 2.0 * G_PI * side / WAYTATOR_VIDEO_REACH_SIDES;
    const double to = 2.0 * G_PI * (side + 1) / WAYTATOR_VIDEO_REACH_SIDES;

    waytator_video_reach_add_line(reach,
                                  x + across * cos(from),
                                  y + down * sin(from),
                                  x + across * cos(to),
                                  y + down * sin(to));
  }
}

//FALSE for one without ink. for_grip has only what a text can be held by, not all of its box
static gboolean
waytator_video_reach_stroke_init(WaytatorVideoReachStroke    *reach,
                                 const WaytatorStroke        *stroke,
                                 const WaytatorVideoPlace    *place,
                                 const WaytatorVideoReachBox *picture,
                                 gboolean                     for_grip)
{
  WaytatorVideoReachBox box;

  if (!waytator_stroke_get_bounds(stroke, &box.left, &box.top, &box.right, &box.bottom))
    return FALSE;

  reach->lines = g_array_new(FALSE, FALSE, sizeof(WaytatorVideoReachLine));
  reach->box = (WaytatorVideoReachBox) { G_MAXDOUBLE, G_MAXDOUBLE, -G_MAXDOUBLE, -G_MAXDOUBLE };
  reach->grip = WAYTATOR_VIDEO_REACH_GRIP / waytator_video_place_get_scale(place);
  reach->turned = stroke->rotation != 0.0;
  if (reach->turned)
    waytator_stroke_get_pivot(stroke, &reach->pivot_x, &reach->pivot_y);
  reach->cosine = cos(stroke->rotation);
  reach->sine = sin(stroke->rotation);

  switch (stroke->tool) {
  case WAYTATOR_TOOL_TEXT:
    if (for_grip) {
      //letters all have ink along the middle, above and below it many have none. the outline is only for the box round it
      waytator_video_reach_add_outline(reach, &box);
      g_array_set_size(reach->lines, 0);
      waytator_video_reach_add_line(reach,
                                    box.left,
                                    (box.top + box.bottom) / 2.0,
                                    box.right,
                                    (box.top + box.bottom) / 2.0);
      reach->grip = MAX(reach->grip, stroke->width * WAYTATOR_VIDEO_REACH_LETTER);
      return TRUE;
    }
    G_GNUC_FALLTHROUGH;
  case WAYTATOR_TOOL_KEYS:
  case WAYTATOR_TOOL_BLUR:
    waytator_video_reach_add_outline(reach, &box);
    waytator_video_reach_add_rows(reach, &box, picture, FALSE);
    return TRUE;
  case WAYTATOR_TOOL_RECTANGLE:
    waytator_video_reach_add_outline(reach, &box);
    if (stroke->fill_a > 0.0)
      waytator_video_reach_add_rows(reach, &box, picture, FALSE);
    return TRUE;
  case WAYTATOR_TOOL_CIRCLE:
    waytator_video_reach_add_ellipse(reach, &box);
    if (stroke->fill_a > 0.0)
      waytator_video_reach_add_rows(reach, &box, picture, TRUE);
    return TRUE;
  default:
    //a line, or one drawn by hand. a single point is a line of no length
    for (guint i = 0; i < stroke->points->len; i++) {
      const WaytatorPoint *point = &g_array_index(stroke->points, WaytatorPoint, i);
      const WaytatorPoint *previous = &g_array_index(stroke->points, WaytatorPoint, i > 0 ? i - 1 : 0);

      if (i > 0 || stroke->points->len == 1)
        waytator_video_reach_add_line(reach, previous->x, previous->y, point->x, point->y);
    }
    return TRUE;
  }
}

//how long a piece of it has to be in the picture along one side
static double
waytator_video_reach_get_length(double grip,
                                double low,
                                double high,
                                double picture_low,
                                double picture_high)
{
  return MIN(MIN(grip, high - low), picture_high - picture_low);
}

//along one side of the picture: where a step has to end up for the piece about a point to be inside
static double
waytator_video_reach_hold_side(double step,
                               double point,
                               double low,
                               double high,
                               double picture_low,
                               double picture_high,
                               double grip)
{
  const double length = waytator_video_reach_get_length(grip, low, high, picture_low, picture_high);
  //about the point, but never past the ends of the stroke
  const double from = CLAMP(point - length / 2.0, low, MAX(high - length, low));

  return CLAMP(step, picture_low - from, picture_high - length - from);
}

//the step nearest to one that has the piece about a point of a line in the picture. gives how far off that is
static double
waytator_video_reach_hold_at(const WaytatorVideoReachStroke *reach,
                             const WaytatorVideoReachLine   *line,
                             double                          along,
                             const WaytatorVideoReachBox    *picture,
                             double                          dx,
                             double                          dy,
                             double                         *held_x,
                             double                         *held_y)
{
  *held_x = waytator_video_reach_hold_side(dx,
                                           line->from_x + (line->to_x - line->from_x) * along,
                                           reach->box.left,
                                           reach->box.right,
                                           picture->left,
                                           picture->right,
                                           reach->grip);
  *held_y = waytator_video_reach_hold_side(dy,
                                           line->from_y + (line->to_y - line->from_y) * along,
                                           reach->box.top,
                                           reach->box.bottom,
                                           picture->top,
                                           picture->bottom,
                                           reach->grip);
  return hypot(*held_x - dx, *held_y - dy);
}

//where along a line, from 0 to 1, the piece about a point stops at an end of the stroke's box, in order, with both ends of
//the line. between two of these how far off the step is only goes down and then up again.
//of a stroke that is one line only the part counts where it stops at neither end of the box. near the ends it would stop
//along one side of the picture before it does along the other, and a slanted line going along the edge of the picture hop
static void
waytator_video_reach_get_bends(const WaytatorVideoReachStroke *reach,
                               const WaytatorVideoReachLine   *line,
                               const WaytatorVideoReachBox    *picture,
                               double                          bends[WAYTATOR_VIDEO_REACH_BENDS])
{
  const WaytatorVideoReachBox *box = &reach->box;
  const double half_x = waytator_video_reach_get_length(reach->grip, box->left, box->right, picture->left, picture->right)
                      / 2.0;
  const double half_y = waytator_video_reach_get_length(reach->grip, box->top, box->bottom, picture->top, picture->bottom)
                      / 2.0;
  const double starts[2] = { line->from_x, line->from_y };
  const double steps[2] = { line->to_x - line->from_x, line->to_y - line->from_y };
  const double stops[2][2] = {
    { box->left + half_x, box->right - half_x },
    { box->top + half_y, box->bottom - half_y },
  };
  double first = 0.0;
  double last = 1.0;
  int n = 1;

  for (int side = 0; side < 2; side++) {
    double low;
    double high;

    //straight along the other side, or no longer than what has to be in the picture: it stops nowhere, or everywhere
    if (fabs(steps[side]) < WAYTATOR_VIDEO_REACH_SLACK || stops[side][1] - stops[side][0] < WAYTATOR_VIDEO_REACH_SLACK) {
      low = 0.0;
      high = 1.0;
    } else {
      const double one = CLAMP((stops[side][0] - starts[side]) / steps[side], 0.0, 1.0);
      const double other = CLAMP((stops[side][1] - starts[side]) / steps[side], 0.0, 1.0);

      low = MIN(one, other);
      high = MAX(one, other);
    }
    first = MAX(first, low);
    last = MIN(last, high);
    bends[n++] = low;
    bends[n++] = high;
  }
  if (reach->lines->len > 1 || first > last) {
    first = 0.0;
    last = 1.0;
  }
  bends[0] = first;
  bends[n] = last;
  for (int i = 1; i < n; i++) {
    const double bend = CLAMP(bends[i], first, last);
    int at = i;

    for (; at > 1 && bends[at - 1] > bend; at--)
      bends[at] = bends[at - 1];
    bends[at] = bend;
  }
}

//the same for a whole stroke
static double
waytator_video_reach_hold_stroke(const WaytatorVideoReachStroke *reach,
                                 const WaytatorVideoReachBox    *picture,
                                 double                         *dx,
                                 double                         *dy)
{
  const double step_x = *dx;
  const double step_y = *dy;
  double nearest = G_MAXDOUBLE;
  double held_x;
  double held_y;

  //at the bends first, which as good as always finds that nothing holds it, and else says how near it can get at least
  for (guint i = 0; i < reach->lines->len; i++) {
    const WaytatorVideoReachLine *line = &g_array_index(reach->lines, WaytatorVideoReachLine, i);
    double bends[WAYTATOR_VIDEO_REACH_BENDS];

    waytator_video_reach_get_bends(reach, line, picture, bends);
    for (int bend = 0; bend < WAYTATOR_VIDEO_REACH_BENDS; bend++) {
      const double off = waytator_video_reach_hold_at(reach, line, bends[bend], picture, step_x, step_y, &held_x, &held_y);

      if (off < nearest) {
        nearest = off;
        *dx = held_x;
        *dy = held_y;
      }
      if (off == 0.0)
        return 0.0;
    }
  }

  //then between two of them, but only where that can get nearer: along the line the step changes by no more than the way
  for (guint i = 0; i < reach->lines->len; i++) {
    const WaytatorVideoReachLine *line = &g_array_index(reach->lines, WaytatorVideoReachLine, i);
    const double length = hypot(line->to_x - line->from_x, line->to_y - line->from_y);
    double bends[WAYTATOR_VIDEO_REACH_BENDS];

    waytator_video_reach_get_bends(reach, line, picture, bends);
    for (int bend = 1; bend < WAYTATOR_VIDEO_REACH_BENDS; bend++) {
      double low = bends[bend - 1];
      double high = bends[bend];
      double off;

      if (low == high
          || waytator_video_reach_hold_at(reach, line, low, picture, step_x, step_y, &held_x, &held_y)
               - (high - low) * length >= nearest)
        continue;

      for (int j = 0; j < WAYTATOR_VIDEO_REACH_THIRDS; j++) {
        const double first = low + (high - low) / 3.0;
        const double second = high - (high - low) / 3.0;

        if (waytator_video_reach_hold_at(reach, line, first, picture, step_x, step_y, &held_x, &held_y)
            <= waytator_video_reach_hold_at(reach, line, second, picture, step_x, step_y, &held_x, &held_y))
          high = second;
        else
          low = first;
      }
      off = waytator_video_reach_hold_at(reach, line, (low + high) / 2.0, picture, step_x, step_y, &held_x, &held_y);
      if (off < nearest) {
        nearest = off;
        *dx = held_x;
        *dy = held_y;
      }
    }
  }

  //as good as there, so a step that was held to where it is stays put when it is held again
  if (nearest <= WAYTATOR_VIDEO_REACH_SLACK) {
    *dx = step_x;
    *dy = step_y;
    return 0.0;
  }
  return nearest;
}

static gboolean
waytator_video_reach_does_for_all(const GArray                *reaches,
                                  const WaytatorVideoReachBox *picture,
                                  double                       dx,
                                  double                       dy)
{
  for (guint i = 0; i < reaches->len; i++) {
    double held_x = dx;
    double held_y = dy;

    if (waytator_video_reach_hold_stroke(&g_array_index(reaches, WaytatorVideoReachStroke, i),
                                         picture,
                                         &held_x,
                                         &held_y) > 0.0)
      return FALSE;
  }
  return TRUE;
}

//what is left of a step by rounding is none, or pushing something against an edge again would count as moving it
static void
waytator_video_reach_settle_step(double *dx,
                                 double *dy)
{
  if (hypot(*dx, *dy) <= WAYTATOR_VIDEO_REACH_SLACK) {
    *dx = 0.0;
    *dy = 0.0;
  }
}

gboolean
waytator_video_reach_hold_step(const WaytatorVideoPlace    *place,
                               const WaytatorStroke *const *strokes,
                               guint                        n_strokes,
                               double                      *dx,
                               double                      *dy)
{
  g_autoptr(GArray) reaches = g_array_new(FALSE, FALSE, sizeof(WaytatorVideoReachStroke));
  const WaytatorVideoReachBox picture = waytator_video_reach_get_picture(place);
  double x = *dx;
  double y = *dy;

  g_array_set_clear_func(reaches, waytator_video_reach_stroke_clear);
  for (guint i = 0; i < n_strokes; i++) {
    WaytatorVideoReachStroke reach;

    if (waytator_video_reach_stroke_init(&reach, strokes[i], place, &picture, TRUE))
      g_array_append_val(reaches, reach);
  }

  //what holds one stroke can take another one out again, so round they go until nothing does. as good as always that is
  //the second time
  for (int round = 0; round < WAYTATOR_VIDEO_REACH_ROUNDS; round++) {
    gboolean held = FALSE;

    for (guint i = 0; i < reaches->len; i++)
      held |= waytator_video_reach_hold_stroke(&g_array_index(reaches, WaytatorVideoReachStroke, i), &picture, &x, &y) > 0.0;
    if (!held) {
      *dx = x;
      *dy = y;
      waytator_video_reach_settle_step(dx, dy);
      return TRUE;
    }
  }

  //slanted lines can pass a step back and forth between them. from where they are, as far that way as does for all
  if (waytator_video_reach_does_for_all(reaches, &picture, 0.0, 0.0)) {
    double low = 0.0;
    double high = 1.0;

    for (int i = 0; i < 40; i++) {
      const double middle = (low + high) / 2.0;

      if (waytator_video_reach_does_for_all(reaches, &picture, *dx * middle, *dy * middle))
        low = middle;
      else
        high = middle;
    }
    *dx *= low;
    *dy *= low;
    waytator_video_reach_settle_step(dx, dy);
    return TRUE;
  }
  return FALSE;
}

gboolean
waytator_video_reach_bring_in(const WaytatorVideoPlace *place,
                              WaytatorStroke *const    *strokes,
                              guint                     n_strokes)
{
  gboolean moved = FALSE;
  double dx = 0.0;
  double dy = 0.0;

  if (waytator_video_reach_hold_step(place, (const WaytatorStroke *const *) strokes, n_strokes, &dx, &dy)) {
    if (dx == 0.0 && dy == 0.0)
      return FALSE;
    for (guint i = 0; i < n_strokes; i++)
      waytator_stroke_move(strokes[i], dx, dy);
    return TRUE;
  }

  for (guint i = 0; i < n_strokes; i++) {
    const WaytatorStroke *stroke = strokes[i];

    dx = 0.0;
    dy = 0.0;
    waytator_video_reach_hold_step(place, &stroke, 1, &dx, &dy);
    if (dx == 0.0 && dy == 0.0)
      continue;
    waytator_stroke_move(strokes[i], dx, dy);
    moved = TRUE;
  }
  return moved;
}

gboolean
waytator_video_reach_shows(const WaytatorVideoPlace *place,
                           const WaytatorStroke     *stroke)
{
  const WaytatorVideoReachBox picture = waytator_video_reach_get_picture(place);
  WaytatorVideoReachStroke reach;
  //half of a line is either side of where it goes, and a box ends where it ends
  const double outline = stroke->tool == WAYTATOR_TOOL_TEXT
                         || stroke->tool == WAYTATOR_TOOL_KEYS
                         || stroke->tool == WAYTATOR_TOOL_BLUR
                       ? 0.0
                       : stroke->width / 2.0;
  gboolean shows = FALSE;

  if (!waytator_video_reach_stroke_init(&reach, stroke, place, &picture, FALSE))
    return FALSE;

  for (guint i = 0; i < reach.lines->len && !shows; i++) {
    const WaytatorVideoReachLine *line = &g_array_index(reach.lines, WaytatorVideoReachLine, i);
    double from = 0.0;
    double to = 1.0;
    const double starts[2] = { line->from_x, line->from_y };
    const double steps[2] = { line->to_x - line->from_x, line->to_y - line->from_y };
    const double lows[2] = { picture.left - outline, picture.top - outline };
    const double highs[2] = { picture.right + outline, picture.bottom + outline };

    //what of the line is between the two sides, and then of that between top and bottom. just touching the edge is outside
    for (int side = 0; side < 2; side++) {
      if (fabs(steps[side]) < WAYTATOR_VIDEO_REACH_SLACK) {
        if (starts[side] <= lows[side] || starts[side] >= highs[side])
          to = -1.0;
        continue;
      }
      {
        const double first = (lows[side] - starts[side]) / steps[side];
        const double second = (highs[side] - starts[side]) / steps[side];

        from = MAX(from, MIN(first, second));
        to = MIN(to, MAX(first, second));
      }
    }
    shows = from < to;
  }
  waytator_video_reach_stroke_clear(&reach);
  return shows;
}
