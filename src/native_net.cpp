// Offline LV2 sys_net (syscalls 700-726), approved in AGENTS.md. The console has
// the kernel's own loopback interface and an Ethernet port without a cable; audited
// control commands are answered and everything else stops explicitly. Results follow the 4.93 BSD convention:
// the thread's errno is set and its negation is returned.
#include "native_net.h"
#include "../external/ps3recomp/runtime/memory/guest_process.h"
#include "native_scheduler.h"
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

extern "C" int ppu_process_syscall_allowed(uint32_t);
extern "C" int ppu_process_control_at_least(uint64_t);
extern "C" uint64_t ppu_process_own_authority(void);
extern "C" int ps3_native_guest_range_backed(uint32_t, uint32_t);
extern "C" void ppu_thread_note_block(uint64_t);
extern "C" int sys_mutex_handle_live(uint32_t);
extern "C" int sys_cond_handle_live(uint32_t);
extern "C" uint64_t sys_event_queue_owned_generation(uint32_t);
extern "C" void ppu_write_coherent(uint32_t, const void*, uint32_t);
extern "C" uint8_t* vm_base;
extern "C" [[noreturn]] void ps3_native_stop(void);

namespace {
// Per-thread network context (4.93 0x11A330): errno, the notification pair and
// the abort event (bit 8) that ends the current or the next wait.
struct Context { int32_t error = 0; uint32_t mutex = 0, cond = 0; bool aborted = false; uint64_t process = 0; };
std::mutex lock;
std::condition_variable abort_raised;
std::unordered_map<uint64_t, Context> contexts;
// Descriptor table (4.93 0x122974): 1024 entries searched after the last one
// handed out, each visible only to the process that owns it (0x1233B4).
// Routing sockets (domain 17) keep their raw type above ROUTE.
constexpr int32_t ROUTE = 0x100;
// send_limit starts at the kernel's datagram send space (udp_sendspace, 0x358D68).
struct Socket {
    bool open = false; int32_t type = 0; uint64_t process = 0;
    uint32_t send_limit = 0x2400; int32_t receive_ticks = 0;
    bool nonblocking = false, send_closed = false, receive_closed = false;
    bool listening = false, reuse = false;
    uint32_t address = 0; uint16_t port = 0;  // local name, zero while unbound
};
Socket sockets[1024];
uint32_t last_socket = 1023;
// lo0, attached by the kernel itself (4.93 0x132748): index 1, IFT_LOOP, multicast
// and loopback flags, MTU 0x8170. The original VSH raises and addresses it.
constexpr uint32_t LOCALHOST = 0x7F000001;
struct Loopback { uint16_t flags = 0x8008; uint32_t address = 0, mask = 0, routes = 0; };
Loopback loopback;
// eth0..eth2, which every Ethernet port gets (4.93 0x11D15C): indexes 2 to 4, IFT_ETHER,
// broadcast, simplex and multicast flags, MTU 1500, one hardware address between them.
// The port is virtual: its cable is unplugged and its address locally administered.
uint16_t ethernet_flags[3] = {0x8802, 0x8802, 0x8802};
bool ethernet_locked[3]{};  // the active traffic profile refuses a replacement
int32_t ethernet_mtu[3] = {1500, 1500, 1500};
bool ethernet_watched[3]{};  // an event queue follows the interface
constexpr uint8_t ETHERNET_ADDRESS[6] = {0x02, 0, 0, 0, 0, 0x01};
int32_t ethernet_unit(const uint8_t* name) {
    return !std::memcmp(name, "eth", 3) && name[3] >= '0' && name[3] <= '2' && !name[4] ? name[3] - '0' : -1;
}
uint16_t last_port = 0;  // ephemeral search position, downward from 0xFFFF to 0xC00F (0x3584A0)

[[noreturn]] void blocked(const char* reason, uint32_t command) {
    std::fprintf(stderr, "[native-blocked] sys_net: %s command=0x%X\n", reason, command);
    std::fflush(stderr); ps3_native_stop();
}
int32_t fail(uint64_t thread, int32_t error) {
    std::lock_guard guard(lock);
    auto& context = contexts[thread];
    context.error = error; context.process = guest_process_current();
    return -error;
}
// Every network call creates the caller's context (0x11B22C).
void touch(uint64_t thread) {
    std::lock_guard guard(lock); contexts[thread].process = guest_process_current();
}
// 0x1273D0: root or authority 0x1070000409000001.
bool privileged() {
    return ppu_process_control_at_least(UINT64_C(0x4000000000000000)) ||
        ppu_process_own_authority() == UINT64_C(0x1070000409000001);
}
uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
void store_be32(uint8_t* p, uint32_t v) { p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16); p[2] = uint8_t(v >> 8); p[3] = uint8_t(v); }
uint64_t be64(const uint8_t* p) { return uint64_t(be32(p)) << 32 | be32(p + 4); }
bool copy_in(void* out, uint64_t address, uint32_t size) {
    if (!address || address > UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(address), size)) return false;
    std::memcpy(out, (guest_process_current() ? guest_process_base() : vm_base) + uint32_t(address), size);
    return true;
}
bool copy_out(uint64_t address, const void* in, uint32_t size) {
    if (!address || address > UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(address), size)) return false;
    ppu_write_coherent(uint32_t(address), in, size);
    return true;
}
// Socket type of a descriptor, or 0 where 0x1233B4 finds none.
int32_t socket_type(uint64_t descriptor) {
    const uint32_t index = uint32_t(descriptor);
    std::lock_guard guard(lock);
    return index < 1024 && sockets[index].open && sockets[index].process == guest_process_current() ? sockets[index].type : 0;
}
Socket socket_state(uint64_t descriptor) {
    std::lock_guard guard(lock); return sockets[uint32_t(descriptor)];
}
// Connection-oriented protocols carry PR_CONNREQUIRED in the 4.93 switch (0x358580, 0x3588C0).
bool connects(int32_t type) { return type == 1 || type == 10; }
// 0x12343C for a socket that never received, connected or failed: only the send
// buffer of a datagram socket is ready.
uint32_t ready(int32_t type, uint32_t events) { return connects(type) ? 0 : events & 4; }

