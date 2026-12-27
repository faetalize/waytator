#include "waytator-keycaps.h"

#include <math.h>
#include <pango/pangocairo.h>
#include <string.h>

#include "waytator-keys.h"

//everything below is in sizes of the letters, so caps look the same at every size
#define FACE_HEIGHT 1.66
//how far the cap's lower edge shows under its face
#define EDGE_HEIGHT 0.15
//and how much of its upper one catches the light
#define RIM_HEIGHT 0.035
#define CAP_HEIGHT (FACE_HEIGHT + EDGE_HEIGHT)
//a cap with a single letter is about as wide as it is tall
#define CAP_MIN_WIDTH 1.74
#define CAP_RADIUS 0.36
//either side of a word
#define CAP_PADDING 0.48

//around the caps
#define PLATE_PADDING 0.34
#define PLATE_RADIUS (CAP_RADIUS + PLATE_PADDING * 0.8)

//the plus between two caps, and the room either side of it
#define PLUS_SIZE 0.36
#define PLUS_WIDTH 0.105
#define PLUS_GAP 0.24
//between a shortcut and the one pressed after it
#define SEQUENCE_GAP 1.0

//between the caps and the label, and between the label and the end of the plate. letters need more room than a cap, which
//follows the corners of the plate
#define LABEL_GAP 0.76
#define LABEL_END 0.8

#define ICON_WIDTH 0.125
//between a word and the symbol after it
#define ICON_GAP 0.3

//letters are measured at this size and scaled from there. it is well above any rounding in Pango's units
#define FONT_SIZE 100.0

//symbols are drawn rather than typed: few fonts have them, and the ones that do have them in another weight and height
typedef enum {
  WAYTATOR_KEYCAP_ICON_NONE,
  WAYTATOR_KEYCAP_ICON_UP,
  WAYTATOR_KEYCAP_ICON_DOWN,
  WAYTATOR_KEYCAP_ICON_LEFT,
  WAYTATOR_KEYCAP_ICON_RIGHT,
  WAYTATOR_KEYCAP_ICON_ENTER,
  WAYTATOR_KEYCAP_ICON_TAB,
  WAYTATOR_KEYCAP_ICON_BACKSPACE,
} WaytatorKeycapIcon;

static const struct {
  const char *name;
  WaytatorKeycapIcon icon;
  double width;
  //whether the key's name goes in front of it
  gboolean with_name;
} keycap_icons[] = {
  { "Up", WAYTATOR_KEYCAP_ICON_UP, 0.62, FALSE },
  { "Down", WAYTATOR_KEYCAP_ICON_DOWN, 0.62, FALSE },
  { "Left", WAYTATOR_KEYCAP_ICON_LEFT, 0.8, FALSE },
  { "Right", WAYTATOR_KEYCAP_ICON_RIGHT, 0.8, FALSE },
  { "Enter", WAYTATOR_KEYCAP_ICON_ENTER, 0.72, TRUE },
  { "Tab", WAYTATOR_KEYCAP_ICON_TAB, 0.76, TRUE },
  { "Backspace", WAYTATOR_KEYCAP_ICON_BACKSPACE, 1.0, TRUE },
};

typedef struct {
  double r;
  double g;
  double b;
} WaytatorKeycapColor;

typedef struct {
  //its left edge from the middle of all the caps
  double x;
  double width;
  //what is on it: letters, a symbol or both, next to each other in the middle
  PangoLayout *letters;
  //the ink of the letters
  double letters_left;
  double letters_width;
  //how far they are moved down from the baseline the caps share
  double letters_drop;
  WaytatorKeycapIcon icon;
  double icon_width;
  //pressed together with the cap before it
  gboolean joined;
} WaytatorKeycap;

typedef struct {
  //WaytatorKeycap
  GArray *caps;
  //what the shortcut does, NULL when it doesn't say
  PangoLayout *label;
  //where its ink starts, from the middle like the caps, and how far that is into the layout
  double label_x;
  double label_left;
  //of the caps and the label, without the padding a plate has either side of its caps
  double width;
  //how tall a capital letter is
  double capital;
} WaytatorKeycapRow;

static void
waytator_keycap_clear(gpointer data)
{
  WaytatorKeycap *cap = data;

  g_clear_object(&cap->letters);
}

