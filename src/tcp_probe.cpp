#include "tcp_probe.hpp"
#include "arp.hpp"

extern "C" {
#include "arduino/lib/Ethernet/utility/driver/r_ether.h"
#include "arduino/lib/Ethernet/utility/T4_src/t4define.h"
#include "arduino/lib/Ethernet/utility/T4_src/r_t4_itcpip.h"
}

namespace {
UW work[512];
T_IPV4EP local, remote; // The nonblocking T4 request retains the remote endpoint pointer.
uint32_t openedAt;
UH ticks;
ER result;
bool opened, readAllowed, ioError, closingAfterIo;
enum class Io { none, send, receive };
Io io = Io::none;

ER completion(ID, FN, VP parameter)
{
    result = *static_cast<const ER *>(parameter);
    return E_OK;
}
} // namespace

extern "C" {
// T4 configuration for one outbound connection on one Ethernet interface.
extern const UB _t4_channel_num = 1;
extern const H __tcpcepn = 1, __tcprepn = 0;
extern const T_TCP_CREP tcp_crep[1] = {};
extern const T_TCP_CCEP tcp_ccep[] = {{0, nullptr, 0, nullptr, 1460, completion}};
extern const UH _ip_tblcnt[] = {3}, _tcp_mss[] = {1460};
extern const UH _tcp_2msl[] = {100}, _tcp_rt_tmo_rst[] = {6000}; // 10 ms ticks
UB _tcp_dack[] = {1};
UW _tcp_initial_seqno[1];
TCPUDP_ENV tcpudp_env[1];
UB _myethaddr[1][6];
}

namespace {
// T4 supports fixed-length IPv4 headers. Only hand it complete TCP headers for this probe.
bool accepts(const uint8_t *frame, size_t size)
{
    arp::Peer peer;
    arp::Operation op;
    if (arp::read(frame, size, _myethaddr[0], local.ipaddr, op, peer)) return true;
    if (size < 54 || memcmp(frame, _myethaddr[0], 6) || wire::read16(frame + 12) != 0x0800 ||
        frame[14] != 0x45 || frame[23] != 6 || (wire::read16(frame + 20) & 0x3fff) ||
        wire::read32(frame + 26) != remote.ipaddr || wire::read32(frame + 30) != local.ipaddr ||
        wire::read16(frame + 34) != remote.portno || wire::read16(frame + 36) != local.portno)
        return false;
    const unsigned ipSize = wire::read16(frame + 16);
    const unsigned tcpHeader = (frame[46] >> 4) * 4;
    return tcpHeader >= 20 && ipSize >= 20 + tcpHeader && ipSize <= size - 14;
}

tcp::Result status(ER code)
{
    if (code == E_WBLK) return tcp::Result::pending;
    if (code == E_OK) return tcp::Result::ok;
    if (code == E_CLS) return tcp::Result::refused;
    return tcp::Result::failed;
}
} // namespace

extern "C" {
// T4 is driven exclusively by poll() in the sketch loop. No RTOS task or ISR enters it.
void tcpudp_act_cyc(UB) {}
void dis_int() {}
void ena_int() {}
void tcp_api_slp(ID) {}
void tcp_api_wup(ID) {}
UH tcpudp_get_time() { return ticks; }
void report_error(UB, H, UB *) {} // T4 has discarded an unrelated or invalid packet.
void lan_reset(UB) { ioError = true; }

H lan_read(UB channel, B **data)
{
    if (!readAllowed) return -1;
    readAllowed = false; // Yield to USB after at most one DMA frame per main-loop iteration.
    void *buffer = nullptr;
    const int32_t n = R_ETHER_Read_ZC2(channel, &buffer);
    if (n < 0) { ioError = true; return -2; }
    if (!n) return -1;
    if (!accepts(static_cast<const uint8_t *>(buffer), n)) {
        rcv_buff_release(channel);
        return -1;
    }
    *data = static_cast<B *>(buffer);
    return static_cast<H>(n);
}

H rcv_buff_release(UB channel)
{
    const int32_t rc = R_ETHER_Read_ZC2_BufRelease(channel);
    if (rc != R_ETHER_OK) ioError = true;
    return rc == R_ETHER_OK ? 0 : -1;
}

H lan_write(UB channel, B *header, H headerSize, B *data, H dataSize)
{
    void *buffer = nullptr;
    uint16_t capacity = 0;
    const int32_t rc = R_ETHER_Write_ZC2_GetBuf(channel, &buffer, &capacity);
    if (rc == R_ETHER_ERROR_TACT) return -5; // T4 retries a busy TX descriptor.
    if (rc != R_ETHER_OK || headerSize < 0 || dataSize < 0 || headerSize + dataSize > capacity) {
        ioError = true;
        return -5;
    }
    memcpy(buffer, header, headerSize);
    if (dataSize) memcpy(static_cast<uint8_t *>(buffer) + headerSize, data, dataSize);
    if (R_ETHER_Write_ZC2_SetBuf(channel, headerSize + dataSize) == R_ETHER_OK) return 0;
    ioError = true;
    return -5;
}
} // extern "C"

