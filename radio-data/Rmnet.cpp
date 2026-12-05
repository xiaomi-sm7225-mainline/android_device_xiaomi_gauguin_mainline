/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "radio-data.rmnet"

#include "Rmnet.h"

#include <android-base/logging.h>
#include <android-base/unique_fd.h>
#include <arpa/inet.h>
#include <linux/if.h>
#include <linux/if_addr.h>
#include <linux/if_link.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstring>
#include <vector>

namespace gauguin::rmnet {

namespace {

using android::base::unique_fd;

class NlMsg {
  public:
    NlMsg(uint16_t type, uint16_t flags, size_t payload = sizeof(ifinfomsg)) {
        mBuf.resize(NLMSG_SPACE(payload));
        auto* nh = hdr();
        nh->nlmsg_type = type;
        nh->nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK | flags;
        nh->nlmsg_len = mBuf.size();
        if (payload == sizeof(ifinfomsg)) ifi()->ifi_family = AF_UNSPEC;
    }

    nlmsghdr* hdr() { return reinterpret_cast<nlmsghdr*>(mBuf.data()); }
    ifinfomsg* ifi() { return reinterpret_cast<ifinfomsg*>(NLMSG_DATA(hdr())); }
    ifaddrmsg* ifa() { return reinterpret_cast<ifaddrmsg*>(NLMSG_DATA(hdr())); }

    // Returns the offset of the attribute, for nesting
    size_t put(uint16_t type, const void* data, size_t len) {
        size_t off = mBuf.size();
        mBuf.resize(off + RTA_SPACE(len));
        auto* rta = reinterpret_cast<rtattr*>(mBuf.data() + off);
        rta->rta_type = type;
        rta->rta_len = RTA_LENGTH(len);
        if (len) memcpy(RTA_DATA(rta), data, len);
        hdr()->nlmsg_len = mBuf.size();
        return off;
    }
    size_t begin(uint16_t type) { return put(type | NLA_F_NESTED, nullptr, 0); }
    void end(size_t off) {
        reinterpret_cast<rtattr*>(mBuf.data() + off)->rta_len = mBuf.size() - off;
    }

    bool send() {
        unique_fd fd(socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE));
        if (fd < 0) {
            PLOG(ERROR) << "netlink socket";
            return false;
        }
        sockaddr_nl sa = {.nl_family = AF_NETLINK};
        if (sendto(fd, mBuf.data(), mBuf.size(), 0, reinterpret_cast<sockaddr*>(&sa),
                   sizeof(sa)) < 0) {
            PLOG(ERROR) << "netlink send";
            return false;
        }
        char buf[4096];
        ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n < 0) {
            PLOG(ERROR) << "netlink recv";
            return false;
        }
        for (auto* nh = reinterpret_cast<nlmsghdr*>(buf); NLMSG_OK(nh, n);
             nh = NLMSG_NEXT(nh, n)) {
            if (nh->nlmsg_type == NLMSG_ERROR) {
                int err = reinterpret_cast<nlmsgerr*>(NLMSG_DATA(nh))->error;
                if (err) {
                    errno = -err;
                    return false;
                }
                return true;
            }
        }
        return false;
    }

  private:
    std::vector<uint8_t> mBuf;
};

}  // namespace

bool exists(const std::string& name) {
    return if_nametoindex(name.c_str()) != 0;
}

bool createLink(const std::string& parent, const std::string& name, uint8_t muxId,
                uint32_t flags) {
    unsigned parentIdx = if_nametoindex(parent.c_str());
    if (!parentIdx) {
        PLOG(ERROR) << "no " << parent;
        return false;
    }
    NlMsg m(RTM_NEWLINK, NLM_F_CREATE | NLM_F_EXCL);
    uint32_t link = parentIdx;
    m.put(IFLA_LINK, &link, sizeof(link));
    m.put(IFLA_IFNAME, name.c_str(), name.size() + 1);
    size_t info = m.begin(IFLA_LINKINFO);
    m.put(IFLA_INFO_KIND, "rmnet", sizeof("rmnet"));
    size_t data = m.begin(IFLA_INFO_DATA);
    uint16_t mux = muxId;
    m.put(IFLA_RMNET_MUX_ID, &mux, sizeof(mux));
    ifla_rmnet_flags f = {.flags = flags, .mask = ~0u};
    m.put(IFLA_RMNET_FLAGS, &f, sizeof(f));
    m.end(data);
    m.end(info);
    if (!m.send()) {
        PLOG(ERROR) << "create " << name << " (mux " << int(muxId) << ") on " << parent;
        return false;
    }
    return true;
}

bool deleteLink(const std::string& name) {
    unsigned idx = if_nametoindex(name.c_str());
    if (!idx) return true;
    NlMsg m(RTM_DELLINK, 0);
    m.ifi()->ifi_index = idx;
    if (!m.send()) {
        PLOG(ERROR) << "delete " << name;
        return false;
    }
    return true;
}

bool setUp(const std::string& name, bool up) {
    unsigned idx = if_nametoindex(name.c_str());
    if (!idx) {
        PLOG(ERROR) << "no " << name;
        return false;
    }
    NlMsg m(RTM_NEWLINK, 0);
    m.ifi()->ifi_index = idx;
    m.ifi()->ifi_flags = up ? IFF_UP : 0;
    m.ifi()->ifi_change = IFF_UP;
    if (!m.send()) {
        PLOG(ERROR) << "set " << name << (up ? " up" : " down");
        return false;
    }
    return true;
}

bool setMtu(const std::string& name, unsigned mtu) {
    unsigned idx = if_nametoindex(name.c_str());
    if (!idx) {
        PLOG(ERROR) << "no " << name;
        return false;
    }
    NlMsg m(RTM_NEWLINK, 0);
    m.ifi()->ifi_index = idx;
    uint32_t v = mtu;
    m.put(IFLA_MTU, &v, sizeof(v));
    if (!m.send()) {
        PLOG(ERROR) << "set " << name << " mtu " << mtu;
        return false;
    }
    return true;
}

bool addAddress(const std::string& name, const std::string& address, int prefix) {
    unsigned idx = if_nametoindex(name.c_str());
    if (!idx) {
        PLOG(ERROR) << "no " << name;
        return false;
    }
    uint8_t addr[16];
    int family = address.find(':') == std::string::npos ? AF_INET : AF_INET6;
    if (inet_pton(family, address.c_str(), addr) != 1) {
        LOG(ERROR) << "bad address " << address;
        return false;
    }
    size_t len = family == AF_INET ? 4 : 16;
    NlMsg m(RTM_NEWADDR, NLM_F_CREATE | NLM_F_REPLACE, sizeof(ifaddrmsg));
    m.ifa()->ifa_family = family;
    m.ifa()->ifa_prefixlen = prefix;
    m.ifa()->ifa_index = idx;
    // The network assigned it; no duplicate address detection on a PDN
    m.ifa()->ifa_flags = family == AF_INET6 ? IFA_F_NODAD : 0;
    m.ifa()->ifa_scope = RT_SCOPE_UNIVERSE;
    m.put(IFA_LOCAL, addr, len);
    m.put(IFA_ADDRESS, addr, len);
    if (!m.send()) {
        PLOG(ERROR) << "add " << address << "/" << prefix << " to " << name;
        return false;
    }
    return true;
}

}  // namespace gauguin::rmnet
