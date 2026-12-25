// Network: XNet link / address and Winsock UDP sockets (docs/phase3-playable.md, milestone 7).
//
// graphics.ini SystemLinkOffline = off: no network, as Xenia without one. The
// link is down (XNetGetEthernetLinkStatus 0), every socket call fails with WSAENETDOWN, and
// System Link reports "No network connection found.".
//
// SystemLinkOffline = on (the default, the owner's choice): a virtual LAN inside this
// process, so System Link can be hosted alone. The title sees a cable and the private address
// 192.168.77.2 on a virtual adapter.
// UDP sockets are virtual: no host socket is ever opened, and a datagram sent to this machine
// (its own address, 127.0.0.1) or to a broadcast address is queued on every virtual socket
// bound to the destination port. A datagram to any other address is dropped, as it would be on
// a LAN with no such host. Nothing is sent outside the PC. VDP sockets are datagram sockets
// too; TCP sockets are not offered.
//
// Title code (every Winsock call goes through a wrapper that passes caller = 1: sub_82686E10
// socket, ..E28 closesocket, ..E38 ioctlsocket, ..E50 setsockopt, ..E70 getsockname, ..E88 bind,
// ..EE0 select, ..F18 recvfrom, ..F50 sendto, ..F78 WSAGetLastError, ..F88 __WSAFDIsSet;
// XNet: sub_82687150 XNetGetTitleXnAddr, sub_82687160 XNetGetEthernetLinkStatus,
// sub_82687078 XNetXnAddrToInAddr, sub_82687068 XNetRegisterKey, sub_82687090
// XNetInAddrToString, sub_826870A8 XNetGetConnectStatus). The game socket is made by
// sub_821D1280: `li r5,17 / li r4,2 / li r3,2 / bl socket` (UDP), sub_822CE550 (FIONBIO 1),
// `li r7,4 / addi r6,r1,80 / li r5,4 / ori r4,r4,65535 / bl setsockopt` (SOL_SOCKET, option 4,
// value 1), bind, getsockname. TCP (listen / accept / connect / send / recv) is used only by
// sub_825814C8 .. sub_82581730.
//
// Guest structures are big-endian, as is network order, so a sockaddr_in reads naturally:
// family u16 (+0, AF_INET 2), port u16 (+2), address u32 (+4). fd_set: count u32, then up to
// 64 SOCKETs.

#include "guest_memory.h"
#include "imports.h"
#include "log.h"
#include "port_config.h"

#include <ppc_context.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

namespace
{
    constexpr uint32_t SOCKET_ERROR = 0xFFFFFFFF; // also INVALID_SOCKET
    constexpr uint32_t WSAEFAULT = 10014;
    constexpr uint32_t WSAEINVAL = 10022;
    constexpr uint32_t WSAEWOULDBLOCK = 10035;
    constexpr uint32_t WSAENOTSOCK = 10038;
    constexpr uint32_t WSAEMSGSIZE = 10040;
    constexpr uint32_t WSAEPROTONOSUPPORT = 10043;
    constexpr uint32_t WSAEAFNOSUPPORT = 10047;
    constexpr uint32_t WSAEADDRINUSE = 10048;
    constexpr uint32_t WSAENETDOWN = 10050;
    constexpr uint32_t WSAENOTCONN = 10057;

    constexpr uint32_t AF_INET = 2;
    constexpr uint32_t SOCK_DGRAM = 2;
    constexpr uint32_t IPPROTO_UDP = 17;
    constexpr uint32_t IPPROTO_VDP = 254; // Xbox voice/data protocol: datagrams
    constexpr uint32_t SOL_SOCKET = 0xFFFF;
    constexpr uint32_t SO_REUSEADDR = 4;
    constexpr uint32_t SO_BROADCAST = 0x20;
    constexpr uint32_t FIONBIO = 0x8004667E;
    constexpr uint32_t FIONREAD = 0x4004667F;

    // The virtual adapter: a private (RFC 1918) address that is not this PC's.
    constexpr uint32_t kLocalAddress = 0xC0A84D02;   // 192.168.77.2
    constexpr uint32_t kSubnetBroadcast = 0xC0A84DFF; // 192.168.77.255
    constexpr uint32_t kLoopback = 0x7F000001;
    constexpr uint32_t kBroadcast = 0xFFFFFFFF;
    constexpr uint8_t kLocalEnet[6] = {0x02, 0x43, 0x32, 0x00, 0x4D, 0x02}; // locally administered

