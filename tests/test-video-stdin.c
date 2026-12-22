//what a piped stream's first bytes say about whether it opens as a video
#include <gio/gio.h>

#include "waytator-video-editor.h"

//an EBML header, the start of every Matroska and WebM file, naming its doc type
static GBytes *
waytator_test_ebml_head(const char *doc_type)
{
  static const guchar version[] = {
    0x42, 0x86, 0x81, 0x01, //EBMLVersion 1
    0x42, 0xf7, 0x81, 0x01, //EBMLReadVersion 1
    0x42, 0xf2, 0x81, 0x04, //EBMLMaxIDLength 4
    0x42, 0xf3, 0x81, 0x08, //EBMLMaxSizeLength 8
  };
  static const guchar doc_version[] = {
    0x42, 0x87, 0x81, 0x04, //DocTypeVersion 4
    0x42, 0x85, 0x81, 0x02, //DocTypeReadVersion 2
  };
  gsize doc_type_len = strlen(doc_type);
  GByteArray *head = g_byte_array_new();
  guchar doc_type_id[] = {0x42, 0x82, 0x80 | doc_type_len};
  guchar magic[] = {0x1a, 0x45, 0xdf, 0xa3, 0x80 | (sizeof version + sizeof doc_type_id + doc_type_len + sizeof doc_version)};

  g_byte_array_append(head, magic, sizeof magic);
  g_byte_array_append(head, version, sizeof version);
  g_byte_array_append(head, doc_type_id, sizeof doc_type_id);
  g_byte_array_append(head, (const guchar *) doc_type, doc_type_len);
  g_byte_array_append(head, doc_version, sizeof doc_version);
  return g_byte_array_free_to_bytes(head);
}

static void
waytator_test_matroska_is_video(void)
{
  g_autoptr(GBytes) head = waytator_test_ebml_head("matroska");

  g_assert_true(waytator_video_editor_handles_data(head));
}

static void
waytator_test_webm_is_video(void)
{
  g_autoptr(GBytes) head = waytator_test_ebml_head("webm");

  g_assert_true(waytator_video_editor_handles_data(head));
}

static void
waytator_test_png_is_not_video(void)
{
  static const guchar png[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0, 0, 0, 0x0d, 'I', 'H', 'D', 'R'};
  g_autoptr(GBytes) head = g_bytes_new_static(png, sizeof png);

  g_assert_false(waytator_video_editor_handles_data(head));
}

int
main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/video-stdin/matroska-is-video", waytator_test_matroska_is_video);
  g_test_add_func("/video-stdin/webm-is-video", waytator_test_webm_is_video);
  g_test_add_func("/video-stdin/png-is-not-video", waytator_test_png_is_not_video);
  return g_test_run();
}
