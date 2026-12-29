#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#ifdef _WIN32
void spu_scheduler_place_worker(uint32_t index, uint32_t count);
#endif
void ppu_scheduler_begin(void);
int ppu_scheduler_enabled(void);
void ppu_scheduler_register(uint64_t, int32_t*);
void ppu_scheduler_start(uint64_t);
void ppu_scheduler_attach(uint64_t);
void ppu_scheduler_cancel_start(uint64_t, int);
void ppu_scheduler_checkpoint(uint64_t);
void ppu_scheduler_finish(uint64_t);
int ppu_scheduler_thread_finished(uint64_t);
void ppu_scheduler_block_current(void);
void ppu_scheduler_diagnostic_pause(uint64_t,const char*,uint64_t,uint64_t,uint64_t,const uint64_t*);
unsigned ppu_scheduler_diagnostic_count(void);
void ppu_scheduler_wake(uint64_t);
void ppu_scheduler_yield_current(void);
void ppu_scheduler_set_priority(uint64_t, int32_t*, int32_t);
int32_t ppu_scheduler_effective_priority(uint64_t, int32_t);
void ppu_scheduler_wait_for(uint64_t, uint64_t, uint64_t);
void ppu_scheduler_release(uint64_t, uint64_t);
void ppu_thread_scheduler_begin(void);
#ifdef __cplusplus
}
// Slot zero is the primary PPU. Slots 1..workers are SPUs. A zero mask keeps OS policy.
uint64_t cell_worker_core(uint64_t available, unsigned slot, unsigned workers);
class PpuSchedulerService {
    uint64_t thread;
    int exceptions;
public:
    explicit PpuSchedulerService(uint64_t);
    ~PpuSchedulerService();
};
class PpuSchedulerThread {
    uint64_t thread;
public:
    explicit PpuSchedulerThread(uint64_t);
    ~PpuSchedulerThread();
};
#endif
