#include "waytator-incoming.h"

void
waytator_incoming_free(WaytatorIncoming *incoming)
{
  if (incoming == NULL)
    return;

  g_slist_free_full(incoming->files, g_object_unref);
  g_clear_object(&incoming->texture);
  g_free(incoming);
}

GdkContentFormats *
waytator_incoming_formats(void)
{
  GdkContentFormatsBuilder *builder = gdk_content_formats_builder_new();

  gdk_content_formats_builder_add_gtype(builder, GDK_TYPE_FILE_LIST);
  gdk_content_formats_builder_add_gtype(builder, GDK_TYPE_TEXTURE);
  //a drop only names mime types, so these are what it is matched against
  return gdk_content_formats_union_deserialize_mime_types(gdk_content_formats_builder_free_to_formats(builder));
}

//a drop and the clipboard read the same way, through their own functions
static void
waytator_incoming_read_value(GTask              *task,
                             GType               type,
                             GAsyncReadyCallback callback)
{
  GObject *source = g_task_get_source_object(task);

  if (GDK_IS_DROP(source))
    gdk_drop_read_value_async(GDK_DROP(source), type, G_PRIORITY_DEFAULT, NULL, callback, task);
  else
    gdk_clipboard_read_value_async(GDK_CLIPBOARD(source), type, G_PRIORITY_DEFAULT, NULL, callback, task);
}

static const GValue *
waytator_incoming_read_value_finish(GObject      *source,
                                    GAsyncResult *result,
                                    GError      **error)
{
  if (GDK_IS_DROP(source))
    return gdk_drop_read_value_finish(GDK_DROP(source), result, error);

  return gdk_clipboard_read_value_finish(GDK_CLIPBOARD(source), result, error);
}

static void
waytator_incoming_return_nothing(GTask *task)
{
  g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "There is no image or video to open");
}

static void
waytator_incoming_texture_read(GObject      *source,
                               GAsyncResult *result,
                               gpointer      user_data)
{
  g_autoptr(GTask) task = user_data;
  g_autoptr(GError) error = NULL;
  const GValue *value = waytator_incoming_read_value_finish(source, result, &error);
  WaytatorIncoming *incoming;

  if (value == NULL) {
    g_task_return_error(task, g_steal_pointer(&error));
    return;
  }

  incoming = g_new0(WaytatorIncoming, 1);
  incoming->texture = g_value_dup_object(value);
  g_task_return_pointer(task, incoming, (GDestroyNotify) waytator_incoming_free);
}

//the files on this machine, in their order, each with a ref of its own. the rest, web addresses and network
//shares, would be fetched while the window waits, opening a file is done in one go
static GSList *
waytator_incoming_native_files(GSList *files)
{
  GSList *native = NULL;

  for (GSList *link = files; link != NULL; link = link->next) {
    if (g_file_is_native(link->data))
      native = g_slist_prepend(native, g_object_ref(link->data));
  }

  return g_slist_reverse(native);
}

static void
waytator_incoming_files_read(GObject      *source,
                             GAsyncResult *result,
                             gpointer      user_data)
{
  g_autoptr(GTask) task = user_data;
  g_autoptr(GError) error = NULL;
  const GValue *value = waytator_incoming_read_value_finish(source, result, &error);
  const gboolean has_texture = GPOINTER_TO_INT(g_task_get_task_data(task));
  GSList *files = value != NULL ? gdk_file_list_get_files(g_value_get_boxed(value)) : NULL;
  GSList *native = waytator_incoming_native_files(files);
  const gboolean all_native = g_slist_length(native) == g_slist_length(files);

  g_slist_free(files);
  //a picture dragged out of a browser comes with its web address as the file, the picture itself opens instead
  if (native != NULL && (all_native || !has_texture)) {
    WaytatorIncoming *incoming = g_new0(WaytatorIncoming, 1);

    incoming->files = native;
    g_task_return_pointer(task, incoming, (GDestroyNotify) waytator_incoming_free);
    return;
  }

  g_slist_free_full(native, g_object_unref);
  if (has_texture)
    waytator_incoming_read_value(g_steal_pointer(&task), GDK_TYPE_TEXTURE, waytator_incoming_texture_read);
  else if (error != NULL)
    g_task_return_error(task, g_steal_pointer(&error));
  else
    waytator_incoming_return_nothing(task);
}

static void
waytator_incoming_read_async(GObject            *source,
                             GdkContentFormats  *offered,
                             GAsyncReadyCallback callback,
                             gpointer            user_data)
{
  GTask *task = g_task_new(source, NULL, callback, user_data);
  //what is offered can be just mime types, these say which of them GTK can turn into files or a picture
  g_autoptr(GdkContentFormats) formats = gdk_content_formats_union_deserialize_gtypes(gdk_content_formats_ref(offered));
  const gboolean has_files = gdk_content_formats_contain_gtype(formats, GDK_TYPE_FILE_LIST);
  const gboolean has_texture = gdk_content_formats_contain_gtype(formats, GDK_TYPE_TEXTURE);

  g_task_set_source_tag(task, waytator_incoming_read_async);
  g_task_set_task_data(task, GINT_TO_POINTER(has_texture), NULL);

  //files first, they keep their name and folder, and can be videos
  if (has_files) {
    waytator_incoming_read_value(task, GDK_TYPE_FILE_LIST, waytator_incoming_files_read);
  } else if (has_texture) {
    waytator_incoming_read_value(task, GDK_TYPE_TEXTURE, waytator_incoming_texture_read);
  } else {
    waytator_incoming_return_nothing(task);
    g_object_unref(task);
  }
}

void
waytator_incoming_read_drop_async(GdkDrop            *drop,
                                  GAsyncReadyCallback callback,
                                  gpointer            user_data)
{
  g_return_if_fail(GDK_IS_DROP(drop));

  waytator_incoming_read_async(G_OBJECT(drop), gdk_drop_get_formats(drop), callback, user_data);
}

void
waytator_incoming_read_clipboard_async(GdkClipboard       *clipboard,
                                       GAsyncReadyCallback callback,
                                       gpointer            user_data)
{
  g_return_if_fail(GDK_IS_CLIPBOARD(clipboard));

  waytator_incoming_read_async(G_OBJECT(clipboard), gdk_clipboard_get_formats(clipboard), callback, user_data);
}

WaytatorIncoming *
waytator_incoming_read_finish(GAsyncResult *result,
                              GError      **error)
{
  //its source is the drop or the clipboard it was read from
  g_return_val_if_fail(G_IS_TASK(result), NULL);
  g_return_val_if_fail(g_task_get_source_tag(G_TASK(result)) == waytator_incoming_read_async, NULL);

  return g_task_propagate_pointer(G_TASK(result), error);
}
