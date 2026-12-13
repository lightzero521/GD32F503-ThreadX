#include "board_init.h"
#include "tx_api.h"

int main(void)
{
    board_init();
    tx_kernel_enter();
    return 0;
}
