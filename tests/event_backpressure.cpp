#include "ppu_recomp.h"
#define PPU_CONTEXT_H
#include "sys_event.h"
#include "vm.h"
extern "C" {
uint8_t* vm_base = nullptr;
}
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <future>
using namespace std::chrono_literals;

static void check(bool condition, int code) {
    if (!condition) { std::fprintf(stderr, "event backpressure check %d failed\n", code); std::exit(code); }
}
static ppu_context receive(uint32_t queue) {
    ppu_context c{}; c.gpr[3] = queue; c.gpr[5] = 1000000;
    c.gpr[3] = sys_event_queue_receive(&c); return c;
}
static void destroy(uint32_t queue) {
    ppu_context c{}; c.gpr[3] = queue;
    check(sys_event_queue_destroy(&c) == CELL_OK, 20);
}
int main() {
    check(vm_init() == CELL_OK, 1);
    const auto queue = sys_event_queue_create_direct(0, 1);
    const auto epoch = sys_event_queue_generation(queue);
    check(queue && epoch, 2);
    check(sys_event_queue_push_generation(queue, epoch, 11, 12, 13, 14) == CELL_OK, 3);
    auto producer = std::async(std::launch::async, [&] {
        const auto result = sys_event_queue_wait_generation(queue, epoch, 0);
        return result ? result : sys_event_queue_push_generation(queue, epoch, 21, 22, 23, 24);
    });
    check(producer.wait_for(30ms) == std::future_status::timeout, 4);
    auto first = receive(queue);
    check(!first.gpr[3] && first.gpr[4] == 11 && first.gpr[5] == 12 && first.gpr[6] == 13 && first.gpr[7] == 14, 5);
    check(producer.wait_for(1s) == std::future_status::ready && producer.get() == CELL_OK, 6);
    auto second = receive(queue);
    check(!second.gpr[3] && second.gpr[4] == 21 && second.gpr[5] == 22 && second.gpr[6] == 23 && second.gpr[7] == 24, 7);

    std::atomic<unsigned> shared_argument{17};
    std::promise<void> callback_started, finish_callback;
    auto release = finish_callback.get_future();
    check(sys_event_queue_push_generation(queue, epoch, 31, 32, 33, 34) == CELL_OK, 8);
    auto consumer = std::async(std::launch::async, [&] {
        const auto event = receive(queue);
        check(!event.gpr[3] && event.gpr[4] == 31, 9);
        callback_started.set_value(); release.wait();
        check(shared_argument.load() == 17, 10);
        const auto next = receive(queue);
        check(!next.gpr[3] && next.gpr[4] == 41 && shared_argument.load() == 34, 11);
    });
    callback_started.get_future().wait();
    auto idle = std::async(std::launch::async, [&] { return sys_event_queue_wait_generation(queue, epoch, 1); });
    check(idle.wait_for(30ms) == std::future_status::timeout, 12);
    finish_callback.set_value();
    check(idle.wait_for(1s) == std::future_status::ready && idle.get() == CELL_OK, 13);
    shared_argument.store(34);
    check(sys_event_queue_push_generation(queue, epoch, 41, 42, 43, 44) == CELL_OK, 14);
    check(consumer.wait_for(1s) == std::future_status::ready, 15); consumer.get();

    check(sys_event_queue_push_generation(queue, epoch, 51, 52, 53, 54) == CELL_OK, 16);
    auto retired = std::async(std::launch::async, [&] { return sys_event_queue_wait_generation(queue, epoch, 0); });
    check(retired.wait_for(30ms) == std::future_status::timeout, 17);
    destroy(queue);
    check(retired.wait_for(1s) == std::future_status::ready && retired.get() == (int32_t)CELL_ESRCH, 18);
    const auto replacement = sys_event_queue_create_direct(0, 1);
    check(replacement == queue && sys_event_queue_generation(replacement) != epoch &&
        sys_event_queue_wait_generation(replacement, epoch, 0) == (int32_t)CELL_ESRCH, 19);
    destroy(replacement); vm_shutdown();
    std::puts("Device event queues: capacity backpressure, FIFO payloads, callback completion and retired generations verified");
    return 0;
}