    constexpr size_t kMaxDatagram = 65507;
    constexpr size_t kMaxQueued = 256; // datagrams per socket; the oldest is dropped past it
    constexpr uint16_t kFirstEphemeralPort = 49152;

    bool Enabled()
    {
        static const bool on = Port::Config::Get().system_link_offline;
        return on;
    }

    thread_local uint32_t t_last_error = 0;

    uint32_t Fail(PPCContext& ctx, uint32_t error)
    {
        t_last_error = error;
        ctx.r3.u64 = SOCKET_ERROR;
        return SOCKET_ERROR;
    }

    struct Datagram
    {
        uint32_t from_address;
        uint16_t from_port;
        std::vector<uint8_t> data;
    };

    struct Socket
    {
        uint16_t port = 0; // 0 until bound
        bool non_blocking = false;
        bool broadcast = false;
        bool reuse = false;
        uint32_t peer_address = 0; // connect() on a datagram socket
        uint16_t peer_port = 0;
        std::deque<Datagram> queue;
    };

    std::mutex g_mutex;
    std::condition_variable g_arrived;
    std::map<uint32_t, std::unique_ptr<Socket>> g_sockets;
    uint32_t g_next_handle = 0x100;
    uint16_t g_next_port = kFirstEphemeralPort;

    Socket* Find(uint32_t handle)
    {
        const auto it = g_sockets.find(handle);
        return it != g_sockets.end() ? it->second.get() : nullptr;
    }

    bool PortInUse(uint16_t port)
    {
        for (const auto& [handle, s] : g_sockets)
            if (s->port == port)
                return true;
        return false;
    }

    // Lock held. Binds an unbound socket to the next free ephemeral port (sendto on an unbound
    // socket does this, as Winsock does).
    void BindEphemeral(Socket& s)
    {
        while (s.port == 0)
        {
            const uint16_t port = g_next_port;
            g_next_port = g_next_port == 65535 ? kFirstEphemeralPort : uint16_t(g_next_port + 1);
            if (!PortInUse(port))
                s.port = port;
        }
    }

    bool IsThisMachine(uint32_t address)
    {
        return address == kLocalAddress || address == kLoopback || (address >> 24) == 127 || address == 0;
    }

    bool IsBroadcast(uint32_t address)
    {
        return address == kBroadcast || address == kSubnetBroadcast;
    }

    void WriteSockaddr(uint32_t addr, uint32_t len_ptr, uint32_t address, uint16_t port)
    {
        if (addr == 0)
            return;
        GuestMemory::Write16(addr + 0, AF_INET);
        GuestMemory::Write16(addr + 2, port);
        GuestMemory::Write32(addr + 4, address);
        for (uint32_t i = 0; i < 8; i++)
            GuestMemory::Write8(addr + 8 + i, 0);
        if (len_ptr != 0)
            GuestMemory::Write32(len_ptr, 16);
    }

    void LogOnce(std::atomic<bool>& flag, const char* text, uint32_t a, uint32_t b)
    {
        if (!flag.exchange(true))
            LOG_KERNEL(INFO, text, a, b);
    }

    // Lock held. Returns the number of bytes copied (truncated to `length`; the rest of the
    // datagram is lost, as Winsock reports with WSAEMSGSIZE).
    int TakeDatagram(Socket& s, uint32_t buffer, uint32_t length, uint32_t from, uint32_t from_len, bool& truncated)
    {
        Datagram d = std::move(s.queue.front());
        s.queue.pop_front();
        const uint32_t n = uint32_t(std::min<size_t>(d.data.size(), length));
        if (n != 0 && buffer != 0)
            std::memcpy(GuestMemory::Base() + buffer, d.data.data(), n);
        truncated = d.data.size() > length;
        WriteSockaddr(from, from_len, d.from_address, d.from_port);
        return int(n);
    }