static void
waytator_keycap_row_clear(WaytatorKeycapRow *row)
{
  g_clear_pointer(&row->caps, g_array_unref);
  g_clear_object(&row->label);
}

G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC(WaytatorKeycapRow, waytator_keycap_row_clear)

static PangoLayout *
waytator_keycaps_letters_new(PangoContext *context,
                             const char   *text)
{
  PangoLayout *layout = pango_layout_new(context);

  pango_layout_set_single_paragraph_mode(layout, TRUE);
  pango_layout_set_text(layout, text, -1);
  return layout;
}

//a context for letters that are equally wide at every size, whatever they are drawn on. Pango keeps its fonts for each
//thread apart, so this is safe from any
static PangoContext *
waytator_keycaps_context_new(void)
{
  PangoContext *context = pango_font_map_create_context(pango_cairo_font_map_get_default());
  PangoFontDescription *font = pango_font_description_from_string("Sans Semi-Bold");
  cairo_font_options_t *options = cairo_font_options_create();

  cairo_font_options_set_hint_style(options, CAIRO_HINT_STYLE_NONE);
  cairo_font_options_set_hint_metrics(options, CAIRO_HINT_METRICS_OFF);
  cairo_font_options_set_antialias(options, CAIRO_ANTIALIAS_GRAY);
  pango_cairo_context_set_font_options(context, options);
  pango_context_set_round_glyph_positions(context, FALSE);
  pango_font_description_set_absolute_size(font, FONT_SIZE * PANGO_SCALE);
  pango_context_set_font_description(context, font);

  cairo_font_options_destroy(options);
  pango_font_description_free(font);
  return context;
}

static void
waytator_keycap_init(WaytatorKeycap    *cap,
                     PangoContext      *context,
                     double             capital,
                     const WaytatorKey *key)
{
  gboolean with_letters = TRUE;
  double inside = 0.0;

  *cap = (WaytatorKeycap) { .joined = key->joined };

  for (guint i = 0; i < G_N_ELEMENTS(keycap_icons); i++) {
    if (strcmp(keycap_icons[i].name, key->name) != 0)
      continue;

    cap->icon = keycap_icons[i].icon;
    cap->icon_width = keycap_icons[i].width;
    with_letters = keycap_icons[i].with_name;
    inside = cap->icon_width;
  }

  if (with_letters) {
    const char *label = waytator_key_get_label(key);
    PangoRectangle ink;

    cap->letters = waytator_keycaps_letters_new(context, label);
    pango_layout_get_extents(cap->letters, &ink, NULL);
    //by the ink, as the room a font leaves either side of a letter isn't even
    cap->letters_left = ink.x / FONT_SIZE / PANGO_SCALE;
    cap->letters_width = ink.width / FONT_SIZE / PANGO_SCALE;
    //a lone comma or accent would hang at the edge of its cap, so it comes half of the way to the middle. all the way, and
    //a comma looks like an apostrophe
    if (*g_utf8_next_char(label) == '\0' && !g_unichar_isalnum(g_utf8_get_char(label))) {
      const double ink_middle = (ink.y + ink.height / 2.0 - pango_layout_get_baseline(cap->letters))
                              / FONT_SIZE / PANGO_SCALE;

      cap->letters_drop = (-capital / 2.0 - ink_middle) / 2.0;
    }
    inside += cap->letters_width + (cap->icon != WAYTATOR_KEYCAP_ICON_NONE ? ICON_GAP : 0.0);
  }

  cap->width = MAX(CAP_MIN_WIDTH, inside + 2.0 * CAP_PADDING);
}

static void
waytator_keycap_row_add_label(WaytatorKeycapRow *row,
                              PangoContext      *context,
                              const char        *text)
{
  g_autoptr(PangoLayout) label = waytator_keycaps_letters_new(context, text);
  PangoFontDescription *font = pango_font_description_copy(pango_context_get_font_description(context));
  PangoRectangle ink;
  double gap = LABEL_GAP;

  //as bold as a caption
  pango_font_description_set_weight(font, PANGO_WEIGHT_BOLD);
  pango_layout_set_font_description(label, font);
  pango_font_description_free(font);

  pango_layout_get_extents(label, &ink, NULL);
  //nothing to see, like a joiner on its own
  if (ink.width <= 0)
    return;

  //any nearer to the last one pressed than that is to the others, and it would only seem to be about that one
  for (guint i = 1; i < row->caps->len; i++) {
    if (!g_array_index(row->caps, WaytatorKeycap, i).joined)
      gap = SEQUENCE_GAP;
  }

  row->label_x = row->width + gap;
  row->label_left = ink.x / FONT_SIZE / PANGO_SCALE;
  row->width = row->label_x + ink.width / FONT_SIZE / PANGO_SCALE + LABEL_END - PLATE_PADDING;
  row->label = g_steal_pointer(&label);
}

