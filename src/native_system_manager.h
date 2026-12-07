#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
uint64_t ps3_native_sm_begin(void);
int32_t ps3_native_sm_enable_events(void);
int ps3_native_sm_events_enabled(uint64_t session);
/* Explicit virtual-session policy; zero means no product-mode value is bound. */
int ps3_native_sm_product_mode(uint8_t* value);
/* Declared offline appliance class; never supplies unique or authenticated identity. */
int ps3_native_sm_pscode(uint8_t value[8]);
/* Host ingress only. Supplying bytes is not proof of their hardware provenance. */
int ps3_native_sm_receive_boot(uint64_t session, const uint8_t* message, size_t size);
#ifdef __cplusplus
}
#endif