// System-wide text settings of syscall 722: resolver configuration (0x357AB8) and
// the two privileged names behind commands 0x39/0x3B and 0x3A/0x3C.
struct Text { bool set = false; char value[256]{}; };
Text texts[3];
// 0x121BE0: the old text goes first; an unreadable new one reads as ENOMEM (0x121340).
int32_t store_text(Text& text, uint64_t address, uint64_t thread) {
    Text next;
    bool readable = true;
    if (address) {
        next.set = true;
        for (uint32_t i = 0; i < 255; ++i) {
            if (!copy_in(&next.value[i], address + i, 1)) { readable = false; break; }
            if (!next.value[i]) break;
        }
    }
    { std::lock_guard guard(lock); text = readable ? next : Text{}; }
    return readable ? 0 : fail(thread, 12);
}
// 0x121C5C and 0x1219F0: only the resolver text refuses a buffer that is too small.
int32_t load_text(const Text& source, uint64_t address, int32_t size, bool truncate, uint64_t thread) {
    Text text;
    { std::lock_guard guard(lock); text = source; }
    int32_t length = int32_t(std::strlen(text.value)) + 1;
    if (!text.set || (size < length && !truncate)) return fail(thread, 22);
    if (size < length) length = size;
    if (length < 0) blocked("text size needs the kernel copy bound", uint32_t(size));
    return !length || copy_out(address, text.value, uint32_t(length)) ? 0 : fail(thread, 14);
}

int32_t socket_create(const uint64_t* a, uint64_t thread) {
    // 0x125B0C: the process syscall list, a free descriptor (EMFILE 24), then socreate.
    if (!ppu_process_syscall_allowed(713)) return fail(thread, 78);
    const int32_t domain = int32_t(a[0]), type = int32_t(a[1]), protocol = int32_t(a[2]);
    const bool route = domain == 17 && type == 3 && !protocol;  // switch entry 0x3581B8
    // 0x1281FC and 0x128268 find no protocol of the unspecified domain (0x12C160).
    if (domain && !route && (domain != 2 || protocol || (type != 1 && type != 2 && type != 6 && type != 10))) {
        std::fprintf(stderr, "[sys_net] socket domain=%d type=%d protocol=%d\n", domain, type, protocol);
        blocked("socket kind requires audit", uint32_t(type));
    }
    {
        std::unique_lock guard(lock);
        for (uint32_t step = 0; step < 1024; ++step) {
            last_socket = (last_socket + 1) % 1024;
            auto& slot = sockets[last_socket];
            // LV2 closes a process's sockets when it exits.
            if (slot.open && slot.process) {
                if (guest_process_retain(slot.process)) guest_process_release(slot.process);
                else slot.open = false;
            }
            if (slot.open) continue;
            if (!domain) { guard.unlock(); return fail(thread, 43); }
            slot = {}; slot.open = true; slot.type = route ? ROUTE + type : type; slot.process = guest_process_current();
            return int32_t(last_socket);
        }
    }
    return fail(thread, 24);
}

int32_t socket_close(const uint64_t* a, uint64_t thread) {
    if (!socket_type(a[0])) return fail(thread, 9);
    std::lock_guard guard(lock);
    sockets[uint32_t(a[0])] = {};
    return 0;
}

// 0x160DE8: system-wide settings of the peer-to-peer datagram protocol. The peer
// keys (0x802450CB, 0x802450CC) need the kernel's key list and are not answered.
struct Peer { uint8_t key[16]{}, port[2] = {0x0E, 0x4A}, state[16]{}; };
Peer peer;
int32_t peer_ioctl(uint32_t command, uint8_t* block, uint64_t address, uint32_t size, uint64_t thread) {
    {
        std::lock_guard guard(lock);
        switch (command) {
        case 0x200050C8u: std::memset(peer.key, 0, 16); break;            // forget every key
        case 0x802450C9u: std::memcpy(peer.key, block + 16, 16); break;   // the console's own key
        case 0xC02450CAu: std::memcpy(block + 16, peer.key, 16); break;
        case 0x800250CFu: std::memcpy(peer.port, block, 2); break;
        case 0xC00250D0u: std::memcpy(block, peer.port, 2); break;
        case 0x801050CDu:
            if (be32(block + 8)) blocked("peer state timer requires audit", command);
            std::memcpy(peer.state, block, 16); break;
        case 0xC01050CEu: std::memcpy(block, peer.state, 16); break;
        default: blocked("socket ioctl requires audit", command);
        }
    }
    return !(command & 0x40000000u) || copy_out(address, block, size) ? 0 : fail(thread, 14);
}

// Interface requests on lo0: flags at 0x131088, addresses at 0x146F5C. Only the
// VSH's 127.0.0.1 is accepted, so the interface can never reach another host.
int32_t loopback_ioctl(uint32_t command, uint8_t* block) {
    std::lock_guard guard(lock);
    switch (command) {
    case 0xC0206911u: block[16] = uint8_t(loopback.flags >> 8); block[17] = uint8_t(loopback.flags); return 0;
    case 0x80206910u:
        if (!privileged()) blocked("interface change without privilege requires audit", command);
        loopback.flags = uint16_t((loopback.flags & 0x8F52) | ((block[16] << 8 | block[17]) & 0x70AD));
        return 0;
    case 0xC0206921u: case 0xC0206925u: {
        if (!loopback.address) return 49;
        const uint8_t name[16] = {16, 2};
        std::memcpy(block + 16, name, sizeof name);
        // The stored mask is trimmed to its last non-zero byte (0x1462AC).
        if (command == 0xC0206925u) block[16] = 5;
        store_be32(block + 20, command == 0xC0206921u ? loopback.address : loopback.mask);
        return 0;
    }
    case 0x80206919u: case 0x8040691Au: {
        if (!privileged()) blocked("interface change without privilege requires audit", command);
        const uint32_t address = be32(block + 20);
        if (command == 0x80206919u) {
            if (!loopback.address || (block[17] && address != loopback.address)) return 49;
            blocked("removing the loopback address requires audit", command);
        }
        if (block[17] != 2) return 47;
        if (address != LOCALHOST || be32(block + 52) != 0xFF000000 || block[49] != 2)
            blocked("interface address requires audit", address);
        // 0x1468DC raises the interface (0x132688) and adds the host route.
        loopback.address = address; loopback.mask = be32(block + 52); loopback.flags |= 1;
        std::fprintf(stderr, "[sys_net] loopback address 127.0.0.1\n");
        return 0;
    }
    default: blocked("loopback request requires audit", command);
    }
}

