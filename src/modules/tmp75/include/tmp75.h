#ifndef MODULES_TMP75_H
#define MODULES_TMP75_H

#include <stdint.h>

int tmp75_module_start(void);
int tmp75_read_c(float *temp_c);
int tmp75_alert_active(void); /* 1 = ALERT asserted (active low) */

#endif
