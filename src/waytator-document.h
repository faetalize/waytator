#pragma once

#include "waytator-types.h"

typedef struct _WaytatorDocument WaytatorDocument;
typedef struct _WaytatorDocumentSnapshot WaytatorDocumentSnapshot;

WaytatorDocument *waytator_document_new(void);
void waytator_document_free(WaytatorDocument *document);

GPtrArray *waytator_document_get_strokes(WaytatorDocument *document);
gboolean waytator_document_get_image(WaytatorDocument *document,
                                     GBytes          **pixels,
                                     int              *width,
                                     int              *height,
                                     gsize            *stride);
void waytator_document_set_image(WaytatorDocument *document,
                                 GBytes           *pixels,
                                 int               width,
                                 int               height,
                                 gsize             stride);
gboolean waytator_document_has_unsaved_changes(WaytatorDocument *document);
void waytator_document_mark_saved(WaytatorDocument *document);
//what a save is about to write, taken when it starts since the document can still be drawn on while the file is
//written. each save keeps its own and hands it to finish_save, so one that ends can't take another's for its own
WaytatorDocumentSnapshot *waytator_document_begin_save(WaytatorDocument *document);
//takes the snapshot over. it only becomes the saved state once the file is written, saved being TRUE
void waytator_document_finish_save(WaytatorDocument         *document,
                                   WaytatorDocumentSnapshot *written,
                                   gboolean                  saved);
//what auto-copy goes by: whether the picture differs from the last one put on the clipboard, or from the saved one
//before anything was copied
gboolean waytator_document_changed_since_copy(WaytatorDocument *document);
//taken when a copy starts, it copies the document as it is then
void waytator_document_mark_copied(WaytatorDocument *document);
//a copy that failed left the clipboard as it was
void waytator_document_forget_copy(WaytatorDocument *document);

gboolean waytator_document_can_undo(WaytatorDocument *document);
gboolean waytator_document_can_redo(WaytatorDocument *document);
#ifdef WAYTATOR_ENABLE_TEST_REPORT
void waytator_document_get_history_depth(WaytatorDocument *document,
                                         guint            *undo,
                                         guint            *redo);
#endif
void waytator_document_record_undo_step(WaytatorDocument *document);
//takes back the step recorded last and what was done since, as if neither had happened: what could be redone before
//it can be again
GPtrArray *waytator_document_discard_undo_step(WaytatorDocument *document);
GPtrArray *waytator_document_undo(WaytatorDocument *document);
GPtrArray *waytator_document_redo(WaytatorDocument *document);
void waytator_document_clear_history(WaytatorDocument *document);

void waytator_document_set_strokes(WaytatorDocument *document,
                                   GPtrArray        *strokes);
void waytator_document_clear_annotations(WaytatorDocument *document);