// 0x11D49C: a 512-byte traffic profile (interrupt moderation and receive limits), active
// or in one of three slots. Without a link it moves no frame, so only its checks and the
// lock bit are visible; the matching query is not answered.
int32_t ethernet_profile(uint32_t unit, const uint8_t* p) {
    const auto half = [&](uint32_t at) { return uint32_t(p[at] << 8 | p[at + 1]); };
    const auto clear = [&](uint32_t from, uint32_t to) {
        while (from < to) if (p[from++]) return false;
        return true;
    };
    const uint32_t receive = be32(p + 32);
    if (p[0] != 1 || p[1] > 1) return 2;
    if (half(2) > 3 || (be32(p + 8) & 0xFEFEFFFE) || !clear(12, 16) || !clear(0x1D4, 0x200) ||
        half(16) > 100 || half(18) > 8000 || half(20) > 8000 || half(22) > 8000 || half(24) > half(22) ||
        half(26) > 100 || half(28) > 8000 || half(30) > 100 || receive > 0x40000000 || (receive && receive < 0x400) ||
        (half(38) && half(36) > half(38)) || !clear(0xB0, 0xF0) || half(0xF0) > 100 || !clear(0xF2, 0x104) ||
        (half(0x106) && half(0x104) > half(0x106)) || !clear(0x190, 0x1D0)) return 22;
    if (ethernet_locked[unit]) return 17;
    if (!half(2)) ethernet_locked[unit] = (p[9] & 1) != 0;
    return 0;
}

// The same requests on eth0..eth2, which never gain a protocol address: driver part at 0x11FAFC.
int32_t ethernet_ioctl(uint32_t unit, uint32_t command, uint8_t* block) {
    std::lock_guard guard(lock);
    uint16_t& flags = ethernet_flags[unit];
    switch (command) {
    case 0xC0206911u: block[16] = uint8_t(flags >> 8); block[17] = uint8_t(flags); return 0;
    case 0x80206910u:
        if (!privileged()) blocked("interface change without privilege requires audit", command);
        flags = uint16_t((flags & 0x8F52) | ((block[16] << 8 | block[17]) & 0x70AD));
        if (flags & 1) flags |= 0x40;  // the opened port runs with or without a link
        return 0;
    case 0xC020698Cu:                  // hardware address (0x11FE1C)
        block[16] = 6; block[17] = 18;
        std::memcpy(block + 18, ETHERNET_ADDRESS, sizeof ETHERNET_ADDRESS);
        return 0;
    case 0x8020697Fu: {                // frame size (0x11FC40), signed and open to any caller
        const int32_t size = int32_t(be32(block + 16));
        if (size > 1500) return 22;
        ethernet_mtu[unit] = size; return 0;
    }
    case 0x8210698Fu: return ethernet_profile(unit, block + 16);
    case 0xC0206921u: case 0xC0206925u: return 49;
    case 0x80206919u:
        if (!privileged()) blocked("interface change without privilege requires audit", command);
        return 49;
    default: blocked("Ethernet request requires audit", command);
    }
}

int32_t socket_ioctl(const uint64_t* a, uint64_t thread) {
    // 0x123E84: descriptor (EBADF), parameter size (ENOTTY), copy-in (EFAULT), then the group.
    const uint64_t command = a[1];
    const int32_t type = socket_type(a[0]);
    if (!type) return fail(thread, 9);
    const uint32_t size = uint32_t(command >> 16) & 0x1FFF;
    if (size > 0x1000) return fail(thread, 25);
    uint8_t block[0x1000]{};
    if ((command & 0x80000000u) && size && !copy_in(block, a[2], size)) return fail(thread, 14);
    if (type == 6 && (uint32_t(command) >> 8 & 0xFF) == 'P') return peer_ioctl(uint32_t(command), block, a[2], size, thread);
    // 0x1309B0: interface requests look the interface up first (0x12F450) and report
    // ENXIO without one. Listing and cloning requests take other paths there.
    if ((uint32_t(command) >> 8 & 0xFF) != 'i' || command == 0xC0106914u || command == 0xC0106924u ||
        command == 0x80206979u || command == 0x8020697Au || command == 0xC0106978u || (block[0] >= '0' && block[0] <= '9'))
        blocked("socket ioctl requires audit", uint32_t(command));
    const int32_t unit = ethernet_unit(block);
    if (unit < 0 && std::strncmp(reinterpret_cast<const char*>(block), "lo0", 16)) return fail(thread, 6);
    const int32_t error = unit < 0 ? loopback_ioctl(uint32_t(command), block) : ethernet_ioctl(uint32_t(unit), uint32_t(command), block);
    if (error) return fail(thread, error);
    return !(command & 0x40000000u) || copy_out(a[2], block, size) ? 0 : fail(thread, 14);
}

// 0x149BC8: a peer needs a port, then a source address. 0x1490BC finds only the
// loopback one and answers EADDRNOTAVAIL (49) for every other destination.
int32_t source_error(const uint8_t* name, const Socket& socket) {
    if (name[1] != 2) return 47;
    uint32_t address;
    { std::lock_guard guard(lock); address = loopback.address; }
    if (!address || !(name[2] << 8 | name[3])) return 49;
    const uint32_t peer = be32(name + 4);
    if (!peer || peer >> 24 == 127) blocked("loopback traffic requires audit", peer);
    if (socket.address) blocked("traffic from a bound address requires audit", peer);
    return 49;
}

// 0x149704: address, port and conflicts of a local name; port zero takes an ephemeral one.
int32_t socket_bind(uint32_t descriptor, const uint8_t* name, uint32_t size) {
    std::lock_guard guard(lock);
    Socket& socket = sockets[descriptor];
    if (!loopback.address) return 49;
    if (socket.port || socket.address || (name && size != 16)) return 22;
    if (name && name[1] != 2) return 47;
    const uint32_t address = name ? be32(name + 4) : 0;
    uint16_t port = name ? uint16_t(name[2] << 8 | name[3]) : 0;
    if ((address >> 28) == 14) blocked("multicast local name requires audit", address);
    if (address && address != loopback.address) return 49;
    if (port && port < 1024 && port != 68) blocked("reserved port requires audit", port);
    if (port >= 0xC000 && port <= 0xC00E && !privileged()) return 13;
    const auto taken = [&](uint16_t number) {
        for (const Socket& other : sockets)
            if (other.open && other.type == socket.type && other.port == number) {
                if (name && port && (other.reuse || socket.reuse || other.address != address))
                    blocked("shared port requires audit", number);
                return true;
            }
        return false;
    };
    if (port) { if (taken(port)) return 48; }
    else {
        for (uint32_t step = 0; step < 0x3FF1 && !port; ++step) {
            last_port = last_port > 0xC00F ? uint16_t(last_port - 1) : uint16_t(0xFFFF);
            if (!taken(last_port)) port = last_port;
        }
        if (!port) return 35;
    }
    socket.address = address; socket.port = port;
    return 0;
}

