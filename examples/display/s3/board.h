#ifndef FCM_S3_BOARD_H
#define FCM_S3_BOARD_H

#include "scene.h"

#define REG32(address) (*(volatile uint32_t *)(uintptr_t)(address))

void s3_delay(uint32_t us);
void s3_log(const char *message);
_Noreturn void s3_stop(const char *message);
_Noreturn void s3_main(void);
_Noreturn void s3_panel(FcmDisplay *panel);

#endif
