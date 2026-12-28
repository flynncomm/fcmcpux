/* Run through the SDK's actual compiler so -include, wrappers and flags
 * are all checked before publishing an archive with the public canvas ABI. */
#include "fcmcpux_canvas.h"
#if defined(FCM_CANVAS_2X) || defined(FCM_CANVAS_LOGICAL_HEIGHT) || defined(FCM_CANVAS_LOGICAL_WIDTH)
#error "The desktop SDK requires the standard 1:1 canvas; use a separate BUILD for Observatory variants"
#endif