// 0x1259FC and 0x1254A4: name and length, descriptor, copy-in, then the protocol.
int32_t socket_name(bool connect, const uint64_t* a, uint64_t thread) {
    const uint32_t size = uint32_t(a[2]);
    if (!a[1] || size <= 15) return fail(thread, 22);
    const int32_t type = socket_type(a[0]);
    if (!type) return fail(thread, 9);
    uint8_t name[4096];
    if (size > sizeof name) return fail(thread, 22);
    if (!copy_in(name, a[1], size)) return fail(thread, 14);
    if (type != 1 && type != 2) blocked("socket address requires audit", uint32_t(type));
    if (!connect) {
        const int32_t error = socket_bind(uint32_t(a[0]), name, size);
        return error ? fail(thread, error) : 0;
    }
    const Socket socket = socket_state(a[0]);
    if (socket.listening) blocked("connecting a listening socket requires audit", uint32_t(a[0]));
    if (size != 16) return fail(thread, 22);
    return fail(thread, source_error(name, socket));
}

// 0x125974 and 0x12BEB4: a listening stream takes an ephemeral port when it has none.
int32_t socket_listen(const uint64_t* a, uint64_t thread) {
    if (int32_t(a[1]) <= 0) return fail(thread, 22);
    const int32_t type = socket_type(a[0]);
    if (!type) return fail(thread, 9);
    if (type != 1) blocked("listen on this socket kind requires audit", uint32_t(type));
    if (!socket_state(a[0]).port)
        if (const int32_t error = socket_bind(uint32_t(a[0]), nullptr, 0)) return fail(thread, error);
    std::lock_guard guard(lock);
    sockets[uint32_t(a[0])].listening = true;
    return 0;
}

int32_t wait_ticks(int32_t ticks, uint64_t thread);

// 0x1256B8: nothing can connect, so accept ends only with an abort.
int32_t socket_accept(const uint64_t* a, uint64_t thread) {
    uint8_t size[4];
    const bool sized = a[2] && copy_in(size, a[2], 4);
    if (a[2] && !sized) blocked("accept with an unreadable size; 4.93 dereferences it", uint32_t(a[2]));
    if ((a[1] && !a[2]) || (sized && be32(size) <= 15)) return fail(thread, 22);
    const int32_t type = socket_type(a[0]);
    if (!type) return fail(thread, 9);
    if (!connects(type)) return fail(thread, 45);
    const Socket socket = socket_state(a[0]);
    if (!socket.listening) return fail(thread, 22);
    if (socket.nonblocking) return fail(thread, 35);
    const int32_t error = wait_ticks(-1, thread);
    return fail(thread, error);
}

int32_t socket_option(const uint64_t* a, uint64_t thread) {
    // 0x125280 and 0x12B378 (SOL_SOCKET), 0x14EC10 and 0x14E414 (IP level).
    const uint32_t level = uint32_t(a[1]), name = uint32_t(a[2]), size = uint32_t(a[4]);
    if (!a[3]) return fail(thread, 22);
    const int32_t type = socket_type(a[0]);
    if (!type) return fail(thread, 9);
    if (size > 0x800) return fail(thread, 22);
    uint8_t value[0x800]{};
    if (size && !copy_in(value, a[3], size)) return fail(thread, 14);
    const int32_t word = int32_t(be32(value));
    if (level == 0xFFFF) switch (name) {
    case 0x80:
        if (size != 8) return fail(thread, 22);
        return int32_t(be32(value + 4)) < 0 || int32_t(be32(value + 4)) > INT32_MAX / 1000 ? fail(thread, 33) : 0;
    case 0x1: case 0x4: case 0x8: case 0x10: case 0x20: case 0x40: case 0x100: case 0x200: case 0x400:
    case 0x800: case 0x1000: case 0x2000: case 0x8000: case 0x1100:
        if (size < 4) return fail(thread, 22);
        if (name == 0x1100) { std::lock_guard guard(lock); sockets[uint32_t(a[0])].nonblocking = word != 0; }
        if (name == 0x4 || name == 0x200) { std::lock_guard guard(lock); sockets[uint32_t(a[0])].reuse |= word != 0; }
        return 0;
    case 0x1001: case 0x1002:
        if (size < 4 || word <= 0) return fail(thread, 22);
        // 0x12D96C compares with a boot-computed share of the 0x90000-byte maximum.
        if (word > 0x90000) return fail(thread, 55);
        if (word > 0x40000) blocked("socket buffer size needs the kernel's computed limit", uint32_t(word));
        if (name == 0x1001) { std::lock_guard guard(lock); sockets[uint32_t(a[0])].send_limit = uint32_t(word); }
        return 0;
    case 0x1003: case 0x1004: return size < 4 || word <= 0 ? fail(thread, 22) : 0;
    case 0x1005: case 0x1006: {
        if (size < 16) return fail(thread, 22);
        const int64_t ticks = int64_t(be64(value + 8)) / 1000;
        const int64_t seconds = int64_t(be64(value));
        if ((INT32_MAX - ticks) / 1000 < seconds) return fail(thread, 33);
        if (name == 0x1006) {
            std::lock_guard guard(lock);
            const int32_t total = int32_t(seconds * 1000 + ticks);
            sockets[uint32_t(a[0])].receive_ticks = total ? total : be64(value + 8) != 0;
        }
        return 0;
    }
    case 0x1101: return size < 4 || word < 0 || word > 31 ? fail(thread, 22) : 0;
    default: return fail(thread, 42);
    }
    if (type >= ROUTE) blocked("routing socket option requires audit", level);
    if (level == 6 && type == 1) {
        // 0x15CC58: TCP_NODELAY only sets a flag; the others need connection defaults.
        if (name == 1) return size < 4 ? fail(thread, 22) : 0;
        if (name && name < 5) blocked("TCP option requires audit", name);
        return fail(thread, 42);
    }
    if (level && type != 2) blocked("socket option level requires audit", level);
    if (level) return fail(thread, 22);  // 0x14EC44
    const uint8_t* bytes = value;
    uint32_t length = size;
    // 0x1253FC narrows a word-sized multicast TTL or loop value to one byte.
    if ((name == 10 || name == 11) && size == 4 && uint32_t(word) <= 0xFF) { bytes = value + 3; length = 1; }
    switch (name) {
    case 9:
        if (length == 4 && uint32_t(word) == LOCALHOST) blocked("loopback multicast requires audit", name);
        return length != 4 ? fail(thread, 22) : word ? fail(thread, 49) : 0;
    case 10: return length != 1 ? fail(thread, 22) : 0;
    case 11: return length != 1 || bytes[0] > 1 ? fail(thread, 22) : 0;
    case 12: case 13:
        // No route leads to the group, so no interface can join it or leave it.
        if (length == 8 && be32(bytes + 4) == LOCALHOST) blocked("loopback multicast requires audit", name);
        return length != 8 || (bytes[0] & 0xF0) != 0xE0 ? fail(thread, 22) : fail(thread, 49);
    case 3: case 4: case 5: case 6: case 7: case 8: case 20: case 23: case 26:
        return size != 4 ? fail(thread, 22) : 0;  // 0x14EDD8 stores a word in the protocol block
    case 1: case 19: blocked("IP option requires audit", name);
    default: return fail(thread, 42);
    }
}