    // Shared by sendto and send. Lock not held.
    void Deliver(uint16_t sender_port, uint32_t address, uint16_t port, const uint8_t* data, uint32_t length)
    {
        static std::atomic<bool> logged_drop{false}, logged_broadcast{false}, logged_local{false};
        if (!IsThisMachine(address) && !IsBroadcast(address))
        {
            LogOnce(logged_drop, "Net: datagram to %08X port %u dropped: no such host on the virtual LAN", address,
                    port);
            return;
        }
        uint32_t receivers = 0;
        {
            std::lock_guard lock(g_mutex);
            for (auto& [handle, s] : g_sockets)
            {
                if (s->port != port)
                    continue;
                if (s->queue.size() >= kMaxQueued)
                    s->queue.pop_front();
                s->queue.push_back({kLocalAddress, sender_port, std::vector<uint8_t>(data, data + length)});
                receivers++;
            }
        }
        if (receivers != 0)
            g_arrived.notify_all();
        if (IsBroadcast(address))
            LogOnce(logged_broadcast, "Net: first broadcast, port %u, %u receivers", port, receivers);
        else
            LogOnce(logged_local, "Net: first datagram to this machine, port %u, %u receivers", port,
                    receivers);
    }

    // Waits for a datagram on `handle` (blocking sockets). Lock held through `lock`.
    Socket* WaitForData(std::unique_lock<std::mutex>& lock, uint32_t handle)
    {
        for (;;)
        {
            Socket* s = Find(handle);
            if (s == nullptr || !s->queue.empty())
                return s;
            g_arrived.wait_for(lock, std::chrono::milliseconds(100));
        }
    }

    std::vector<uint32_t> ReadFdSet(uint32_t set)
    {
        std::vector<uint32_t> out;
        if (set == 0)
            return out;
        const uint32_t count = std::min<uint32_t>(GuestMemory::Read32(set), 64);
        for (uint32_t i = 0; i < count; i++)
            out.push_back(GuestMemory::Read32(set + 4 + i * 4));
        return out;
    }

    void WriteFdSet(uint32_t set, const std::vector<uint32_t>& sockets)
    {
        if (set == 0)
            return;
        GuestMemory::Write32(set, uint32_t(sockets.size()));
        for (size_t i = 0; i < sockets.size(); i++)
            GuestMemory::Write32(set + 4 + uint32_t(i) * 4, sockets[i]);
    }
}

// ---- XNet ----

// u32 XNetGetEthernetLinkStatus(caller): off -> 0 (no cable, Xenia). On -> ACTIVE | 100MBPS |
// FULL_DUPLEX (0x01 | 0x02 | 0x08). Its caller sub_82698560 decides System Link's "No network
// connection found.".
PPC_FUNC(__imp__NetDll_XNetGetEthernetLinkStatus)
{
    (void)base;
    IMPORT_ENTER(NetDll_XNetGetEthernetLinkStatus);
    ctx.r3.u64 = Enabled() ? 0x0B : 0;
}

// u32 XNetGetTitleXnAddr(caller, XNADDR* addr): ina (+0), inaOnline (+4), wPortOnline (+8),
// abEnet (+0xA, 6 bytes), abOnline (+0x10, 20 bytes). Off -> Xenia's values: 127.0.0.1, enet
// six 0xCC, XNET_GET_XNADDR_STATIC (4). On -> 192.168.77.2 with a locally administered MAC,
// ETHERNET | STATIC (2 | 4); inaOnline 0, abOnline 0 (no Xbox LIVE).
PPC_FUNC(__imp__NetDll_XNetGetTitleXnAddr)
{
    (void)base;
    IMPORT_ENTER(NetDll_XNetGetTitleXnAddr);
    const uint32_t addr = ctx.r4.u32;
    const bool on = Enabled();
    if (addr != 0)
    {
        GuestMemory::Write32(addr + 0, on ? kLocalAddress : kLoopback);
        GuestMemory::Write32(addr + 4, 0);
        GuestMemory::Write16(addr + 8, 0);
        for (uint32_t i = 0; i < 6; i++)
            GuestMemory::Write8(addr + 0xA + i, on ? kLocalEnet[i] : 0xCC);
        for (uint32_t i = 0; i < 20; i++)
            GuestMemory::Write8(addr + 0x10 + i, 0);
    }
    ctx.r3.u64 = on ? 0x06 : 0x04;
}

