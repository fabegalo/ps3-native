#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
int32_t ps3_native_uart_initialize(void);
int32_t ps3_native_uart_receive(uint64_t buffer, uint64_t size, uint32_t mode, uint64_t thread);
int32_t ps3_native_uart_send(uint64_t buffer, uint64_t size, uint32_t mode);
int32_t ps3_native_uart_get_params(uint64_t buffer);
// Frame buffer geometry of the display unit in `units` (bit per head) that the declared
// display shows through HDMI_0, else AVMULTI_0; 0 while neither port carries one.
int ps3_native_av_scanout(uint32_t units, uint32_t* head, uint32_t* width, uint32_t* height, uint32_t* pitch, uint32_t* wide);
// First DMA lane of the serial input that feeds the HDMI_0 front pair; -1 while the
// declared audio mode disables that input. Lane 0 until a client declares a mode.
int ps3_native_av_audio_front_lane(void);
#ifdef __cplusplus
}
#endif