// 0x142370: the interface list. Each record is written only while everything so far
// fits; the header words are flags, index and metric.
std::vector<uint8_t> interface_list(uint32_t family, uint32_t index) {
    Loopback state;
    uint16_t flags[3];
    int32_t mtu[3];
    {
        std::lock_guard guard(lock); state = loopback;
        std::memcpy(flags, ethernet_flags, sizeof flags); std::memcpy(mtu, ethernet_mtu, sizeof mtu);
    }
    std::vector<uint8_t> list;
    const auto header = [&](uint8_t* out, uint16_t length, uint8_t type, uint32_t names, uint32_t bits, uint8_t number) {
        store_be32(out, uint32_t(length) << 16 | 3u << 8 | type);
        store_be32(out + 4, names); store_be32(out + 8, bits); out[13] = number;
    };
    // Type, address and header lengths, MTU and rate (doublewords at +8 and +24), then the
    // link name (0x13077C): length, family 18, index, type, name and address lengths.
    const auto link = [&](uint8_t number, uint16_t bits, uint8_t type, int32_t size, const char* name) {
        if (index && index != number) return;
        const size_t at = list.size(), letters = std::strlen(name);
        list.resize(at + 176);
        uint8_t* out = &list[at];
        header(out, 176, 15, 1u << 4, uint32_t(int32_t(int16_t(bits))), number);
        out[16] = type; store_be32(out + 24, uint32_t(size >> 31)); store_be32(out + 28, uint32_t(size));
        out[152] = 24; out[153] = 18; out[155] = number; out[156] = type; out[157] = uint8_t(letters);
        std::memcpy(out + 160, name, letters);
        if (type != 6) return;
        out[17] = out[158] = 6; out[18] = 14; store_be32(out + 44, 10000000);  // 0x131898
        std::memcpy(out + 160 + letters, ETHERNET_ADDRESS, 6);
    };
    link(1, state.flags, 24, 0x8170, "lo0");
    if (!list.empty() && state.address && (!family || family == 2)) {
        // Trimmed netmask (0x1462AC), the address, and itself as the far end.
        uint8_t entry[60]{};
        header(entry, sizeof entry, 12, 1u << 2 | 1u << 5 | 1u << 7, 1, 1);
        entry[20] = 8; entry[21] = 2; store_be32(entry + 24, state.mask);
        while (entry[20] > 4 && !entry[19 + entry[20]]) --entry[20];
        for (uint32_t at : {28u, 44u}) { entry[at] = 16; entry[at + 1] = 2; store_be32(entry + at + 4, state.address); }
        list.insert(list.end(), entry, entry + sizeof entry);
    }
    link(2, flags[0], 6, mtu[0], "eth0");
    link(3, flags[1], 6, mtu[1], "eth1");
    link(4, flags[2], 6, mtu[2], "eth2");
    return list;
}

// 0x11B09C: no event can reach an offline socket, so a wait only ends with its
// timeout or with an abort, which returns EINTR (4). Ticks are milliseconds in
// 4.93; a negative count waits without a limit.
int32_t wait_ticks(int32_t ticks, uint64_t thread) {
    if (!ticks) return 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ticks);
    ppu_thread_note_block(thread);
    ppu_scheduler_block_current();
    std::unique_lock guard(lock);
    const auto aborted = [&] { return contexts[thread].aborted; };
    if (ticks < 0) abort_raised.wait(guard, aborted);
    else if (!abort_raised.wait_until(guard, deadline, aborted)) return 0;
    contexts[thread].aborted = false;
    return 4;
}

// 0x141740 handles routing messages. The original VSH adds one route: it rejects the
// rest of 127.0.0.0/8 through the loopback address (0x324924). Others are not audited.
int32_t route_send(const uint64_t* a, uint64_t thread) {
    uint8_t message[168]{};
    const uint32_t size = uint32_t(a[2]);
    const auto name = [&](uint32_t at, uint32_t address) {
        return message[at] == 16 && message[at + 1] == 2 && be32(message + at + 4) == address;
    };
    if (a[4] || a[3] || size != sizeof message || !copy_in(message, a[1], size) ||
        be32(message) != (size << 16 | 0x301) || be32(message + 8) != 0x80B || be32(message + 12) != 7 ||
        !name(120, 0x7F000000) || !name(136, LOCALHOST) || !name(152, 0xFF000000)) {
        std::fprintf(stderr, "[sys_net] routing message size=%u words=%08X %08X %08X %08X\n", size,
            be32(message), be32(message + 4), be32(message + 8), be32(message + 12));
        blocked("routing message requires audit", message[3]);
    }
    std::lock_guard guard(lock);
    if (loopback.address != LOCALHOST) blocked("route without its gateway requires audit", 1);
    if (loopback.routes) { contexts[thread].error = 17; return -17; }  // EEXIST
    loopback.routes = 1;
    std::fprintf(stderr, "[sys_net] loopback route added\n");
    return int32_t(size);
}

// 0x125094, 0x124E14 and sosend (0x12C168): arguments, descriptor, address, then
// the socket. A destination needs a source address, so 0x149BC8 refuses it with 49.
int32_t socket_send(const uint64_t* a, uint64_t thread) {
    const uint32_t name_size = uint32_t(a[5]);
    if (!a[1]) return fail(thread, 22);
    const int32_t type = socket_type(a[0]);
    if (!type) return fail(thread, 9);
    if (a[2] > INT32_MAX) return fail(thread, 22);
    uint8_t name[4096];
    if (a[4]) {
        if (name_size <= 11 || name_size > sizeof name) return fail(thread, 22);
        if (!copy_in(name, a[4], name_size)) return fail(thread, 14);
    }
    if (type == ROUTE + 3) return route_send(a, thread);
    if (type != 1 && type != 2) blocked("send on this socket kind requires audit", uint32_t(type));
    const Socket socket = socket_state(a[0]);
    if (socket.send_closed) return fail(thread, 32);
    if (connects(type)) return fail(thread, 57);
    if (!a[4]) return fail(thread, 39);
    const uint32_t size = uint32_t(a[2]);
    if (size > socket.send_limit) return fail(thread, 40);
    if (size && !ps3_native_guest_range_backed(uint32_t(a[1]), size)) return fail(thread, 14);
    if (name_size != 16) return fail(thread, 22);
    return fail(thread, source_error(name, socket));
}