// int XNetXnAddrToInAddr(caller, const XNADDR* xnaddr, const XNKID* kid, IN_ADDR* out): on ->
// the XNADDR's ina (every host of the virtual LAN is reached by its LAN address), 0. Off ->
// WSAENETDOWN, out untouched.
PPC_FUNC(__imp__NetDll_XNetXnAddrToInAddr)
{
    (void)base;
    IMPORT_ENTER(NetDll_XNetXnAddrToInAddr);
    const uint32_t xnaddr = ctx.r4.u32, out = ctx.r6.u32;
    if (!Enabled() || xnaddr == 0 || out == 0)
    {
        ctx.r3.u64 = Enabled() ? WSAEINVAL : WSAENETDOWN;
        return;
    }
    GuestMemory::Write32(out, GuestMemory::Read32(xnaddr));
    ctx.r3.u64 = 0;
}

// int XNetRegisterKey(caller, const XNKID*, const XNKEY*): on -> 0 (no security association to
// set up on the virtual LAN). Off -> WSAENETDOWN.
PPC_FUNC(__imp__NetDll_XNetRegisterKey)
{
    (void)base;
    IMPORT_ENTER(NetDll_XNetRegisterKey);
    ctx.r3.u64 = Enabled() ? 0 : WSAENETDOWN;
}

// int XNetInAddrToString(caller, IN_ADDR in, char* out, int size): dotted quad, 0; WSAEFAULT if
// it does not fit. Not network dependent.
PPC_FUNC(__imp__NetDll_XNetInAddrToString)
{
    (void)base;
    IMPORT_ENTER(NetDll_XNetInAddrToString);
    const uint32_t in = ctx.r4.u32, out = ctx.r5.u32, size = ctx.r6.u32;
    char text[16];
    const int n = std::snprintf(text, sizeof(text), "%u.%u.%u.%u", in >> 24, (in >> 16) & 0xFF, (in >> 8) & 0xFF,
                                in & 0xFF);
    if (out == 0 || n < 0 || uint32_t(n) + 1 > size)
    {
        ctx.r3.u64 = WSAEFAULT;
        return;
    }
    std::memcpy(GuestMemory::Base() + out, text, size_t(n) + 1);
    ctx.r3.u64 = 0;
}

// u32 XNetGetConnectStatus(caller, IN_ADDR): on -> XNET_CONNECT_STATUS_CONNECTED (2), off ->
// XNET_CONNECT_STATUS_LOST (3).
PPC_FUNC(__imp__NetDll_XNetGetConnectStatus)
{
    (void)base;
    IMPORT_ENTER(NetDll_XNetGetConnectStatus);
    ctx.r3.u64 = Enabled() ? 2 : 3;
}

// int XNetQosListen(caller, const XNKID*, const u8* data, u32 size, u32 bps, u32 flags): the
// host answers QoS probes for its session (sub_8269DF48, when a match is created). On -> 0
// (nobody probes on the virtual LAN; it has no outputs). Off -> X_ERROR_FUNCTION_FAILED (Xenia).
PPC_FUNC(__imp__NetDll_XNetQosListen)
{
    (void)base;
    IMPORT_ENTER(NetDll_XNetQosListen);
    ctx.r3.u64 = Enabled() ? 0 : 0x65B;
}

// int XNetQosRelease(caller, XNQOS*) -> 0. VERIFIED_NOOP: XNetQosLookup never makes an XNQOS
// (it fails), so there is nothing to free.
PPC_FUNC(__imp__NetDll_XNetQosRelease)
{
    (void)base;
    IMPORT_ENTER(NetDll_XNetQosRelease);
    ctx.r3.u64 = 0;
}

// ---- Winsock ----

// int WSAGetLastError() (no caller argument): the thread's last socket error (WSAENETDOWN with no network).
PPC_FUNC(__imp__NetDll_WSAGetLastError)
{
    (void)base;
    IMPORT_ENTER(NetDll_WSAGetLastError);
    ctx.r3.u64 = Enabled() ? t_last_error : WSAENETDOWN;
}

// void WSASetLastError(int error): no caller argument (sub_82686F80 jumps straight to it).
PPC_FUNC(__imp__NetDll_WSASetLastError)
{
    (void)base;
    IMPORT_ENTER(NetDll_WSASetLastError);
    t_last_error = ctx.r3.u32;
}

