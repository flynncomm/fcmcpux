#ifndef FCM_GRID_H
#define FCM_GRID_H

#include "type.h"

/* Both examples share these instruments. The display owns no terminal or PTY. */
typedef struct Grid Grid;
enum { GRID_TOWERS = 32 };
typedef struct {
    uint64_t value;
    uint32_t seed;
    bool partial, bytes;
    uint8_t address; /* 1..32, zero requests the default spacing */
} GridLot;
typedef struct {
    int cols, rows, painted, history, offset, pid;
    uint64_t received, sent;
    bool lab, smoke, alternate;
    const char *notice;
    bool warning;
} GridInfo;

static const Color ground = {5, 8, 13, 255}, ink = {205, 244, 252, 255};
static const Color cyan = {81, 230, 255, 255}, muted = {127, 173, 190, 255};
static const Color wire = {29, 72, 91, 255}, amber = {255, 171, 79, 255};

/* One Grid per window. It owns raylib's shape texture setting until
 * grid_destroy restores it. Destroy the Grid before closing the window. */
Grid *grid_create(Type *type);
void grid_destroy(Grid *g);
/* Prepare cached layers before BeginDrawing, then draw around the surface. */
void grid_update(Grid *g, GridInfo status);
/* The directory owns names. Lots are in file order, starting at first. */
void grid_city(Grid *g, const GridLot *lots, int first, int total);
int grid_pick(const Grid *g, FcmRect area, int cols, Vector2 point);
/* Logical points can fall on a half-point cell edge. Outside returns -1. */
int grid_cell(const FcmTermView *v, FcmRect area, Vector2 point);
bool grid_exposed(const FcmTermView *v, FcmSpan selected, FcmRect area, Vector2 point);
float grid_height(GridLot lot);
int grid_address(int index, int count);
/* Use -1 for the parent name when no building is in focus. */
void grid_focus(Grid *g, int index, const char *name, bool bytes);
const char *grid_measurement(GridLot lot, bool bytes);
void grid_panels(Grid *g, const FcmLayout *layout, bool interactive);
void grid_toggle_horizon(Grid *g);
FcmRect grid_area(FcmRect panel, int cols, int rows);
void grid_dimensions(FcmRect panel, int *cols, int *rows);
/* Draw over ground. Selection is a half-open range of row-major cells. */
void grid_present(Grid *g, FcmSurface *surface, FcmRect area, FcmSpan selected);
void grid_right(Type *type, const char *s, int x, int y, int size, Color color);
void grid_heading(Type *type, FcmRect area, const char *name, const char *value);
void grid_message(Type *type, int right, int y, const char *text, bool warning);
void grid_key(FcmRect r, bool active, bool hover, Color accent);
void grid_action(FcmRect r, bool hover, Color accent);
void grid_arrow(int x, int y, int dx, int dy, int size, Color color);

#endif