// 0x12481C, 0x12447C and soreceive (0x12C920) on a socket that nothing can reach.
int32_t socket_receive(const uint64_t* a, uint64_t thread) {
    if (!a[1] || !a[2] || (a[4] && !a[5])) return fail(thread, 22);
    uint8_t name_size[4];
    if (a[4] && !copy_in(name_size, a[5], 4)) return fail(thread, 14);
    const int32_t type = socket_type(a[0]);
    if (!type) return fail(thread, 9);
    if (a[2] > INT32_MAX) return fail(thread, 22);
    if (type != 1 && type != 2) blocked("receive on this socket kind requires audit", uint32_t(type));
    if (a[3] & 1) blocked("out-of-band receive requires audit", uint32_t(a[3]));
    const Socket socket = socket_state(a[0]);
    if (socket.receive_closed) {
        const uint8_t none[4]{};
        return a[4] && !copy_out(a[5], none, 4) ? fail(thread, 14) : 0;
    }
    if (connects(type)) return fail(thread, 57);
    if (socket.nonblocking || (a[3] & 0x80)) return fail(thread, 35);
    const int32_t error = wait_ticks(socket.receive_ticks ? socket.receive_ticks : -1, thread);
    return fail(thread, error ? error : 35);  // 0x11B11C: a timeout reads as EWOULDBLOCK
}

// 0x1242C4 and 0x148EB8: the local name; an unbound Internet socket has port and address zero.
int32_t socket_own_name(const uint64_t* a, uint64_t thread) {
    uint8_t size[4];
    if (!a[1] || !a[2]) return fail(thread, 22);
    if (!copy_in(size, a[2], 4)) blocked("socket name with an unreadable size; 4.93 dereferences it", uint32_t(a[2]));
    if (be32(size) <= 15) return fail(thread, 22);
    const int32_t type = socket_type(a[0]);
    if (!type) return fail(thread, 9);
    if (type != 1 && type != 2) blocked("name of this socket kind requires audit", uint32_t(type));
    const Socket socket = socket_state(a[0]);
    uint8_t name[16] = {16, 2, uint8_t(socket.port >> 8), uint8_t(socket.port)};
    store_be32(name + 4, socket.address);
    const uint8_t length[4] = {0, 0, 0, 16};
    return copy_out(a[1], name, 16) && copy_out(a[2], length, 4) ? 0 : fail(thread, 14);
}

// 0x125434 and soshutdown (0x12B8D0); 0x15E510 succeeds for a datagram socket.
int32_t socket_shutdown(const uint64_t* a, uint64_t thread) {
    const int32_t type = socket_type(a[0]);
    const uint32_t how = uint32_t(a[1]);
    if (!type) return fail(thread, 9);
    if (how > 2) return fail(thread, 22);
    if (type != 2) blocked("shutdown of this socket kind requires audit", uint32_t(type));
    std::lock_guard guard(lock);
    if (how != 1) sockets[uint32_t(a[0])].receive_closed = true;
    if (how != 0) sockets[uint32_t(a[0])].send_closed = true;
    return 0;
}

// Readiness of an open descriptor; the closed directions of 0x12343C are not audited.
uint32_t descriptor_ready(uint32_t descriptor, int32_t type, uint32_t events) {
    const Socket socket = socket_state(descriptor);
    if (socket.send_closed || socket.receive_closed) blocked("readiness after shutdown requires audit", descriptor);
    return ready(type, events);
}

int32_t socket_poll(const uint64_t* a, uint64_t thread) {
    // 0x12691C: poll descriptors of 8 bytes; error and hang-up are always requested.
    const int32_t count = int32_t(a[1]), timeout = int32_t(a[2]);
    if (!a[0] || count <= 0) return fail(thread, 22);
    if (count > 0x1000) blocked("poll list size needs the kernel allocation bound", uint32_t(count));
    std::vector<uint8_t> list(size_t(count) * 8);
    if (!copy_in(list.data(), a[0], uint32_t(list.size()))) return fail(thread, 14);
    int32_t found = 0;
    for (uint8_t* entry = list.data(); entry != list.data() + list.size(); entry += 8) {
        uint32_t result = 0;
        const int32_t descriptor = int32_t(be32(entry));
        if (descriptor >= 0) {
            const int32_t type = socket_type(uint32_t(descriptor));
            result = type ? descriptor_ready(uint32_t(descriptor), type, be32(entry + 4) >> 16) : 0x20;
        }
        entry[6] = uint8_t(result >> 8); entry[7] = uint8_t(result);
        if (result) ++found;
    }
    const int32_t error = found ? 0 : wait_ticks(timeout < 0 ? -1 : timeout, thread);
    const bool stored = copy_out(a[0], list.data(), uint32_t(list.size()));
    if (error) return fail(thread, error);
    return stored ? found : fail(thread, 14);
}

int32_t socket_select(const uint64_t* a, uint64_t thread) {
    // 0x12364C: count, 16-byte timeout, three sets of 32-bit words, scan, wait.
    const int32_t count = int32_t(a[0]);
    if (uint32_t(count) - 1 > 0x3FF) return fail(thread, 22);
    int32_t ticks = -1;
    if (a[4]) {
        uint8_t time[16];
        if (!copy_in(time, a[4], sizeof time)) return fail(thread, 14);
        const int64_t micros = int64_t(be64(time + 8));
        ticks = int32_t(uint32_t(be64(time)) * 1000u + uint32_t(micros / 1000));
        if (!ticks && micros) ticks = 1;
    }
    const uint32_t words = uint32_t(count + 31) / 32;
    uint8_t in[3][128]{}, out[3][128]{};
    for (uint32_t set = 0; set < 3; ++set)
        if (a[1 + set] && !copy_in(in[set], a[1 + set], words * 4)) return fail(thread, 14);
    static constexpr uint32_t events[3] = {0x58, 0x1C, 0x80};  // 0x2DD3E8
    int32_t found = 0, error = 0;
    for (uint32_t set = 0; set < 3 && !error; ++set)
        for (int32_t fd = 0; fd < count && !error; ++fd) {
            const uint32_t byte = uint32_t(fd) / 32 * 4 + 3 - uint32_t(fd) % 32 / 8;
            const uint8_t bit = uint8_t(1u << (fd % 8));
            if (!(in[set][byte] & bit)) continue;
            const int32_t type = socket_type(uint32_t(fd));
            if (!type) error = 9;
            else if (descriptor_ready(uint32_t(fd), type, events[set])) { out[set][byte] |= bit; ++found; }
        }
    if (!error && !found) error = wait_ticks(ticks, thread);
    // The sets are copied back on every path and a failure there is ignored (0x1237BC).
    for (uint32_t set = 0; set < 3; ++set) if (a[1 + set] && !copy_out(a[1 + set], out[set], words * 4)) break;
    return error ? fail(thread, error) : found;
}
}

