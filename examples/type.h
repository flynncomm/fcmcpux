#ifndef FCM_TYPE_H
#define FCM_TYPE_H

#include "fcmcpux_raylib.h"
#include "fcmcpux_terminal.h"
#include <raylib.h>

/* Device pixels per glyph at 2x, matching the reference's 15px Tron grid. */
enum { CELL_W = 17, CELL_H = 42, SCALE = 2 };
typedef struct Type Type;
typedef struct { Type *type; const FcmTermView *view; } Painter;

Type *type_create(void);
void type_destroy(Type *type);
uint64_t type_uploads(const Type *type);
void paint_cells(void *user, FcmRect area, const uint32_t *ids, int count);
float label_width(Type *type, const char *s, float size);
void label(Type *type, const char *s, float x, float y, float size, Color color);
/* Shape a filename or action caption and truncate at the available width. */
void shaped_label(Type *type, const char *text, float x, float y, float width,
                  float size, Color color, bool centered);
void file_detail(Type *type, const char *text, int x, int y, int width, double elapsed, Color color);

#endif