static gboolean
waytator_keycap_row_init(WaytatorKeycapRow    *row,
                         const WaytatorStroke *stroke)
{
  g_autofree char *label = NULL;
  g_autoptr(GArray) keys = waytator_keys_parse_with_label(stroke->text, &label);
  //the Pango of Debian 13 has no g_autoptr for it
  PangoContext *context;
  g_autoptr(PangoLayout) capital = NULL;
  PangoRectangle ink;

  *row = (WaytatorKeycapRow) { 0 };
  if (keys->len == 0 || stroke->points->len == 0)
    return FALSE;

  context = waytator_keycaps_context_new();
  capital = waytator_keycaps_letters_new(context, "H");
  pango_layout_get_extents(capital, &ink, NULL);
  row->capital = ink.height / FONT_SIZE / PANGO_SCALE;

  row->caps = g_array_sized_new(FALSE, FALSE, sizeof(WaytatorKeycap), keys->len);
  g_array_set_clear_func(row->caps, waytator_keycap_clear);
  for (guint i = 0; i < keys->len; i++) {
    WaytatorKeycap cap;

    waytator_keycap_init(&cap, context, row->capital, &g_array_index(keys, WaytatorKey, i));
    if (i > 0)
      row->width += cap.joined ? PLUS_SIZE + 2.0 * PLUS_GAP : SEQUENCE_GAP;
    cap.x = row->width;
    row->width += cap.width;
    g_array_append_val(row->caps, cap);
  }

  if (label != NULL)
    waytator_keycap_row_add_label(row, context, label);
  g_object_unref(context);

  for (guint i = 0; i < row->caps->len; i++)
    g_array_index(row->caps, WaytatorKeycap, i).x -= row->width / 2.0;
  row->label_x -= row->width / 2.0;
  return TRUE;
}

//how wide the rows of the texts measured last are, by the text, and -1 for one without keys. a width depends on nothing else
//but the fonts, takes a while to measure, and is asked for many times on every motion of the pointer
typedef struct {
  //of char to double
  GHashTable *by_text;
  //the fonts they were measured with
  guint fonts;
} WaytatorKeycapWidths;

#define MAX_WIDTHS 256

static void
waytator_keycap_widths_free(gpointer data)
{
  WaytatorKeycapWidths *widths = data;

  g_hash_table_unref(widths->by_text);
  g_free(widths);
}

//for each thread apart, like the fonts of Pango
static double
waytator_keycaps_get_width(const WaytatorStroke *stroke)
{
  static GPrivate kept = G_PRIVATE_INIT(waytator_keycap_widths_free);
  const guint fonts = pango_font_map_get_serial(pango_cairo_font_map_get_default());
  const char *text = stroke->text != NULL ? stroke->text : "";
  WaytatorKeycapWidths *widths = g_private_get(&kept);
  double *width;

  if (widths == NULL) {
    widths = g_new0(WaytatorKeycapWidths, 1);
    widths->by_text = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    g_private_set(&kept, widths);
  }
  if (widths->fonts != fonts || g_hash_table_size(widths->by_text) >= MAX_WIDTHS)
    g_hash_table_remove_all(widths->by_text);
  widths->fonts = fonts;

  width = g_hash_table_lookup(widths->by_text, text);
  if (width == NULL) {
    g_auto(WaytatorKeycapRow) row = { 0 };

    width = g_new(double, 1);
    *width = waytator_keycap_row_init(&row, stroke) ? row.width : -1.0;
    g_hash_table_insert(widths->by_text, g_strdup(text), width);
  }
  return *width;
}

