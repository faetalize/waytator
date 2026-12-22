#include "waytator-key-hint.h"

#include <math.h>

//drawn into a picture of its own rather than as text, as GTK loses the top strokes of text this small: its GL
//and Vulkan renderers draw them faint, and its cairo one cuts them off inside a rounded clip such as the window's
//corners, so a T read as an I. Pango draws the picture whole, and GTK draws a picture as it is
G_DECLARE_FINAL_TYPE(WaytatorKeyHint, waytator_key_hint, WAYTATOR, KEY_HINT, GtkWidget)

struct _WaytatorKeyHint {
  GtkWidget parent_instance;

  char *text;
  //the picture last drawn, and what it was drawn from, so a redraw with nothing changed reuses it
  GdkTexture *texture;
  char *drawn_for;
  graphene_rect_t texture_bounds;
};

G_DEFINE_FINAL_TYPE(WaytatorKeyHint, waytator_key_hint, GTK_TYPE_WIDGET)

//the screen's own scale, fractional ones included, so the picture is as sharp as text would be
static double
waytator_key_hint_get_scale(WaytatorKeyHint *self)
{
  GtkNative *native = gtk_widget_get_native(GTK_WIDGET(self));
  GdkSurface *surface = native != NULL ? gtk_native_get_surface(native) : NULL;

  return surface != NULL ? gdk_surface_get_scale(surface) : gtk_widget_get_scale_factor(GTK_WIDGET(self));
}

static void
waytator_key_hint_measure(GtkWidget     *widget,
                          GtkOrientation orientation,
                          int            for_size,
                          int           *minimum,
                          int           *natural,
                          int           *minimum_baseline,
                          int           *natural_baseline)
{
  WaytatorKeyHint *self = WAYTATOR_KEY_HINT(widget);
  g_autoptr(PangoLayout) layout = gtk_widget_create_pango_layout(widget, self->text);
  PangoRectangle logical;

  (void) for_size;
  (void) minimum_baseline;
  (void) natural_baseline;

  //the room a label with the same text would take, so the hint sits like one
  pango_layout_get_pixel_extents(layout, NULL, &logical);
  *minimum = *natural = orientation == GTK_ORIENTATION_HORIZONTAL ? logical.width : logical.height;
}

static void
waytator_key_hint_snapshot(GtkWidget   *widget,
                           GtkSnapshot *snapshot)
{
  WaytatorKeyHint *self = WAYTATOR_KEY_HINT(widget);
  g_autoptr(PangoLayout) layout = NULL;
  g_autofree char *font = NULL;
  g_autofree char *drawn_for = NULL;
  g_autoptr(GBytes) bytes = NULL;
  const double scale = waytator_key_hint_get_scale(self);
  PangoRectangle ink;
  PangoRectangle logical;
  cairo_surface_t *surface;
  cairo_t *cr;
  GdkRGBA color;
  double room;
  double left;
  double top;
  int width;
  int height;

  if (self->text == NULL || *self->text == '\0')
    return;

  layout = gtk_widget_create_pango_layout(widget, self->text);
  gtk_widget_get_color(widget, &color);
  font = pango_font_description_to_string(pango_context_get_font_description(pango_layout_get_context(layout)));
  drawn_for = g_strdup_printf("%s\n%s\n%g\n%g %g %g %g", self->text, font, scale, color.red, color.green, color.blue, color.alpha);

  if (self->texture == NULL || g_strcmp0(drawn_for, self->drawn_for) != 0) {
    pango_layout_get_pixel_extents(layout, &ink, &logical);
    //what the glyphs say they cover is no promise at small sizes, so the picture runs well past it all round
    room = MAX(2.0, logical.height / 4.0);
    //on whole pixels of the screen, so the picture lands on them as text would
    left = floor((MIN(ink.x, logical.x) - room) * scale) / scale;
    top = floor((MIN(ink.y, logical.y) - room) * scale) / scale;
    width = (int) ceil((MAX(ink.x + ink.width, logical.x + logical.width) + room - left) * scale);
    height = (int) ceil((MAX(ink.y + ink.height, logical.y + logical.height) + room - top) * scale);

    surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    cairo_surface_set_device_scale(surface, scale, scale);
    cr = cairo_create(surface);
    cairo_translate(cr, -left, -top);
    gdk_cairo_set_source_rgba(cr, &color);
    pango_cairo_show_layout(cr, layout);
    cairo_destroy(cr);
    cairo_surface_flush(surface);

    bytes = g_bytes_new_with_free_func(cairo_image_surface_get_data(surface),
                                       (gsize) cairo_image_surface_get_stride(surface) * height,
                                       (GDestroyNotify) cairo_surface_destroy,
                                       surface);
    g_clear_object(&self->texture);
    //GDK_MEMORY_DEFAULT is laid out as cairo's ARGB32
    self->texture = gdk_memory_texture_new(width,
                                           height,
                                           GDK_MEMORY_DEFAULT,
                                           bytes,
                                           cairo_image_surface_get_stride(surface));
    graphene_rect_init(&self->texture_bounds, left, top, width / scale, height / scale);
    g_free(self->drawn_for);
    self->drawn_for = g_steal_pointer(&drawn_for);
  }

  gtk_snapshot_append_texture(snapshot, self->texture, &self->texture_bounds);
}

static void
waytator_key_hint_finalize(GObject *object)
{
  WaytatorKeyHint *self = WAYTATOR_KEY_HINT(object);

  g_free(self->text);
  g_free(self->drawn_for);
  g_clear_object(&self->texture);

  G_OBJECT_CLASS(waytator_key_hint_parent_class)->finalize(object);
}

static void
waytator_key_hint_class_init(WaytatorKeyHintClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS(klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);

  object_class->finalize = waytator_key_hint_finalize;
  widget_class->measure = waytator_key_hint_measure;
  widget_class->snapshot = waytator_key_hint_snapshot;
  //styled as a label, it takes the label rules a theme has for its font
  gtk_widget_class_set_css_name(widget_class, "label");
  //the button's tooltip already says which key it is
  gtk_widget_class_set_accessible_role(widget_class, GTK_ACCESSIBLE_ROLE_PRESENTATION);
}

static void
waytator_key_hint_init(WaytatorKeyHint *self)
{
  gtk_widget_add_css_class(GTK_WIDGET(self), "tool-shortcut-hint");
}

GtkWidget *
waytator_key_hint_new(void)
{
  return g_object_new(waytator_key_hint_get_type(), NULL);
}

void
waytator_key_hint_set_text(GtkWidget  *hint,
                           const char *text)
{
  WaytatorKeyHint *self = WAYTATOR_KEY_HINT(hint);

  if (g_strcmp0(self->text, text) == 0)
    return;

  g_free(self->text);
  self->text = g_strdup(text);
  gtk_widget_queue_resize(hint);
}

GtkWidget *
waytator_key_hint_wrap(GtkWidget  *child,
                       GtkWidget **hint)
{
  GtkWidget *overlay = gtk_overlay_new();

  *hint = waytator_key_hint_new();
  gtk_widget_set_halign(*hint, GTK_ALIGN_END);
  gtk_widget_set_valign(*hint, GTK_ALIGN_END);
  gtk_widget_set_can_target(*hint, FALSE);
  gtk_overlay_set_child(GTK_OVERLAY(overlay), child);
  gtk_overlay_add_overlay(GTK_OVERLAY(overlay), *hint);
  return overlay;
}
