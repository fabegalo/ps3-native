// HLE AV Manager behind LV2 sys_uart_* (syscalls 367-370), approved in AGENTS.md.
// Transport checks follow 4.93 LV2 0x182C8 (initialize), 0x180DC (receive) and
// 0x17F24 (send). Packet framing and command layouts follow the AV Manager
// protocol (Linux ps3av, version 0x205); replies describe one declared virtual
// HDMI sink. Commands without audited behavior stop explicitly.
#include "native_avmanager.h"
#include "native_scheduler.h"
#include "ps3emu/error_codes.h"
#include "../external/ps3recomp/runtime/memory/guest_process.h"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iterator>
#include <mutex>
#include <string>
#include <vector>

extern "C" int ppu_process_control_at_least(uint64_t);
extern "C" int ps3_native_guest_range_backed(uint32_t, uint32_t);
extern "C" void ppu_write_coherent(uint32_t, const void*, uint32_t);
extern "C" uint8_t* vm_base;
extern "C" [[noreturn]] void ps3_native_stop(void);

namespace {
constexpr uint64_t root = UINT64_C(0x4000000000000000);
constexpr uint16_t version = 0x205;
constexpr uint32_t reply_bit = 0x80000000u;
// No kernel allocation bound is modeled; larger transfers need evidence.
constexpr uint64_t transfer_limit = 0x10000;
enum : uint32_t {
    success = 0x00, invalid_port = 0x04, invalid_video_param = 0x0E, no_sel = 0x0F, unsupported_hdmi_mode = 0x12,
};
enum : uint32_t {
    av_init = 0x1, av_fin = 0x2, av_get_hw_conf = 0x3, av_get_monitor_info = 0x4, av_get_bksv_list = 0x5,
    av_enable_event = 0x6, av_disable_event = 0x7, av_tv_mute = 0xA, av_null_cmd = 0xB,
    av_video_disable_sig = 0x10003, av_video_ytrap_control = 0x10004, av_audio_mute = 0x20002, av_acp_ctrl = 0x20003, av_set_acp_packet = 0x20004, av_hdmi_mode = 0x40001,
    av_get_cec_config = 0xA0002, av_add_signal_ctl = 0x30001, av_set_cgms_wss = 0x30003, video_init = 0x1000001, video_mode = 0x1000002, video_route = 0x1000003,
    video_format = 0x1000004, video_pitch = 0x1000005, video_get_hw_conf = 0x1000006, audio_init = 0x2000001,
    audio_mode = 0x2000002, audio_mute = 0x2000003, audio_active = 0x2000004,
    audio_inactive = 0x2000005, audio_spdif_bit = 0x2000006, audio_ctrl = 0x2000007,
    avb_param = 0x4000001, av_video_cs = 0x10001, av_audio_param = 0x20001,
    event_unplugged = 0x10000001, event_plugged = 0x10000002, event_hdcp_done = 0x10000003,
};
constexpr uint32_t event_bit_unplugged = 1, event_bit_plugged = 2, event_bit_hdcp_done = 4;

std::mutex mutex;
std::condition_variable changed;
bool initialized = false;
uint32_t events = 0;
uint16_t event_version = version;
std::vector<uint8_t> tx;
std::deque<uint8_t> rx;
std::vector<uint64_t> waiting;
struct Head { bool set = false; uint32_t vid = 0, width = 0, height = 0, pitch = 0, format = 0, order = 0; } heads[2];
// AV signals of the declared HDMI_0 and AVMULTI_0 ports (PS3AV_CID_AV_VIDEO_CS).
struct Signal { bool set = false; uint32_t vid = 0, aspect = 0; } hdmi, analog;
std::atomic<int> audio_front_lane{0};  // read by the DMA consumer

[[noreturn]] void blocked(const std::string& reason) {
    std::fprintf(stderr, "[native-blocked] AV Manager: %s\n", reason.c_str());
    std::fflush(stderr); ps3_native_stop();
}
uint32_t be(const uint8_t* p, unsigned size) {
    uint32_t value = 0;
    for (unsigned i = 0; i < size; ++i) value = (value << 8) | p[i];
    return value;
}
void put(std::vector<uint8_t>& out, size_t at, uint32_t value, unsigned size) {
    for (unsigned i = 0; i < size; ++i) out[at + i] = uint8_t(value >> (8 * (size - 1 - i)));
}
bool backed(uint64_t address, uint64_t size) {
    return address <= UINT32_MAX && size <= UINT64_C(0x100000000) - address &&
        ps3_native_guest_range_backed(uint32_t(address), uint32_t(size));
}
const uint8_t* guest(uint32_t address) {
    return (guest_process_current() ? guest_process_base() : vm_base) + address;
}
const char* display() {
    // The session declares the virtual sink; no host monitor EDID is forwarded.
    const char* value = std::getenv("PS3_AV_DISPLAY");
    if (!value || std::strcmp(value, "hdmi-720p-stereo"))
        blocked("virtual display must be explicitly declared as hdmi-720p-stereo");
    return value;
}
// Declared HDMI sink: 480p/576p/720p, native 720p 60 Hz, RGB, 2-channel LPCM
// 32/44.1/48 kHz 16-bit. Unknown EDID data (identity, chromaticity, size) stays zero.
std::vector<uint8_t> monitor() {
    display();
    std::vector<uint8_t> info(204);
    info[0] = 0;                                   // avport HDMI_0
    info[11] = 1;                                  // monitor type HDMI
    std::memcpy(&info[12], "ps3-native", 10);      // monitor name, NUL padded
    put(info, 28, 0x0003 | 0x0004, 4); put(info, 32, 0x0004, 4);  // res_60: 480p, 720p; native 720p
    put(info, 36, 0x0003 | 0x0004, 4);             // res_50: 576p, 720p
    info[60] = 1;                                  // RGB
    info[85] = 0x01;                               // speakers: front left/right
    put(info, 86, 1, 2);                           // one audio block
    info[88] = 1; info[89] = 2; info[90] = 0x07; info[91] = 0x01;  // LPCM, 2ch, 32/44.1/48 kHz, 16-bit
    return info;
}
// AV MULTI is analog and has no EDID: the port reports its own capabilities
// (all analog modes, RGB/YUV, stereo LPCM) in the full 208-byte layout.
std::vector<uint8_t> avmulti() {
    std::vector<uint8_t> info(208);
    info[0] = 0x10; info[11] = 3;                  // avport AVMULTI_0, monitor type AVMULTI
    put(info, 28, 0xFFFFFFFFu, 4); put(info, 36, 0xFFFFFFFFu, 4); put(info, 52, 0xFFFFFFFFu, 4);
    info[60] = 1; info[61] = 1; info[62] = 1;      // RGB, YUV444, YUV422
    info[85] = 0x01;                               // front left/right
    put(info, 86, 1, 2);
    info[88] = 1; info[89] = 2; info[90] = 0x7F; info[91] = 0x07;  // LPCM 2ch, all rates, 16/20/24-bit
    return info;
}
void push(const std::vector<uint8_t>& packet) {
    if (rx.size() + packet.size() > transfer_limit) blocked("receive queue capacity requires evidence");
    rx.insert(rx.end(), packet.begin(), packet.end());
}
void reply(uint32_t cid, uint32_t status, const std::vector<uint8_t>& body = {}) {
    std::vector<uint8_t> packet(12 + body.size());
    put(packet, 0, version, 2); put(packet, 2, uint32_t(8 + body.size()), 2);
    put(packet, 4, cid | reply_bit, 4); put(packet, 8, status, 4);
    std::copy(body.begin(), body.end(), packet.begin() + 12);
    std::fprintf(stderr, "[avmanager] cid=0x%08X status=0x%X reply=%zu\n", cid, status, body.size());
    push(packet);
}
void event(uint32_t cid, uint32_t bit, const std::vector<uint8_t>& body = {}) {
    if (!(events & bit)) return;
    std::vector<uint8_t> packet(8 + body.size());
    put(packet, 0, event_version, 2); put(packet, 2, uint32_t(4 + body.size()), 2); put(packet, 4, cid, 4);
    std::copy(body.begin(), body.end(), packet.begin() + 8);
    std::fprintf(stderr, "[avmanager] event cid=0x%08X size=%zu\n", cid, body.size());
    push(packet);
}
// The VSH shows nothing on HDMI until its link is authenticated, and reverts the port after
// 30 s without it. The declared sink completes that step whenever HDMI_0 carries a signal.
// Event body read by VSH 0x5DA670: {ksv_cnt u32, ksv[cnt][5]}; the count stays zero, as in
// the BKSV list, because the virtual sink has no receiver identity.
void authenticate() {
    if (hdmi.set) event(event_hdcp_done, event_bit_hdcp_done, std::vector<uint8_t>(4));
}
void expect(uint32_t cid, size_t size, size_t expected) {
    if (size != expected) blocked("command 0x" + std::to_string(cid) + " size " + std::to_string(size) +
                                  " differs from its audited layout");
}
void av_port(uint32_t cid, uint32_t port, std::initializer_list<uint32_t> allowed) {
    for (const auto value : allowed) if (value == port) return;
    char text[96]; std::snprintf(text, sizeof text, "command 0x%08X for port 0x%X requires audit", cid, port);
    blocked(text);
}
void avb(const uint8_t* p, size_t size) {
    if (size < 16) blocked("AVB parameter packet is truncated");
    const uint32_t counts[] = {be(p + 8, 2), be(p + 10, 2), be(p + 12, 2), be(p + 14, 2)};
    if (counts[0] > 2 || counts[1] || counts[2] > 4 || counts[3] > 4)
        blocked("AVB parameter packet counts require audit");
    size_t at = 16;
    const auto nested = [&](uint32_t cid, size_t length) {
        if (at + 8 > size || be(p + at, 2) != version || be(p + at + 2, 2) + 4u != length ||
            be(p + at + 4, 4) != cid || at + length > size) blocked("AVB nested packet layout requires audit");
        const uint8_t* q = p + at; at += length; return q;
    };
    for (uint32_t i = 0; i < counts[0]; ++i) {
        const uint8_t* q = nested(video_mode, 48);
        const uint32_t head = be(q + 8, 4), pitch = be(q + 28, 4);
        if (head > 1 || (pitch & 7) || pitch > 0xFFFF) { reply(avb_param, invalid_video_param); return; }
        heads[head] = {true, be(q + 16, 4), be(q + 20, 4), be(q + 24, 4), pitch, be(q + 36, 4), be(q + 42, 2)};
    }
    bool carried = false;
    for (uint32_t i = 0; i < counts[2]; ++i) {
        const uint8_t* q = nested(av_video_cs, 24);
        const uint32_t port = be(q + 8, 2);
        av_port(av_video_cs, port, {0, 0x10});
        (port ? analog : hdmi) = {true, be(q + 10, 2), q[19]};
        carried |= !port;
        std::fprintf(stderr, "[avmanager] port 0x%X vid=%u aspect=%u\n", port, be(q + 10, 2), q[19]);
    }
    // Audio parameters of the declared AV MULTI port configure an analog path
    // that renders no host output (as its mute does).
    for (uint32_t i = 0; i < counts[3]; ++i) av_port(av_audio_param, be(nested(av_audio_param, 32) + 8, 2), {0, 0x10});
    if (at != size) blocked("AVB parameter packet has trailing bytes");
    for (unsigned i = 0; i < 2; ++i) if (heads[i].set)
        std::fprintf(stderr, "[avmanager] head %c vid=%u %ux%u pitch=%u format=%u order=%u\n",
                     'A' + i, heads[i].vid, heads[i].width, heads[i].height, heads[i].pitch, heads[i].format, heads[i].order);
    reply(avb_param, success);
    if (carried) authenticate();
}
void command(const uint8_t* p, size_t size) {
    if (be(p, 2) != version) blocked("packet version requires audit");
    const uint32_t cid = be(p + 4, 4);
    switch (cid) {
    case av_init:
        expect(cid, size, 12);
    {
        const uint32_t bits = be(p + 8, 4);
        if (bits & ~(reply_bit | 0x3Fu)) blocked("AV init event bits require audit");
        events |= bits; event_version = uint16_t(be(p, 2));
        // VSH 0x5E0198 sets bit 31; that request form carries a 4-byte reply word.
        // Its meaning is unknown; 0 is the value the reference AV Manager model returns.
        if (bits & reply_bit) reply(cid, success, std::vector<uint8_t>(4));
        else reply(cid, success);
        return;
    }
    case av_fin: expect(cid, size, 8); events = 0; reply(cid, success); return;
    case av_get_hw_conf: {
        expect(cid, size, 8);
        // One HDMI, AV MULTI and S/PDIF output, as on retail consoles.
        std::vector<uint8_t> body(8); put(body, 0, 1, 2); put(body, 2, 1, 2); put(body, 4, 1, 2); put(body, 6, 1, 2);
        reply(cid, success, body); return;
    }
    case av_get_monitor_info:
        expect(cid, size, 12); av_port(cid, be(p + 8, 2), {0, 0x10});
        reply(cid, success, be(p + 8, 2) ? avmulti() : monitor()); return;
    case av_get_bksv_list: {
        // Request {avport u16, resv[2]}; reply {avport u16, resv[2], ksv_cnt u32, ksv[cnt][5]}
        // padded to 4 bytes. Only HDMI_0 exists in the declared configuration.
        expect(cid, size, 12);
        const uint32_t port = be(p + 8, 2);
        if (port) { reply(cid, invalid_port); return; }
        // Maintainer decision: the virtual sink has no receiver identity, so the list
        // is empty rather than carrying an unmeasured BKSV.
        std::vector<uint8_t> body(8); put(body, 0, port, 2);
        reply(cid, success, body); return;
    }
    case av_enable_event: expect(cid, size, 12); events |= be(p + 8, 4); reply(cid, success); return;
    case av_disable_event: expect(cid, size, 12); events &= ~be(p + 8, 4); reply(cid, success); return;
    case av_tv_mute:
        // Picture mute has no effect on the presented image of either port; for
        // AV MULTI only on/off is known.
        expect(cid, size, 12); av_port(cid, be(p + 8, 2), {0, 0x10});
        if (be(p + 8, 2) == 0x10 && be(p + 10, 2) > 1) blocked("AV MULTI picture mute state requires audit");
        reply(cid, success); return;
    case av_null_cmd: expect(cid, size, 12); reply(cid, success); return;
    case av_video_disable_sig:
        expect(cid, size, 12); av_port(cid, be(p + 8, 2), {0, 0x10});
        (be(p + 8, 2) ? analog : hdmi) = {};
        reply(cid, success); return;
    case av_video_ytrap_control: {
        // Cross-color reduction filter of the analog output (VSH avset_ytrapcontrol,
        // reference name YTRAPCONTROL). The virtual HDMI sink has no analog path to
        // filter. Only the observed form {0xFFFF, 0} is known; the API's other
        // boolean state has no audited encoding.
        expect(cid, size, 12);
        if (be(p + 8, 2) != 0xFFFF || be(p + 10, 2)) blocked("Y-trap filter setting requires audit");
        reply(cid, success); return;
    }
    case av_audio_mute:
        // Request {avport u16, mute u16} for one port (Linux ps3av_av_mute). The
        // declared AV MULTI port renders no host output, so its analog mute state
        // has nothing to change; only the protocol's on/off values are known.
        expect(cid, size, 12); av_port(cid, be(p + 8, 2), {0, 0x10});
        if (be(p + 8, 2) == 0x10 && be(p + 10, 2) > 1) blocked("AV MULTI audio mute state requires audit");
        reply(cid, success); return;
    case av_acp_ctrl:
        // Only HDMI_0 exists in the declared configuration.
        expect(cid, size, 12); reply(cid, p[8] == 0 ? success : invalid_port); return;
    case av_set_acp_packet: {
        expect(cid, size, 44);
        // HDMI auxiliary packets: ACP/ISRC types up to 0x0A, InfoFrames 0x81-0x85.
        const uint32_t type = p[9];
        const bool valid = p[8] == 0 && (type <= 0x0A || (type >= 0x81 && type <= 0x85));
        std::fprintf(stderr, "[avmanager] HDMI packet port=%u type=0x%02X\n", p[8], type);
        reply(cid, valid ? success : invalid_port); return;
    }
    case av_hdmi_mode: {
        expect(cid, size, 12);
        const uint32_t mode = p[8];
        // A retail AV Manager refuses the HDCP-off behavior bit.
        if (mode != 0xFF && (mode & 1)) { reply(cid, unsupported_hdmi_mode); return; }
        if (mode != 0xFF) blocked("HDMI behavior mode requires audit");
        reply(cid, success);
        // Re-establishing the HDMI link reports the sink again.
        event(event_unplugged, event_bit_unplugged); event(event_plugged, event_bit_plugged, monitor());
        authenticate();
        return;
    }
    case av_get_cec_config: {
        expect(cid, size, 8);
        std::vector<uint8_t> body(4); reply(cid, success, body); return;  // the virtual sink has no CEC
    }
    case video_init: case audio_init: expect(cid, size, 8); reply(cid, success); return;
    case video_route:
        // Routing exists only with PS2 GX hardware, which the declared console lacks.
        expect(cid, size, 24); reply(cid, no_sel); return;
    case av_add_signal_ctl:
        // Analog signal control applies to AV MULTI only.
        expect(cid, size, 12); reply(cid, be(p + 8, 2) == 0x10 ? success : invalid_port); return;
    case av_set_cgms_wss:
        expect(cid, size, 16); reply(cid, be(p + 8, 2) == 0x10 ? success : invalid_port); return;
    case video_get_hw_conf: {
        expect(cid, size, 8);
        // The declared console has no PS2 GX hardware: gx_available is zero.
        reply(cid, success, std::vector<uint8_t>(4)); return;
    }
    case video_format: {
        expect(cid, size, 20);
        const bool valid = be(p + 8, 4) <= 1 && be(p + 12, 4) <= 16 && be(p + 18, 2) <= 1;
        reply(cid, valid ? success : invalid_video_param); return;
    }
    case video_pitch: {
        expect(cid, size, 16);
        const uint32_t pitch = be(p + 12, 4);
        reply(cid, be(p + 8, 4) <= 1 && !(pitch & 7) && pitch <= 0xFFFF ? success : invalid_video_param); return;
    }
    case audio_mode:
        expect(cid, size, 68); av_port(cid, p[8], {0, 0x10, 0x20, 0x21});
        if (be(p + 20, 4) > 7) blocked("audio sampling frequency requires audit");
        if (!p[8]) {
            // Linux ps3av_pkt_audio_mode: format +28, source +32, enable[4] +36, swap[4] +40,
            // map[4] +44. Each serial input carries two DMA lanes; map[0] names the one the
            // front pair takes. The VSH enables input 1 alone with map {1,2,3,0}, because
            // sys_audio 0x0C9095DC then moves every pair one input up.
            if (be(p + 28, 4) != 1 || be(p + 32, 4) || be(p + 40, 4)) blocked("HDMI audio format, source or swap requires audit");
            if (p[44] > 3 || p[36 + p[44]] > 1) blocked("HDMI audio serial map requires audit");
            audio_front_lane = p[36 + p[44]] ? p[44] * 2 : -1;
            std::fprintf(stderr, "[avmanager] HDMI audio serial input=%u enabled=%u\n", p[44], p[36 + p[44]]);
        }
        reply(cid, success); return;
    case audio_mute: expect(cid, size, 16); reply(cid, success); return;
    case audio_active: case audio_inactive: expect(cid, size, 12); reply(cid, success); return;
    case audio_spdif_bit: expect(cid, size, 64); reply(cid, success); return;
    case audio_ctrl: expect(cid, size, 28); reply(cid, success); return;
    case avb_param: avb(p, size); return;
    }
    char text[64]; std::snprintf(text, sizeof text, "command 0x%08X size %zu requires audit", cid, size);
    blocked(text);
}
void drain() {
    while (tx.size() >= 4) {
        const size_t size = be(tx.data() + 2, 2) + 4u;
        if (size < 8) blocked("packet shorter than its header");
        if (tx.size() < size) return;
        command(tx.data(), size);
        tx.erase(tx.begin(), tx.begin() + ptrdiff_t(size));
    }
}
}