gboolean
waytator_keycaps_get_bounds(const WaytatorStroke *stroke,
                            double               *left,
                            double               *top,
                            double               *right,
                            double               *bottom)
{
  const WaytatorPoint *point;
  double width;
  double half_width;
  double half_height;

  if (stroke->points->len == 0)
    return FALSE;
  width = waytator_keycaps_get_width(stroke);
  if (width < 0.0)
    return FALSE;

  point = &g_array_index(stroke->points, WaytatorPoint, 0);
  half_width = (width / 2.0 + PLATE_PADDING) * stroke->width;
  half_height = (CAP_HEIGHT / 2.0 + PLATE_PADDING) * stroke->width;
  *left = point->x - half_width;
  *top = point->y - half_height;
  *right = point->x + half_width;
  *bottom = point->y + half_height;
  return TRUE;
}

void
waytator_keycaps_add_rounded(cairo_t *cr,
                             double   x,
                             double   y,
                             double   width,
                             double   height,
                             double   radius)
{
  cairo_new_sub_path(cr);
  cairo_arc(cr, x + width - radius, y + radius, radius, -G_PI / 2.0, 0.0);
  cairo_arc(cr, x + width - radius, y + height - radius, radius, 0.0, G_PI / 2.0);
  cairo_arc(cr, x + radius, y + height - radius, radius, G_PI / 2.0, G_PI);
  cairo_arc(cr, x + radius, y + radius, radius, G_PI, 1.5 * G_PI);
  cairo_close_path(cr);
}

static WaytatorKeycapColor
waytator_keycap_color_lighten(WaytatorKeycapColor color,
                              double              amount)
{
  return (WaytatorKeycapColor) {
    color.r + (1.0 - color.r) * amount,
    color.g + (1.0 - color.g) * amount,
    color.b + (1.0 - color.b) * amount,
  };
}

//darker the way a colored thing is in the shade: a yellow goes golden, where scaling it alone would make it olive
static WaytatorKeycapColor
waytator_keycap_color_shade(WaytatorKeycapColor color,
                            double              amount)
{
  return (WaytatorKeycapColor) {
    amount * pow(color.r, 1.4),
    amount * pow(color.g, 1.4),
    amount * pow(color.b, 1.4),
  };
}

static double
waytator_keycap_color_luminance(WaytatorKeycapColor color)
{
  const double channels[] = { color.r, color.g, color.b };
  double linear[3];

  for (int i = 0; i < 3; i++)
    linear[i] = channels[i] <= 0.04045 ? channels[i] / 12.92 : pow((channels[i] + 0.055) / 1.055, 2.4);

  return 0.2126 * linear[0] + 0.7152 * linear[1] + 0.0722 * linear[2];
}

static void
waytator_keycaps_set_source(cairo_t            *cr,
                            WaytatorKeycapColor color)
{
  cairo_set_source_rgb(cr, color.r, color.g, color.b);
}

//around 0, 0, as wide as keycap_icons says
static void
waytator_keycaps_draw_icon(cairo_t           *cr,
                           WaytatorKeycapIcon icon,
                           double             width)
{
  const double half = (width - ICON_WIDTH) / 2.0;

  cairo_save(cr);
  cairo_set_line_width(cr, ICON_WIDTH);
  cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
  cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);

  switch (icon) {
  case WAYTATOR_KEYCAP_ICON_UP:
  case WAYTATOR_KEYCAP_ICON_DOWN:
  case WAYTATOR_KEYCAP_ICON_LEFT:
  case WAYTATOR_KEYCAP_ICON_RIGHT: {
    const double angle = icon == WAYTATOR_KEYCAP_ICON_RIGHT ? 0.0
                       : icon == WAYTATOR_KEYCAP_ICON_DOWN  ? G_PI / 2.0
                       : icon == WAYTATOR_KEYCAP_ICON_LEFT  ? G_PI
                                                            : -G_PI / 2.0;

    cairo_rotate(cr, angle);
    cairo_move_to(cr, -0.33, 0.0);
    cairo_line_to(cr, 0.33, 0.0);
    cairo_move_to(cr, 0.07, -0.26);
    cairo_line_to(cr, 0.33, 0.0);
    cairo_line_to(cr, 0.07, 0.26);
    break;
  }
  case WAYTATOR_KEYCAP_ICON_ENTER:
    cairo_move_to(cr, half, -0.29);
    cairo_line_to(cr, half, 0.0);
    cairo_curve_to(cr, half, 0.06, half - 0.04, 0.1, half - 0.1, 0.1);
    cairo_line_to(cr, -half, 0.1);
    cairo_move_to(cr, -half + 0.19, -0.09);
    cairo_line_to(cr, -half, 0.1);
    cairo_line_to(cr, -half + 0.19, 0.29);
    break;
  case WAYTATOR_KEYCAP_ICON_TAB:
    cairo_move_to(cr, -half, 0.0);
    cairo_line_to(cr, half - 0.17, 0.0);
    cairo_move_to(cr, half - 0.36, -0.19);
    cairo_line_to(cr, half - 0.17, 0.0);
    cairo_line_to(cr, half - 0.36, 0.19);
    cairo_move_to(cr, half, -0.27);
    cairo_line_to(cr, half, 0.27);
    break;
  case WAYTATOR_KEYCAP_ICON_BACKSPACE:
    cairo_move_to(cr, -half, 0.0);
    cairo_line_to(cr, -half + 0.25, -0.3);
    cairo_line_to(cr, half, -0.3);
    cairo_line_to(cr, half, 0.3);
    cairo_line_to(cr, -half + 0.25, 0.3);
    cairo_close_path(cr);
    cairo_stroke(cr);
    //thinner, or the cross fills up at small sizes
    cairo_set_line_width(cr, 0.1);
    cairo_move_to(cr, 0.0, -0.11);
    cairo_line_to(cr, 0.22, 0.11);
    cairo_move_to(cr, 0.22, -0.11);
    cairo_line_to(cr, 0.0, 0.11);
    break;
  case WAYTATOR_KEYCAP_ICON_NONE:
  default:
    break;
  }

  cairo_stroke(cr);
  cairo_restore(cr);
}

