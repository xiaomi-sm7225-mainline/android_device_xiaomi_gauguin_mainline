// SPDX-License-Identifier: Apache-2.0
/*
 * Give hci0 a stable Bluetooth address.
 *
 * hci_qca leaves the WCN3991 "unconfigured" unless the device tree has a
 * valid local-bd-address; gauguin's bootloader does not provide one and the
 * persist partition has no Bluetooth address. Unconfigured controllers are
 * not in the mgmt index list, so the AOSP default HAL waits forever.
 *
 * Derive a locally administered unicast address from ro.serialno (FNV-1a)
 * and set it with MGMT_OP_SET_PUBLIC_ADDRESS. Same serial -> same address.
 */

#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <string>

#include <android-base/logging.h>
#include <android-base/properties.h>
#include <android-base/stringprintf.h>

namespace {

constexpr int kBtProtoHci = 1;
constexpr uint16_t kHciDevNone = 0xffff;
constexpr uint16_t kHciChannelControl = 3;
constexpr uint16_t kMgmtOpSetPublicAddress = 0x0039;
constexpr uint16_t kMgmtEvCmdComplete = 0x0001;
constexpr uint16_t kMgmtEvCmdStatus = 0x0002;

struct sockaddr_hci {
    sa_family_t hci_family;
    uint16_t hci_dev;
    uint16_t hci_channel;
};

struct __attribute__((packed)) mgmt_hdr {
    uint16_t opcode;
    uint16_t index;
    uint16_t len;
};

}  // namespace

int main(int argc, char** argv) {
    android::base::InitLogging(argv, android::base::KernelLogger);
    uint16_t index = argc > 1 ? atoi(argv[1]) : 0;

    std::string serial = android::base::GetProperty("ro.serialno", "");
    if (serial.empty()) {
        LOG(ERROR) << "no ro.serialno";
        return 1;
    }

    uint64_t h = 0xcbf29ce484222325ULL;
    for (char c : serial) {
        h ^= static_cast<uint8_t>(c);
        h *= 0x100000001b3ULL;
    }
    // mgmt takes the address little-endian (bdaddr_t); a[5] is the first octet.
    uint8_t a[6];
    for (int i = 0; i < 6; i++) a[i] = (h >> (8 * i)) & 0xff;
    a[5] = (a[5] & 0xfc) | 0x02;  // locally administered, unicast

    int fd = socket(AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC, kBtProtoHci);
    if (fd < 0) {
        PLOG(ERROR) << "socket";
        return 1;
    }
    sockaddr_hci addr = {AF_BLUETOOTH, kHciDevNone, kHciChannelControl};
    if (bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        PLOG(ERROR) << "bind control channel";
        return 1;
    }

    uint8_t pkt[sizeof(mgmt_hdr) + 6];
    mgmt_hdr hdr = {kMgmtOpSetPublicAddress, index, 6};
    memcpy(pkt, &hdr, sizeof(hdr));
    memcpy(pkt + sizeof(hdr), a, 6);
    // On a rejected command the kernel queues a status event and write()
    // returns 0, so always read the reply.
    if (write(fd, pkt, sizeof(pkt)) < 0) {
        PLOG(ERROR) << "write";
        return 1;
    }

    // Wait for the reply to our command (other events may come first).
    for (int tries = 0; tries < 20; tries++) {
        pollfd p = {fd, POLLIN, 0};
        if (poll(&p, 1, 500) <= 0) continue;
        uint8_t buf[512];
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n < static_cast<ssize_t>(sizeof(mgmt_hdr) + 3)) continue;
        mgmt_hdr ev;
        memcpy(&ev, buf, sizeof(ev));
        uint16_t op = buf[6] | buf[7] << 8;
        if ((ev.opcode != kMgmtEvCmdComplete && ev.opcode != kMgmtEvCmdStatus) ||
            op != kMgmtOpSetPublicAddress)
            continue;
        uint8_t status = buf[8];
        LOG(INFO) << "hci" << index << " set public address "
                  << android::base::StringPrintf("%02X:%02X:%02X:%02X:%02X:%02X", a[5], a[4],
                                                 a[3], a[2], a[1], a[0])
                  << ": status " << static_cast<int>(status);
        close(fd);
        return status ? 1 : 0;
    }
    LOG(ERROR) << "no reply to Set Public Address";
    close(fd);
    return 1;
}