// int WSACleanup(caller) -> 0. VERIFIED_NOOP: sockets stay until closed (the title closes its
// own first).
PPC_FUNC(__imp__NetDll_WSACleanup)
{
    (void)base;
    IMPORT_ENTER(NetDll_WSACleanup);
    ctx.r3.u64 = 0;
}

// SOCKET socket(caller, af, type, protocol): AF_INET datagram sockets only, UDP or VDP. VDP
// (254) carries the same datagrams as UDP here: every endpoint is this process, so its
// encryption and header split change nothing. sub_826A0388 makes one when a match is created.
PPC_FUNC(__imp__NetDll_socket)
{
    (void)base;
    IMPORT_ENTER(NetDll_socket);
    if (!Enabled())
    {
        Fail(ctx, WSAENETDOWN);
        return;
    }
    const uint32_t af = ctx.r4.u32, type = ctx.r5.u32, protocol = ctx.r6.u32;
    if (af != AF_INET)
    {
        Fail(ctx, WSAEAFNOSUPPORT);
        return;
    }
    if (type != SOCK_DGRAM || (protocol != 0 && protocol != IPPROTO_UDP && protocol != IPPROTO_VDP))
    {
        LOG_KERNEL(WARN, "Net: socket(type %u, protocol %u) refused: only UDP is offered (lr=%08X)", type, protocol,
                   uint32_t(ctx.lr));
        Fail(ctx, WSAEPROTONOSUPPORT);
        return;
    }
    std::lock_guard lock(g_mutex);
    const uint32_t handle = g_next_handle++;
    g_sockets[handle] = std::make_unique<Socket>();
    LOG_KERNEL(INFO, "Net: %s socket %X (lr=%08X)", protocol == IPPROTO_VDP ? "VDP" : "UDP", handle,
               uint32_t(ctx.lr));
    ctx.r3.u64 = handle;
}

// int closesocket(caller, SOCKET).
PPC_FUNC(__imp__NetDll_closesocket)
{
    (void)base;
    IMPORT_ENTER(NetDll_closesocket);
    if (!Enabled())
    {
        Fail(ctx, WSAENETDOWN);
        return;
    }
    {
        std::lock_guard lock(g_mutex);
        if (g_sockets.erase(ctx.r4.u32) == 0)
        {
            Fail(ctx, WSAENOTSOCK);
            return;
        }
    }
    g_arrived.notify_all(); // a blocked recvfrom on it returns
    ctx.r3.u64 = 0;
}

// int ioctlsocket(caller, SOCKET, long cmd, u32* arg): FIONBIO, FIONREAD.
PPC_FUNC(__imp__NetDll_ioctlsocket)
{
    (void)base;
    IMPORT_ENTER(NetDll_ioctlsocket);
    if (!Enabled())
    {
        Fail(ctx, WSAENETDOWN);
        return;
    }
    const uint32_t cmd = ctx.r5.u32, arg = ctx.r6.u32;
    std::lock_guard lock(g_mutex);
    Socket* s = Find(ctx.r4.u32);
    if (s == nullptr)
    {
        Fail(ctx, WSAENOTSOCK);
        return;
    }
    if (arg == 0)
    {
        Fail(ctx, WSAEFAULT);
        return;
    }
    if (cmd == FIONBIO)
        s->non_blocking = GuestMemory::Read32(arg) != 0;
    else if (cmd == FIONREAD)
        GuestMemory::Write32(arg, s->queue.empty() ? 0 : uint32_t(s->queue.front().data.size()));
    else
    {
        LOG_KERNEL(WARN, "Net: ioctlsocket command %08X refused (lr=%08X)", cmd, uint32_t(ctx.lr));
        Fail(ctx, WSAEINVAL);
        return;
    }
    ctx.r3.u64 = 0;
}