static void
waytator_keycaps_draw_letters(cairo_t     *cr,
                              PangoLayout *letters,
                              double       x,
                              double       baseline)
{
  cairo_save(cr);
  cairo_translate(cr, x, baseline);
  cairo_scale(cr, 1.0 / FONT_SIZE, 1.0 / FONT_SIZE);
  cairo_move_to(cr, 0.0, -(double) pango_layout_get_baseline(letters) / PANGO_SCALE);
  pango_cairo_show_layout(cr, letters);
  cairo_restore(cr);
}

static void
waytator_keycaps_draw_cap(cairo_t              *cr,
                          const WaytatorKeycap *cap,
                          double                top,
                          double                capital,
                          WaytatorKeycapColor   color)
{
  const double luminance = waytator_keycap_color_luminance(color);
  //black has no darker shade for the lower edge and white no lighter one for the upper, so both keep a little away from
  //the end
  const double white = pow(luminance, 8.0);
  const double level = 1.0 - 0.06 * white;
  const WaytatorKeycapColor face = waytator_keycap_color_lighten((WaytatorKeycapColor) { color.r * level,
                                                                                         color.g * level,
                                                                                         color.b * level },
                                                                 0.17 * pow(1.0 - luminance, 8.0));
  const WaytatorKeycapColor lit = waytator_keycap_color_lighten(face, 0.13 + 0.6 * white);
  const WaytatorKeycapColor rim = waytator_keycap_color_lighten(face, 0.34 + 0.66 * white);
  const WaytatorKeycapColor shade = waytator_keycap_color_shade(face, 0.74);
  const double middle = top + FACE_HEIGHT / 2.0;
  cairo_pattern_t *gradient;
  double inside = cap->icon_width;
  double x;

  //the shadow on the plate
  waytator_keycaps_add_rounded(cr, cap->x, top + 0.07, cap->width, CAP_HEIGHT, CAP_RADIUS);
  cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.3);
  cairo_fill(cr);

  //the whole cap, of which only the lower edge stays in sight
  waytator_keycaps_add_rounded(cr, cap->x, top, cap->width, CAP_HEIGHT, CAP_RADIUS);
  waytator_keycaps_set_source(cr, shade);
  cairo_fill(cr);

  //light on the upper rim, and the face just under it
  waytator_keycaps_add_rounded(cr, cap->x, top, cap->width, FACE_HEIGHT, CAP_RADIUS);
  waytator_keycaps_set_source(cr, rim);
  cairo_fill(cr);
  waytator_keycaps_add_rounded(cr, cap->x, top + RIM_HEIGHT, cap->width, FACE_HEIGHT - RIM_HEIGHT, CAP_RADIUS);
  gradient = cairo_pattern_create_linear(0.0, top, 0.0, top + FACE_HEIGHT);
  cairo_pattern_add_color_stop_rgb(gradient, 0.0, lit.r, lit.g, lit.b);
  cairo_pattern_add_color_stop_rgb(gradient, 1.0, face.r, face.g, face.b);
  cairo_set_source(cr, gradient);
  cairo_fill(cr);
  cairo_pattern_destroy(gradient);

  if (cap->letters != NULL)
    inside += cap->letters_width + (cap->icon != WAYTATOR_KEYCAP_ICON_NONE ? ICON_GAP : 0.0);
  x = cap->x + (cap->width - inside) / 2.0;

  if (luminance > 0.3)
    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.86);
  else
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);

  if (cap->letters != NULL) {
    waytator_keycaps_draw_letters(cr, cap->letters, x - cap->letters_left, middle + capital / 2.0 + cap->letters_drop);
    x += cap->letters_width + ICON_GAP;
  }
  if (cap->icon != WAYTATOR_KEYCAP_ICON_NONE) {
    cairo_save(cr);
    cairo_translate(cr, x + cap->icon_width / 2.0, middle);
    waytator_keycaps_draw_icon(cr, cap->icon, cap->icon_width);
    cairo_restore(cr);
  }
}