extern "C" int32_t ps3_native_net_infoctl(uint64_t command, uint64_t arguments, uint64_t thread) {
    // 4.93 0x121734: the process syscall list first (0x127800, ENOSYS 78),
    // then a 32-byte copy-in (EFAULT 14), then the command table for 4..0x64.
    if (!ppu_process_syscall_allowed(722)) return fail(thread, 78);
    if (arguments > UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(arguments), 32)) return fail(thread, 14);
    uint8_t block[32];
    std::memcpy(block, (guest_process_current() ? guest_process_base() : vm_base) + uint32_t(arguments), sizeof block);
    const uint32_t code = uint32_t(command);
    if (code - 4 > 0x60) return fail(thread, 22);
    switch (code) {
    case 0x35: {
        // 0x121BB4 -> 0x11B044 -> 0x127160: bind a mutex (type 0x85) and a
        // condition (type 0x86) to the calling thread's context, replacing any
        // earlier pair (0x1270B4). An unknown id panics the kernel there.
        const uint32_t mutex = be32(block), cond = be32(block + 4);
        if (!sys_mutex_handle_live(mutex) || !sys_cond_handle_live(cond))
            blocked("notification pair names a missing object; 4.93 panics", code);
        std::lock_guard guard(lock);
        auto& context = contexts[thread];
        context.mutex = mutex; context.cond = cond; context.process = guest_process_current();
        std::fprintf(stderr, "[sys_net] thread notification mutex=0x%X cond=0x%X\n", mutex, cond);
        return 0;
    }
    case 0x34: return store_text(texts[0], be64(block), thread);
    case 0x9: return load_text(texts[0], be64(block), int32_t(be32(block + 8)), false, thread);
    case 0x39: case 0x3A: case 0x3B: case 0x3C: {
        // 0x1273D0 guards both names; a refusal reads as EINVAL here.
        if (!privileged()) return fail(thread, 22);
        Text& text = texts[code & 1 ? 1 : 2];
        return code < 0x3B ? store_text(text, be64(block), thread)
                           : load_text(text, be64(block), int32_t(be32(block + 8)), true, thread);
    }
    case 0x37: case 0x38: {
        // 0x11D388 connects one event queue to an Ethernet interface and 0x11D288 lets it go;
        // 0x11DB74 reports link and radio changes to it. An unplugged port has none to report.
        // An unknown queue panics the kernel at 0x126FD0.
        uint8_t name[16]{};
        const uint64_t queue = be64(block);
        const int32_t unit = copy_in(name, be64(block + 16), sizeof name) ? ethernet_unit(name) : -1;
        if (unit < 0) return fail(thread, 22);
        if (code == 0x37) {
            bool busy;
            { std::lock_guard guard(lock); busy = ethernet_watched[unit]; }
            if (busy || queue == UINT32_MAX) return fail(thread, 22);
            if (!sys_event_queue_owned_generation(uint32_t(queue))) blocked("interface events name a missing queue; 4.93 panics", code);
        }
        std::lock_guard guard(lock);
        ethernet_watched[unit] = code == 0x37;
        return 0;
    }
    case 0x4: case 0x5: case 0x6: case 0x7: case 0x8: case 0xA: case 0xB: case 0x64:
        blocked("control command requires audit", code);
    default:
        // Every other slot of the 4.93 table reaches the EINVAL path at 0x121960.
        return fail(thread, 22);
    }
}

extern "C" int32_t ps3_native_net_eurus(uint64_t command, uint64_t buffer, uint64_t size, uint64_t thread) {
    // 4.93 0x1211CC: root or authority 0x1070000409000001 (0x1273D0, EACCES 13).
    if (!privileged()) return fail(thread, 13);
    if (!buffer) return 0;  // no buffer: nothing is posted
    const uint32_t code = uint32_t(command);
    if (!size || size > 0x10000) blocked("Eurus command buffer size needs the kernel allocation bound", code);
    if (buffer > UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(buffer), uint32_t(size))) return fail(thread, 14);
    // 0x1037 posts a link state to the stack (0x11CBE4) even when the command fails.
    if (code == 0x1037) blocked("Eurus link state notification requires audit", code);
    // 0xA21B0: with no Eurus wireless device registered the command is refused
    // with 0x8001000C; the unchanged buffer is copied back (0x120BE4).
    std::fprintf(stderr, "[sys_net] Eurus command=0x%X size=%llu: no wireless device\n", code, (unsigned long long)size);
    return int32_t(0x8001000C);
}

extern "C" int32_t ps3_native_net_sysctl(uint64_t name, uint64_t count, uint64_t old, uint64_t old_size,
    uint64_t new_value, uint64_t new_size, uint64_t thread) {
    (void)new_size;
    // 4.93 0x12674C, the BSD sysctl: 64-bit old size, then 2..12 name words.
    const auto readable = [](uint64_t address, uint32_t size) {
        return address <= UINT32_MAX && ps3_native_guest_range_backed(uint32_t(address), size);
    };
    const uint8_t* base = guest_process_current() ? guest_process_base() : vm_base;
    const uint32_t words = uint32_t(count);
    if (old_size && !readable(old_size, 8)) return fail(thread, 14);
    if (words - 2 > 10) return fail(thread, 22);
    if (!readable(name, words * 4)) return fail(thread, 14);
    uint32_t mib[12]{};
    for (uint32_t i = 0; i < words; ++i) mib[i] = be32(base + uint32_t(name) + i * 4);
    if (mib[0] != 4) return fail(thread, 45);           // CTL_NET only
    if (words == 2) return fail(thread, 21);
    if (!mib[1]) blocked("sysctl name without a protocol family requires audit", mib[2]);
    if (words == 3) return fail(thread, 21);
    if (mib[1] != 17) return fail(thread, 42);          // PF_ROUTE only
    if (new_value) return fail(thread, 1);              // 0x142160
    if (words != 6) return fail(thread, 22);
    // Operation 4 (0x142370) walks the interface list; 1 and 2 (0x142298) walk the
    // routing tables, empty until lo0 has its address. Any other is EINVAL.
    if (mib[4] != 1 && mib[4] != 2 && mib[4] != 4) return fail(thread, 22);
    if (!old_size) blocked("sysctl interface list without a size; 4.93 dereferences it", mib[4]);
    std::vector<uint8_t> list;
    if (mib[4] == 4) list = interface_list(mib[3], mib[5]);
    else {
        bool routes;
        { std::lock_guard guard(lock); routes = loopback.address != 0; }
        // The VSH dumps gateway (2) and link-layer (0x400) routes; the host route is neither.
        if (routes && !(mib[4] == 2 && mib[5] == 0x400)) {
            std::fprintf(stderr, "[sys_net] route list family=%u operation=%u flags=0x%X\n", mib[3], mib[4], mib[5]);
            blocked("routing table dump requires audit", mib[5]);
        }
    }
    // 0x14233C: whole records that fit are stored; without a buffer the size gets a tenth more.
    const int64_t room = int64_t(be64(base + uint32_t(old_size)));
    uint32_t used = 0;
    int32_t error = 0;
    if (old) {
        for (uint32_t at = 0; at < list.size();) {
            const uint32_t length = uint32_t(list[at]) << 8 | list[at + 1];
            if (int64_t(at + length) > room) { error = 12; break; }
            if (!readable(old + at, length)) return fail(thread, 14);
            ppu_write_coherent(uint32_t(old) + at, list.data() + at, length);
            used = at += length;
        }
    } else used = uint32_t(list.size() * 11 / 10);
    uint8_t stored[8]{};
    store_be32(stored + 4, used);
    ppu_write_coherent(uint32_t(old_size), stored, sizeof stored);
    std::fprintf(stderr, "[sys_net] sysctl operation %u: %u bytes\n", mib[4], used);
    return error ? fail(thread, error) : 0;
}

