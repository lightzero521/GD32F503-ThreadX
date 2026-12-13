#include "board_init.h"

#include "board_console.h"
#include "gd32f50x_misc.h"

void board_init(void)
{
    nvic_priority_group_set(NVIC_PRIGROUP_PRE4_SUB0);
    (void)board_console_open();
}