void
waytator_keycaps_render(cairo_t              *cr,
                        const WaytatorStroke *stroke)
{
  const WaytatorKeycapColor color = { stroke->r, stroke->g, stroke->b };
  const double top = -CAP_HEIGHT / 2.0;
  g_auto(WaytatorKeycapRow) row = { 0 };
  const WaytatorPoint *point;
  double plate_width;

  if (!waytator_keycap_row_init(&row, stroke))
    return;

  point = &g_array_index(stroke->points, WaytatorPoint, 0);
  plate_width = row.width + 2.0 * PLATE_PADDING;

  cairo_save(cr);
  cairo_translate(cr, point->x, point->y);
  cairo_scale(cr, stroke->width, stroke->width);
  cairo_new_path(cr);

  //see-through as one picture, or the parts of a cap would show through each other
  if (stroke->a < 1.0) {
    //only as big a picture as it takes, with room for the smooth edge of the plate
    cairo_rectangle(cr,
                    -plate_width / 2.0 - 0.1,
                    top - PLATE_PADDING - 0.1,
                    plate_width + 0.2,
                    CAP_HEIGHT + 2.0 * PLATE_PADDING + 0.2);
    cairo_clip(cr);
    cairo_push_group(cr);
  }

  waytator_keycaps_add_rounded(cr,
                               -plate_width / 2.0,
                               top - PLATE_PADDING,
                               plate_width,
                               CAP_HEIGHT + 2.0 * PLATE_PADDING,
                               PLATE_RADIUS);
  cairo_set_source_rgba(cr, 0.08, 0.08, 0.1, 0.78);
  cairo_fill(cr);

  for (guint i = 0; i < row.caps->len; i++) {
    const WaytatorKeycap *cap = &g_array_index(row.caps, WaytatorKeycap, i);

    if (cap->joined) {
      const double x = cap->x - PLUS_GAP - PLUS_SIZE / 2.0;
      const double y = top + FACE_HEIGHT / 2.0;
      const double half = (PLUS_SIZE - PLUS_WIDTH) / 2.0;

      cairo_move_to(cr, x - half, y);
      cairo_line_to(cr, x + half, y);
      cairo_move_to(cr, x, y - half);
      cairo_line_to(cr, x, y + half);
      cairo_set_line_width(cr, PLUS_WIDTH);
      cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
      cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.7);
      cairo_stroke(cr);
    }

    waytator_keycaps_draw_cap(cr, cap, top, row.capital, color);
  }

  if (row.label != NULL) {
    cairo_save(cr);
    //a script can stack its marks higher than the plate is, and nothing may be drawn outside of the box
    cairo_rectangle(cr, -plate_width / 2.0, top - PLATE_PADDING, plate_width, CAP_HEIGHT + 2.0 * PLATE_PADDING);
    cairo_clip(cr);
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    waytator_keycaps_draw_letters(cr,
                                  row.label,
                                  row.label_x - row.label_left,
                                  top + FACE_HEIGHT / 2.0 + row.capital / 2.0);
    cairo_restore(cr);
  }

  if (stroke->a < 1.0) {
    cairo_pop_group_to_source(cr);
    cairo_paint_with_alpha(cr, stroke->a);
  }

  cairo_restore(cr);
}
