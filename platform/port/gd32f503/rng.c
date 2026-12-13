#include "lzport/rng.h"

/* Hardware TRNG exists on GD32F503; left unimplemented like ADC/PWM. */
lzport_status lzport_rng_init(void)
{
    return LZPORT_EIO;
}

lzport_status lzport_rng_deinit(void)
{
    return LZPORT_EIO;
}

lzport_status lzport_rng_get(uint32_t *value)
{
    (void)value;
    return LZPORT_EIO;
}