extern "C" int32_t ps3_native_net_abort(uint64_t selector, uint64_t first, uint64_t second, uint64_t thread) {
    // 4.93 0x121D60 dispatches selectors 0..4 (low word) and sets EINVAL otherwise.
    const uint32_t code = uint32_t(selector);
    if (code > 4) return fail(thread, 22);
    if (code == 0) {
        // 0x126348 wakes the threads blocked on one socket; offline none ever is.
        return fail(thread, socket_type(first) ? 14 : 9);
    }
    if (code < 4) {
        // Thread selectors reach only contexts of the calling process.
        std::unique_lock guard(lock);
        const auto target = contexts.find(first);
        const bool found = target != contexts.end() && target->second.process == guest_process_current();
        if (code == 3) {  // 0x11ADF8 releases the context and returns how many it released
            if (found) contexts.erase(target);
            return found;
        }
        if (code == 2) {  // 0x11A7F4 withdraws a pending abort and returns its bit
            if (!found || !target->second.aborted) return 0;
            target->second.aborted = false;
            return 8;
        }
        // 0x1262F0: bit 0 restricts the abort to a name server wait, which never exists offline.
        if (found && !(second & 1)) {
            target->second.aborted = true;
            abort_raised.notify_all();
            return 0;
        }
        guard.unlock();
        return fail(thread, found ? 2 : 14);
    }
    {
        // 0x123C94 closes every socket the calling process owns among the 1024
        // descriptors and returns how many it closed.
        std::lock_guard guard(lock);
        int32_t closed = 0;
        for (auto& slot : sockets)
            if (slot.open && slot.process == guest_process_current()) { slot = {}; ++closed; }
        std::fprintf(stderr, "[sys_net] close all process sockets: %d closed\n", closed);
        return closed;
    }
}

extern "C" int32_t ps3_native_net_socket(uint32_t number, const uint64_t arguments[6], uint64_t thread) {
    touch(thread);
    switch (number) {
    case 700: return socket_accept(arguments, thread);
    case 701: return socket_name(false, arguments, thread);
    case 702: return socket_name(true, arguments, thread);
    case 704: return socket_own_name(arguments, thread);
    case 706: return socket_listen(arguments, thread);
    case 707: return socket_receive(arguments, thread);
    case 710: return socket_send(arguments, thread);
    case 712: return socket_shutdown(arguments, thread);
    case 711: return socket_option(arguments, thread);
    case 713: return socket_create(arguments, thread);
    case 714: return socket_close(arguments, thread);
    case 715: return socket_poll(arguments, thread);
    case 716: return socket_select(arguments, thread);
    case 724: return socket_ioctl(arguments, thread);
    default:
        std::fprintf(stderr, "[sys_net] socket call %u args=%llX,%llX,%llX,%llX,%llX,%llX\n", number,
            (unsigned long long)arguments[0], (unsigned long long)arguments[1], (unsigned long long)arguments[2],
            (unsigned long long)arguments[3], (unsigned long long)arguments[4], (unsigned long long)arguments[5]);
        blocked("socket call requires audit", number);
    }
}

extern "C" int32_t ps3_native_net_control(uint64_t name, uint64_t command, uint64_t buffer, uint64_t size, uint64_t thread) {
    // 4.93 0x121554: the process syscall list, an optional device name (an unreadable
    // one counts as none), then the copy-in of a buffer with a positive size.
    if (!ppu_process_syscall_allowed(723)) return fail(thread, 78);
    touch(thread);
    const int32_t bytes = int32_t(size);
    if (buffer && bytes > 0) {
        if (bytes > 0x10000) blocked("network control buffer size needs the kernel allocation bound", uint32_t(command));
        if (buffer > UINT32_MAX || !ps3_native_guest_range_backed(uint32_t(buffer), uint32_t(bytes))) return fail(thread, 14);
    }
    // 0x11FEF8 looks the Ethernet interface up (0x11C7B8) and returns -1 without one, before
    // the command; no errno is set and the buffer keeps its bytes.
    uint8_t device[16]{};
    if (!name || !copy_in(device, name, sizeof device) || ethernet_unit(device) < 0) return -1;
    switch (uint32_t(command)) {
    case 0x80020001u: {  // link speed and duplex (0xA25A4), zero without a link
        const uint8_t none[8]{};
        if (!buffer || (bytes != 4 && bytes != 8)) return int32_t(0x80010002u);
        return copy_out(buffer, none, uint32_t(bytes)) ? 0 : fail(thread, 14);
    }
    case 0x81020000u: {  // link mode (0xA2B54): automatic or one speed and duplex
        uint8_t word[4];
        if (!buffer || bytes != 4 || !copy_in(word, buffer, 4)) return int32_t(0x80010002u);
        const uint32_t mode = be32(word);
        return mode <= 128 && mode != 64 && !(mode & (mode - 1)) ? 0 : int32_t(0x80010002u);
    }
    default: blocked("Ethernet control requires audit", uint32_t(command));
    }
}