namespace tcp {
Result connect(const uint8_t mac[6], uint32_t address, uint32_t mask, uint32_t gateway,
               uint32_t peer, uint16_t port, uint32_t nonce, uint32_t now)
{
    if (tcpudp_get_ramsize() > static_cast<W>(sizeof work)) return Result::failed;
    memset(work, 0, sizeof work);
    memcpy(_myethaddr[0], mac, 6);
    wire::write32(tcpudp_env[0].ipaddr, address);
    wire::write32(tcpudp_env[0].maskaddr, mask);
    wire::write32(tcpudp_env[0].gwaddr, gateway);
    local.ipaddr = address;
    local.portno = 49152 + ((local.portno ? local.portno + 1u : nonce) & 0x3fff);
    remote = {peer, port};
    _tcp_initial_seqno[0] = nonce | 1u;
    io = Io::none;
    closingAfterIo = false;
    openedAt = now;
    ticks = 0;
    ioError = false;
    if (tcpudp_open(work) != E_OK) return Result::failed;
    opened = true;
    result = tcp_con_cep(1, &local, &remote, TMO_NBLK);
    return status(result);
}

Result poll(uint32_t now)
{
    ticks = static_cast<UH>((now - openedAt) / 10u);
    readAllowed = true;
    _process_tcpip();
    if (ioError) return Result::ioError;
    if (closingAfterIo && result != E_WBLK) {
        io = Io::none;
        closingAfterIo = false;
        result = tcp_cls_cep(1, TMO_NBLK);
    }
    return io == Io::none ? status(result) : Result::pending;
}

static int transfer(Io operation, void *data, size_t size)
{
    if (io == Io::none) {
        const INT n = static_cast<INT>(size > 1460 ? 1460 : size);
        io = operation;
        result = operation == Io::send ? tcp_snd_dat(1, data, n, TMO_NBLK)
                                       : tcp_rcv_dat(1, data, n, TMO_NBLK);
    }
    if (io != operation || ioError) return ioFailure;
    if (result == E_WBLK) return wouldBlock;
    io = Io::none;
    return result < 0 ? ioFailure : static_cast<int>(result);
}

int send(const uint8_t *data, size_t size)
{
    return transfer(Io::send, const_cast<uint8_t *>(data), size);
}

int receive(uint8_t *data, size_t size)
{
    return transfer(Io::receive, data, size);
}

int lastIoCode() { return result < 0 && result != E_WBLK ? result : 0; }

Result close()
{
    // Mbed TLS may return a fatal verification error with its alert still in T4's send queue.
    if (io != Io::none && result == E_WBLK) {
        closingAfterIo = true;
        if (io == Io::receive) tcp_can_cep(1, TFN_TCP_RCV_DAT);
        return Result::pending;
    }
    io = Io::none;
    result = tcp_cls_cep(1, TMO_NBLK);
    return status(result);
}

void stop()
{
    if (!opened) return;
    if (result == E_WBLK && tcp_can_cep(1, TFN_TCP_ALL) == E_OK) {
        readAllowed = false;
        _process_tcpip(); // Apply cancellation and allow T4 to send its final reset on close.
    }
    tcpudp_close();
    opened = false;
}
} // namespace tcp