// int setsockopt(caller, SOCKET, level, name, const char* value, int length): SO_BROADCAST and
// SO_REUSEADDR are kept; other options (buffer sizes and the like) have nothing to change on
// the virtual LAN and are accepted, each logged once.
PPC_FUNC(__imp__NetDll_setsockopt)
{
    (void)base;
    IMPORT_ENTER(NetDll_setsockopt);
    if (!Enabled())
    {
        Fail(ctx, WSAENETDOWN);
        return;
    }
    const uint32_t level = ctx.r5.u32, name = ctx.r6.u32, value = ctx.r7.u32, length = ctx.r8.u32;
    std::lock_guard lock(g_mutex);
    Socket* s = Find(ctx.r4.u32);
    if (s == nullptr)
    {
        Fail(ctx, WSAENOTSOCK);
        return;
    }
    const bool flag = value != 0 && length >= 4 ? GuestMemory::Read32(value) != 0
                      : value != 0 && length >= 1 ? GuestMemory::Base()[value] != 0
                                                  : false;
    if (level == SOL_SOCKET && name == SO_BROADCAST)
        s->broadcast = flag;
    else if (level == SOL_SOCKET && name == SO_REUSEADDR)
        s->reuse = flag;
    else
    {
        static std::mutex logged_mutex;
        static std::vector<uint64_t> logged;
        std::lock_guard log_lock(logged_mutex);
        const uint64_t key = uint64_t(level) << 32 | name;
        if (std::find(logged.begin(), logged.end(), key) == logged.end())
        {
            logged.push_back(key);
            LOG_KERNEL(INFO, "Net: setsockopt(level %X, option %X) accepted, nothing to change (lr=%08X)", level, name,
                       uint32_t(ctx.lr));
        }
    }
    ctx.r3.u64 = 0;
}

// int bind(caller, SOCKET, const sockaddr* addr, int length): port 0 picks an ephemeral port.
// A port already bound fails with WSAEADDRINUSE unless both sockets set SO_REUSEADDR.
PPC_FUNC(__imp__NetDll_bind)
{
    (void)base;
    IMPORT_ENTER(NetDll_bind);
    if (!Enabled())
    {
        Fail(ctx, WSAENETDOWN);
        return;
    }
    const uint32_t addr = ctx.r5.u32, length = ctx.r6.u32;
    if (addr == 0 || length < 8)
    {
        Fail(ctx, WSAEFAULT);
        return;
    }
    const uint16_t port = GuestMemory::Read16(addr + 2);
    const uint32_t address = GuestMemory::Read32(addr + 4);
    std::lock_guard lock(g_mutex);
    Socket* s = Find(ctx.r4.u32);
    if (s == nullptr)
    {
        Fail(ctx, WSAENOTSOCK);
        return;
    }
    if (s->port != 0)
    {
        Fail(ctx, WSAEINVAL);
        return;
    }
    if (port != 0)
    {
        for (const auto& [handle, other] : g_sockets)
            if (other->port == port && !(other->reuse && s->reuse))
            {
                Fail(ctx, WSAEADDRINUSE);
                return;
            }
        s->port = port;
    }
    else
        BindEphemeral(*s);
    LOG_KERNEL(INFO, "Net: socket %X bound to %08X port %u (lr=%08X)", ctx.r4.u32, address, s->port,
               uint32_t(ctx.lr));
    ctx.r3.u64 = 0;
}

// int connect(caller, SOCKET, const sockaddr*, int): a datagram socket's default peer.
PPC_FUNC(__imp__NetDll_connect)
{
    (void)base;
    IMPORT_ENTER(NetDll_connect);
    if (!Enabled())
    {
        Fail(ctx, WSAENETDOWN);
        return;
    }
    const uint32_t addr = ctx.r5.u32;
    if (addr == 0 || ctx.r6.u32 < 8)
    {
        Fail(ctx, WSAEFAULT);
        return;
    }
    std::lock_guard lock(g_mutex);
    Socket* s = Find(ctx.r4.u32);
    if (s == nullptr)
    {
        Fail(ctx, WSAENOTSOCK);
        return;
    }
    s->peer_port = GuestMemory::Read16(addr + 2);
    s->peer_address = GuestMemory::Read32(addr + 4);
    BindEphemeral(*s);
    ctx.r3.u64 = 0;
}

// int getsockname(caller, SOCKET, sockaddr* out, int* length).
PPC_FUNC(__imp__NetDll_getsockname)
{
    (void)base;
    IMPORT_ENTER(NetDll_getsockname);
    if (!Enabled())
    {
        Fail(ctx, WSAENETDOWN);
        return;
    }
    const uint32_t out = ctx.r5.u32, len_ptr = ctx.r6.u32;
    if (out == 0 || len_ptr == 0 || GuestMemory::Read32(len_ptr) < 16)
    {
        Fail(ctx, WSAEFAULT);
        return;
    }
    std::lock_guard lock(g_mutex);
    Socket* s = Find(ctx.r4.u32);
    if (s == nullptr)
    {
        Fail(ctx, WSAENOTSOCK);
        return;
    }
    if (s->port == 0)
    {
        Fail(ctx, WSAEINVAL);
        return;
    }
    WriteSockaddr(out, len_ptr, 0, s->port); // bound to INADDR_ANY
    ctx.r3.u64 = 0;
}

