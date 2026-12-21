#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
int32_t ps3_native_uart_initialize(void);
int32_t ps3_native_uart_receive(uint64_t buffer, uint64_t size, uint32_t mode, uint64_t thread);
int32_t ps3_native_uart_send(uint64_t buffer, uint64_t size, uint32_t mode);
int32_t ps3_native_uart_get_params(uint64_t buffer);
#ifdef __cplusplus
}
#endif