// A port names its source by AV resolution id; the head that carries the matching
// video id feeds it (Linux ps3av vid table). When both heads do, HDMI takes A and
// AV MULTI takes B: the VSH routes its own RSX head to those units per port. Head B
// encodes 480i as 0x10 (Linux ps3av_cmd_set_video_mode).
static int source(const Signal& signal, int preferred) {
    static constexpr uint32_t video[] = {0x1, 0x5, 0x9, 0x7, 0xB, 0x3, 0x6, 0xA, 0x8, 0xC, 0xD, 0xE, 0xF};
    if (!signal.set || signal.vid >= std::size(video) || signal.aspect > 1) return -1;
    for (const int i : {preferred, 1 - preferred})
        if (heads[i].set && heads[i].vid == (i && !signal.vid ? 0x10u : video[signal.vid])) return i;
    return -1;
}
// Both ports of the declared display can carry a signal at once; the viewer then selects
// the input the console draws to. `units` holds the display units being presented, HDMI
// first. Only X8R8G8B8 frame buffers in RGB order are known.
extern "C" int ps3_native_av_scanout(uint32_t units, uint32_t* head, uint32_t* width, uint32_t* height, uint32_t* pitch, uint32_t* wide) {
    std::lock_guard lock(mutex);
    const Signal* signal = &hdmi;
    int found = source(hdmi, 0);
    if (found < 0 || !(units >> found & 1)) { signal = &analog; found = source(analog, 1); }
    if (found < 0 || !(units >> found & 1) || heads[found].format || heads[found].order) return 0;
    *head = uint32_t(found); *width = heads[found].width; *height = heads[found].height;
    *pitch = heads[found].pitch; *wide = !signal->aspect;
    return 1;
}
extern "C" int ps3_native_av_audio_front_lane(void) { return audio_front_lane; }
extern "C" int32_t ps3_native_uart_initialize(void) {
    if (!ppu_process_control_at_least(root)) return int32_t(CELL_ENOSYS);
    display();
    std::lock_guard lock(mutex);
    if (initialized) return int32_t(CELL_EPERM);
    initialized = true; events = 0; tx.clear(); rx.clear(); heads[0] = heads[1] = {}; hdmi = analog = {}; audio_front_lane = 0;
    return CELL_OK;
}
extern "C" int32_t ps3_native_uart_receive(uint64_t buffer, uint64_t size, uint32_t mode, uint64_t thread) {
    if (!ppu_process_control_at_least(root)) return int32_t(CELL_ENOSYS);
    if (!size) return CELL_OK;
    if (mode & ~1u) return int32_t(CELL_EINVAL);
    std::unique_lock lock(mutex);
    if (!initialized) return int32_t(CELL_ESRCH);
    if (size > transfer_limit) blocked("large receive requires kernel allocation evidence");
    if (mode == 1 && rx.empty()) {
        waiting.push_back(thread);
        ppu_scheduler_block_current();
        changed.wait(lock, [] { return !rx.empty(); });
        std::erase(waiting, thread);
    }
    const size_t count = std::min<size_t>(rx.size(), size_t(size));
    std::vector<uint8_t> data(rx.begin(), rx.begin() + ptrdiff_t(count));
    rx.erase(rx.begin(), rx.begin() + ptrdiff_t(count));
    // 0x18230 dequeues before its copyout; a fault loses the bytes.
    if (count && !backed(buffer, count)) return int32_t(CELL_EFAULT);
    if (count) ppu_write_coherent(uint32_t(buffer), data.data(), uint32_t(count));
    return int32_t(count);
}
extern "C" int32_t ps3_native_uart_send(uint64_t buffer, uint64_t size, uint32_t mode) {
    if (!ppu_process_control_at_least(root)) return int32_t(CELL_ENOSYS);
    if (!size) return CELL_OK;
    if (mode & ~3u) return int32_t(CELL_EINVAL);
    std::lock_guard lock(mutex);
    if (!initialized) return int32_t(CELL_ESRCH);
    if (size > transfer_limit) blocked("large send requires kernel allocation evidence");
    if (!backed(buffer, size)) return int32_t(CELL_EFAULT);
    const uint8_t* data = guest(uint32_t(buffer));
    tx.insert(tx.end(), data, data + size);
    // The AV Manager consumes each complete packet; replies become readable at once.
    drain();
    if (!rx.empty()) {
        for (const auto receiver : waiting) ppu_scheduler_wake(receiver);
        changed.notify_all();
    }
    return int32_t(size);
}
extern "C" int32_t ps3_native_uart_get_params(uint64_t buffer) {
    (void)buffer;
    if (!ppu_process_control_at_least(root)) return int32_t(CELL_ENOSYS);
    // 0x17E4C copies lv1 virtual UART buffer sizes; no hardware value is captured.
    blocked("virtual UART buffer parameters require lv1 evidence");
}