// int sendto(caller, SOCKET, const char* buffer, int length, int flags, const sockaddr* to,
// int to_length) -> length (see the header for where it goes). The 7th argument is r9.
PPC_FUNC(__imp__NetDll_sendto)
{
    (void)base;
    IMPORT_ENTER(NetDll_sendto);
    if (!Enabled())
    {
        Fail(ctx, WSAENETDOWN);
        return;
    }
    const uint32_t buffer = ctx.r5.u32, length = ctx.r6.u32, to = ctx.r8.u32, to_length = ctx.r9.u32;
    if (length > kMaxDatagram)
    {
        Fail(ctx, WSAEMSGSIZE);
        return;
    }
    if ((length != 0 && buffer == 0) || to == 0 || to_length < 8)
    {
        Fail(ctx, WSAEFAULT);
        return;
    }
    const uint16_t port = GuestMemory::Read16(to + 2);
    const uint32_t address = GuestMemory::Read32(to + 4);
    uint16_t sender_port;
    {
        std::lock_guard lock(g_mutex);
        Socket* s = Find(ctx.r4.u32);
        if (s == nullptr)
        {
            Fail(ctx, WSAENOTSOCK);
            return;
        }
        BindEphemeral(*s);
        sender_port = s->port;
    }
    Deliver(sender_port, address, port, GuestMemory::Base() + buffer, length);
    ctx.r3.u64 = length;
}

// int send(caller, SOCKET, const char* buffer, int length, int flags): to the connected peer.
PPC_FUNC(__imp__NetDll_send)
{
    (void)base;
    IMPORT_ENTER(NetDll_send);
    if (!Enabled())
    {
        Fail(ctx, WSAENETDOWN);
        return;
    }
    const uint32_t buffer = ctx.r5.u32, length = ctx.r6.u32;
    if (length > kMaxDatagram)
    {
        Fail(ctx, WSAEMSGSIZE);
        return;
    }
    uint16_t sender_port;
    uint32_t address;
    uint16_t port;
    {
        std::lock_guard lock(g_mutex);
        Socket* s = Find(ctx.r4.u32);
        if (s == nullptr)
        {
            Fail(ctx, WSAENOTSOCK);
            return;
        }
        if (s->peer_port == 0)
        {
            Fail(ctx, WSAENOTCONN);
            return;
        }
        address = s->peer_address;
        port = s->peer_port;
        sender_port = s->port;
    }
    Deliver(sender_port, address, port, GuestMemory::Base() + buffer, length);
    ctx.r3.u64 = length;
}

// int recvfrom(caller, SOCKET, char* buffer, int length, int flags, sockaddr* from,
// int* from_length) -> bytes; a non-blocking socket with nothing queued fails WSAEWOULDBLOCK.
PPC_FUNC(__imp__NetDll_recvfrom)
{
    (void)base;
    IMPORT_ENTER(NetDll_recvfrom);
    if (!Enabled())
    {
        Fail(ctx, WSAENETDOWN);
        return;
    }
    const uint32_t handle = ctx.r4.u32, buffer = ctx.r5.u32, length = ctx.r6.u32, from = ctx.r8.u32,
                   from_len = ctx.r9.u32;
    std::unique_lock lock(g_mutex);
    Socket* s = Find(handle);
    if (s == nullptr)
    {
        Fail(ctx, WSAENOTSOCK);
        return;
    }
    if (s->queue.empty())
    {
        if (s->non_blocking)
        {
            Fail(ctx, WSAEWOULDBLOCK);
            return;
        }
        s = WaitForData(lock, handle);
        if (s == nullptr)
        {
            Fail(ctx, WSAENOTSOCK);
            return;
        }
    }
    bool truncated = false;
    const int n = TakeDatagram(*s, buffer, length, from, from_len, truncated);
    if (truncated)
    {
        Fail(ctx, WSAEMSGSIZE);
        return;
    }
    ctx.r3.u64 = uint32_t(n);
}

