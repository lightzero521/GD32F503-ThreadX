#pragma once

#include "enor.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize from one startup thread before starting flash consumers. */
enor_err enor_port_init(void);

/* Borrow the shared device from thread context. Do not deinitialize it.
 * Only index 0 is populated. Returns NULL until initialization succeeds. */
enor_t *enor_port_get(unsigned index);

#ifdef __cplusplus
}
#endif