// int recv(caller, SOCKET, char* buffer, int length, int flags).
PPC_FUNC(__imp__NetDll_recv)
{
    (void)base;
    IMPORT_ENTER(NetDll_recv);
    if (!Enabled())
    {
        Fail(ctx, WSAENETDOWN);
        return;
    }
    const uint32_t handle = ctx.r4.u32, buffer = ctx.r5.u32, length = ctx.r6.u32;
    std::unique_lock lock(g_mutex);
    Socket* s = Find(handle);
    if (s == nullptr)
    {
        Fail(ctx, WSAENOTSOCK);
        return;
    }
    if (s->queue.empty())
    {
        if (s->non_blocking)
        {
            Fail(ctx, WSAEWOULDBLOCK);
            return;
        }
        s = WaitForData(lock, handle);
        if (s == nullptr)
        {
            Fail(ctx, WSAENOTSOCK);
            return;
        }
    }
    bool truncated = false;
    const int n = TakeDatagram(*s, buffer, length, 0, 0, truncated);
    if (truncated)
    {
        Fail(ctx, WSAEMSGSIZE);
        return;
    }
    ctx.r3.u64 = uint32_t(n);
}

// int select(caller, int nfds, fd_set* read, fd_set* write, fd_set* except, const timeval*):
// readable = a datagram is queued; every socket is writable; none has an exception. A null
// timeout waits; timeval is { seconds, microseconds }.
PPC_FUNC(__imp__NetDll_select)
{
    (void)base;
    IMPORT_ENTER(NetDll_select);
    if (!Enabled())
    {
        Fail(ctx, WSAENETDOWN);
        return;
    }
    const uint32_t read_set = ctx.r5.u32, write_set = ctx.r6.u32, except_set = ctx.r7.u32, timeout = ctx.r8.u32;
    const std::vector<uint32_t> reads = ReadFdSet(read_set), writes = ReadFdSet(write_set);
    const auto deadline =
        timeout == 0 ? std::chrono::steady_clock::time_point::max()
                     : std::chrono::steady_clock::now() + std::chrono::seconds(GuestMemory::Read32(timeout)) +
                           std::chrono::microseconds(GuestMemory::Read32(timeout + 4));
    std::unique_lock lock(g_mutex);
    for (;;)
    {
        std::vector<uint32_t> readable, writable;
        for (uint32_t h : reads)
        {
            Socket* s = Find(h);
            if (s == nullptr)
            {
                Fail(ctx, WSAENOTSOCK);
                return;
            }
            if (!s->queue.empty())
                readable.push_back(h);
        }
        for (uint32_t h : writes)
        {
            if (Find(h) == nullptr)
            {
                Fail(ctx, WSAENOTSOCK);
                return;
            }
            writable.push_back(h);
        }
        if (!readable.empty() || !writable.empty() || std::chrono::steady_clock::now() >= deadline)
        {
            WriteFdSet(read_set, readable);
            WriteFdSet(write_set, writable);
            WriteFdSet(except_set, {});
            ctx.r3.u64 = uint32_t(readable.size() + writable.size());
            return;
        }
        g_arrived.wait_until(lock, std::min(deadline, std::chrono::steady_clock::now() +
                                                          std::chrono::milliseconds(100)));
    }
}

// int __WSAFDIsSet(SOCKET, fd_set*): no caller argument.
PPC_FUNC(__imp__NetDll___WSAFDIsSet)
{
    (void)base;
    IMPORT_ENTER(NetDll___WSAFDIsSet);
    const std::vector<uint32_t> set = ReadFdSet(ctx.r4.u32);
    ctx.r3.u64 = std::find(set.begin(), set.end(), ctx.r3.u32) != set.end() ? 1 : 0;
}

// Not offered (stream sockets): listen and accept fail; socket() never makes a stream socket.
PPC_FUNC(__imp__NetDll_listen)
{
    (void)base;
    IMPORT_ENTER(NetDll_listen);
    Fail(ctx, Enabled() ? WSAENOTSOCK : WSAENETDOWN);
}

PPC_FUNC(__imp__NetDll_accept)
{
    (void)base;
    IMPORT_ENTER(NetDll_accept);
    Fail(ctx, Enabled() ? WSAENOTSOCK : WSAENETDOWN);
}
