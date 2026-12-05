/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "radio-data.call"

#include "DataCall.h"

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/parseint.h>
#include <android-base/strings.h>
#include <arpa/inet.h>

#include "Rmnet.h"

namespace gauguin::data {

namespace {

using std::chrono::seconds;

constexpr uint32_t kServiceDpm = 0x2f;

// DPM
constexpr uint16_t kDpmOpenPort = 0x0020;
// NAS
constexpr uint32_t kServiceNas = 0x03;
constexpr uint16_t kNasGetServingSystem = 0x0024;
constexpr uint8_t kNasRoamingHome = 0x01;
constexpr uint8_t kNasRegistered = 0x01;
// WDA
constexpr uint16_t kWdaSetDataFormat = 0x0020;
// WDS
constexpr uint16_t kWdsStartNetwork = 0x0020;
constexpr uint16_t kWdsStopNetwork = 0x0021;
constexpr uint16_t kWdsPacketServiceStatus = 0x0022;
constexpr uint16_t kWdsGetCurrentSettings = 0x002d;
constexpr uint16_t kWdsSetIpFamily = 0x004d;
constexpr uint16_t kWdsBindMuxDataPort = 0x00a2;
constexpr uint16_t kWdsModifyProfile = 0x0028;
constexpr uint16_t kWdsGetProfileSettings = 0x002b;
constexpr uint16_t kWdsGetDefaultProfileNumber = 0x0049;
constexpr uint16_t kWdsGetLteAttachPdnList = 0x0094;
constexpr uint8_t kProfileType3gpp = 0;

// Data endpoint of the IPA on QRTR modems: embedded, interface 1
constexpr uint32_t kEndpointEmbedded = 4;
constexpr uint32_t kEndpointInterface = 1;

// WDA values
constexpr uint32_t kLlpRawIp = 2;
constexpr uint32_t kAggQmap = 5;
constexpr uint32_t kAggQmapV4 = 8;
constexpr uint32_t kAggQmapV5 = 9;

// QMI protocol error: the call is already up for this client
constexpr uint16_t kErrorNoEffect = 0x001a;

// rmnet flags (linux/if_link.h)
constexpr uint32_t kIngressDeaggregation = 1u << 0;
constexpr uint32_t kIngressCksumV4 = 1u << 2;
constexpr uint32_t kEgressCksumV4 = 1u << 3;
constexpr uint32_t kIngressCksumV5 = 1u << 4;
constexpr uint32_t kEgressCksumV5 = 1u << 5;

// Get Current Settings requested mask
constexpr uint32_t kSettingsDns = 1u << 4;
constexpr uint32_t kSettingsAddress = 1u << 8;
constexpr uint32_t kSettingsGateway = 1u << 9;
constexpr uint32_t kSettingsMtu = 1u << 13;
constexpr uint32_t kSettingsFamily = 1u << 15;

std::vector<uint8_t> endpointInfo() {
    std::vector<uint8_t> b;
    qmi::putU32(b, kEndpointEmbedded);
    qmi::putU32(b, kEndpointInterface);
    return b;
}

// The IPA device (rmnet_ipa0's parent); read directly, not through the
// /sys/class/net symlinks
std::string ipaSysfs(const std::string& file) {
    std::string s;
    android::base::ReadFileToString("/sys/devices/platform/soc@0/1e40000.ipa/" + file, &s);
    return android::base::Trim(s);
}

// IPv4 TLVs carry the address as a little-endian u32 of the host-order value
std::string ipv4(uint32_t v) {
    in_addr a = {.s_addr = htonl(v)};
    char buf[INET_ADDRSTRLEN];
    return inet_ntop(AF_INET, &a, buf, sizeof(buf)) ? buf : "";
}

std::string ipv6(const uint8_t* p) {
    char buf[INET6_ADDRSTRLEN];
    return inet_ntop(AF_INET6, p, buf, sizeof(buf)) ? buf : "";
}

int maskToPrefix(uint32_t mask) {
    return __builtin_popcount(mask);
}

}  // namespace

bool Modem::setup() {
    std::lock_guard<std::mutex> lk(mLock);
    if (mReady) return true;

    if (!rmnet::exists(kParent)) {
        LOG(ERROR) << kParent << " missing (IPA not up?)";
        return false;
    }
    if (!openDpmPort()) return false;
    if (!setDataFormat()) return false;
    rmnet::setUp(kParent, true);
    mReady = true;
    return true;
}

std::optional<bool> Modem::isRoaming() {
    qmi::Client nas(kServiceNas);
    if (!nas.connect(seconds(5))) return std::nullopt;
    auto r = nas.request(kNasGetServingSystem, qmi::Builder());
    if (!r || !r->ok()) return std::nullopt;
    // Serving system: u8 registration state (1 = registered), ...
    auto ss = r->tlvs.get(0x01);
    if (!ss || ss->empty() || (*ss)[0] != kNasRegistered) return std::nullopt;
    // 0 = roaming, 1 = home, others: operator-defined roaming indications
    auto ind = r->tlvs.u8(0x10);
    return ind && *ind != kNasRoamingHome;
}

std::optional<Profile> Modem::attachProfile() {
    qmi::Client wds(qmi::kServiceWds);
    if (!wds.connect(seconds(5))) return std::nullopt;

    // The first entry of the LTE attach PDN list; else the default profile
    int index = -1;
    auto r = wds.request(kWdsGetLteAttachPdnList, qmi::Builder());
    if (r && r->ok()) {
        auto l = r->tlvs.get(0x10);  // u8 count, u16 profile IDs
        if (l && l->size() >= 3 && (*l)[0] > 0) index = (*l)[1] | ((*l)[2] << 8);
    }
    if (index < 0) {
        std::vector<uint8_t> type;
        qmi::putU8(type, kProfileType3gpp);
        qmi::putU8(type, 0);  // family: embedded
        r = wds.request(kWdsGetDefaultProfileNumber, qmi::Builder().bytes(0x01, type));
        if (!r || !r->ok()) {
            LOG(ERROR) << "no attach or default profile";
            return std::nullopt;
        }
        index = r->tlvs.u8(0x01).value_or(1);
    }

    std::vector<uint8_t> id;
    qmi::putU8(id, kProfileType3gpp);
    qmi::putU8(id, index);
    r = wds.request(kWdsGetProfileSettings, qmi::Builder().bytes(0x01, id));
    if (!r || !r->ok()) {
        LOG(ERROR) << "WDS Get Profile Settings " << index << ": error 0x" << std::hex
                   << (r ? r->error : 0xffff);
        return std::nullopt;
    }
    Profile p;
    p.index = index;
    p.name = r->tlvs.string(0x10).value_or("");
    p.pdpType = r->tlvs.u8(0x11).value_or(0);
    p.apn = r->tlvs.string(0x14).value_or("");
    p.user = r->tlvs.string(0x1b).value_or("");
    p.password = r->tlvs.string(0x1c).value_or("");
    p.auth = r->tlvs.u8(0x1d).value_or(0);
    return p;
}

bool Modem::setAttachProfile(const Profile& want) {
    auto cur = attachProfile();
    if (!cur) return false;
    if (cur->apn == want.apn && cur->pdpType == want.pdpType && cur->auth == want.auth &&
        cur->user == want.user && cur->password == want.password) {
        LOG(INFO) << "attach profile " << cur->index << " already '" << want.apn << "' type "
                  << want.pdpType;
        return true;
    }
    qmi::Client wds(qmi::kServiceWds);
    if (!wds.connect(seconds(5))) return false;
    std::vector<uint8_t> id;
    qmi::putU8(id, kProfileType3gpp);
    qmi::putU8(id, cur->index);
    auto r = wds.request(kWdsModifyProfile, qmi::Builder()
                                                    .bytes(0x01, id)
                                                    .u8(0x11, want.pdpType)
                                                    .string(0x14, want.apn)
                                                    .string(0x1b, want.user)
                                                    .string(0x1c, want.password)
                                                    .u8(0x1d, want.auth));
    if (!r || !r->ok()) {
        LOG(ERROR) << "WDS Modify Profile " << cur->index << ": error 0x" << std::hex
                   << (r ? r->error : 0xffff);
        return false;
    }
    LOG(INFO) << "attach profile " << cur->index << ": '" << cur->apn << "' type "
              << cur->pdpType << " -> '" << want.apn << "' type " << want.pdpType;
    return true;
}

bool Modem::setAttachPdpType(int pdpType) {
    auto cur = attachProfile();
    if (!cur) return false;
    qmi::Client wds(qmi::kServiceWds);
    if (!wds.connect(seconds(5))) return false;
    std::vector<uint8_t> id;
    qmi::putU8(id, kProfileType3gpp);
    qmi::putU8(id, cur->index);
    auto r = wds.request(kWdsModifyProfile, qmi::Builder().bytes(0x01, id).u8(0x11, pdpType));
    if (!r || !r->ok()) return false;
    LOG(INFO) << "attach profile " << cur->index << " PDP type " << cur->pdpType << " -> "
              << pdpType;
    return true;
}

void Modem::invalidate() {
    std::lock_guard<std::mutex> lk(mLock);
    mReady = false;
}

bool Modem::openDpmPort() {
    uint32_t tx, rx;
    if (!android::base::ParseUint(ipaSysfs("modem/tx_endpoint_id"), &tx) ||
        !android::base::ParseUint(ipaSysfs("modem/rx_endpoint_id"), &rx)) {
        LOG(WARNING) << "no IPA modem endpoint IDs in sysfs, skipping DPM";
        return true;
    }
    qmi::Client dpm(kServiceDpm);
    if (!dpm.connect(seconds(5))) return false;

    // The modem's TX endpoint feeds the IPA's RX port and vice versa
    std::vector<uint8_t> ports;
    qmi::putU8(ports, 1);
    qmi::putU32(ports, kEndpointEmbedded);
    qmi::putU32(ports, kEndpointInterface);
    qmi::putU32(ports, tx);
    qmi::putU32(ports, rx);
    auto r = dpm.request(kDpmOpenPort, qmi::Builder().bytes(0x11, ports));
    if (!r) return false;
    // Already open (e.g. HAL restart) is fine
    if (!r->ok())
        LOG(WARNING) << "DPM Open Port: error 0x" << std::hex << r->error;
    else
        LOG(INFO) << "DPM port open, modem endpoints tx " << tx << " rx " << rx;
    return true;
}

bool Modem::setDataFormat() {
    qmi::Client wda(qmi::kServiceWda);
    if (!wda.connect(seconds(5))) return false;

    // QMAPv5 first, as the IPA reports MAPv5 checksum offload; then older
    struct Format {
        uint32_t agg;
        uint32_t flags;
        unsigned headroom;  // QMAP header + checksum header
    };
    const bool v5 = android::base::StartsWith(ipaSysfs("feature/rx_offload"), "MAPv5");
    const bool v4 = android::base::StartsWith(ipaSysfs("feature/rx_offload"), "MAPv4");
    std::vector<Format> formats;
    if (v5) formats.push_back({kAggQmapV5, kIngressCksumV5 | kEgressCksumV5, 8});
    if (v4 || v5) formats.push_back({kAggQmapV4, kIngressCksumV4 | kEgressCksumV4, 8});
    formats.push_back({kAggQmap, 0, 4});

    for (const auto& f : formats) {
        auto r = wda.request(kWdaSetDataFormat, qmi::Builder()
                                                        .u32(0x11, kLlpRawIp)
                                                        .u32(0x12, f.agg)
                                                        .u32(0x13, f.agg)
                                                        .u32(0x15, 32)
                                                        .u32(0x16, 32768)
                                                        .bytes(0x17, endpointInfo()));
        if (!r) return false;
        if (r->ok()) {
            LOG(INFO) << "data format: raw IP, aggregation " << f.agg << ", LLP "
                      << r->tlvs.u32(0x11).value_or(0) << ", DL "
                      << r->tlvs.u32(0x13).value_or(0) << " max "
                      << r->tlvs.u32(0x15).value_or(0) << "/" << r->tlvs.u32(0x16).value_or(0);
            mRmnetFlags = kIngressDeaggregation | f.flags;
            mLinkMtu = 1500 - f.headroom;
            return true;
        }
        LOG(WARNING) << "WDA Set Data Format aggregation " << f.agg << ": error 0x" << std::hex
                     << r->error;
    }
    return false;
}

Call::Call(Modem& modem, int cid, uint8_t muxId)
    : mModem(modem), mCid(cid), mMuxId(muxId), mIfname("rmnet_data" + std::to_string(muxId - 1)) {}

Call::~Call() {
    stop();
}

bool Call::active() {
    std::lock_guard<std::mutex> lk(mLock);
    return mV4.up || mV6.up;
}

FamilySettings Call::v4() {
    std::lock_guard<std::mutex> lk(mLock);
    return mV4;
}

FamilySettings Call::v6() {
    std::lock_guard<std::mutex> lk(mLock);
    return mV6;
}

bool Call::start(const CallParams& p, int* qmiCallEnd, int* verboseType, int* verboseReason) {
    *qmiCallEnd = *verboseType = *verboseReason = 0;
    if (!mModem.setup()) return false;

    rmnet::deleteLink(mIfname);
    if (!rmnet::createLink(Modem::kParent, mIfname, mMuxId, mModem.rmnetFlags())) return false;

    bool any = false;
    if (p.ipv4) {
        std::unique_ptr<qmi::Client> c;
        FamilySettings s;
        if (startFamily(p, 4, c, s, qmiCallEnd, verboseType, verboseReason)) {
            std::lock_guard<std::mutex> lk(mLock);
            mWds4 = std::move(c);
            mV4 = s;
            any = true;
        }
    }
    if (p.ipv6) {
        std::unique_ptr<qmi::Client> c;
        FamilySettings s;
        int e, vt, vr;
        if (startFamily(p, 6, c, s, &e, &vt, &vr)) {
            std::lock_guard<std::mutex> lk(mLock);
            mWds6 = std::move(c);
            mV6 = s;
            any = true;
        } else if (!any && !*verboseType && !*qmiCallEnd) {
            // Keep the IPv4 reason if both failed
            *qmiCallEnd = e;
            *verboseType = vt;
            *verboseReason = vr;
        }
    }
    if (!any) {
        rmnet::deleteLink(mIfname);
        return false;
    }

    unsigned mtu = mModem.linkMtu();
    for (unsigned m : {v4().mtu, v6().mtu})
        if (m && m < mtu) mtu = m;
    rmnet::setMtu(mIfname, mtu);
    rmnet::setUp(mIfname, true);
    for (const FamilySettings& s : {v4(), v6()})
        if (s.up) rmnet::addAddress(mIfname, s.address.address, s.address.prefix);
    return true;
}

bool Call::startFamily(const CallParams& p, int family, std::unique_ptr<qmi::Client>& client,
                       FamilySettings& s, int* qmiCallEnd, int* verboseType, int* verboseReason) {
    client = std::make_unique<qmi::Client>(qmi::kServiceWds);
    client->setIndicationHandler([this, family](uint16_t id, const qmi::Tlvs& t) {
        onIndication(family, id, t);
    });
    client->setServiceLostHandler([this, family] {
        onIndication(family, kWdsPacketServiceStatus, qmi::Tlvs());
    });
    if (!client->connect(seconds(5))) return false;

    auto r = client->request(kWdsBindMuxDataPort,
                             qmi::Builder().bytes(0x10, endpointInfo()).u8(0x11, mMuxId));
    if (!r || !r->ok()) {
        LOG(ERROR) << "WDS Bind Mux Data Port " << int(mMuxId) << ": error 0x" << std::hex
                   << (r ? r->error : 0xffff);
        return false;
    }
    r = client->request(kWdsSetIpFamily, qmi::Builder().u8(0x01, family));
    if (!r || !r->ok())
        LOG(WARNING) << "WDS Set IP Family " << family << " failed";

    qmi::Builder start;
    if (!p.apn.empty()) start.string(0x14, p.apn);
    start.u8(0x16, p.auth);
    if (p.auth) {
        start.string(0x17, p.user);
        start.string(0x18, p.password);
    }
    start.u8(0x19, family);
    r = client->request(kWdsStartNetwork, start, std::chrono::seconds(60));
    if (!r) return false;
    if (!r->ok() && r->error != kErrorNoEffect) {
        *qmiCallEnd = r->tlvs.u16(0x10).value_or(0);
        if (auto v = r->tlvs.get(0x11); v && v->size() >= 4) {
            *verboseType = (*v)[0] | ((*v)[1] << 8);
            *verboseReason = int16_t((*v)[2] | ((*v)[3] << 8));
        }
        LOG(ERROR) << "WDS Start Network IPv" << family << " APN '" << p.apn << "': error 0x"
                   << std::hex << r->error << std::dec << ", call end " << *qmiCallEnd
                   << ", verbose " << *verboseType << "/" << *verboseReason;
        return false;
    }
    s.handle = r->tlvs.u32(0x01).value_or(0xffffffff);
    s.up = true;
    if (!readSettings(*client, family, s)) {
        client->request(kWdsStopNetwork, qmi::Builder().u32(0x01, s.handle));
        return false;
    }
    LOG(INFO) << "IPv" << family << " up on " << mIfname << ": " << s.address.address << "/"
              << s.address.prefix << " gw " << s.gateway << " mtu " << s.mtu;
    return true;
}

bool Call::readSettings(qmi::Client& client, int family, FamilySettings& s) {
    auto r = client.request(kWdsGetCurrentSettings,
                            qmi::Builder().u32(0x10, kSettingsDns | kSettingsAddress |
                                                             kSettingsGateway | kSettingsMtu |
                                                             kSettingsFamily));
    if (!r || !r->ok()) {
        LOG(ERROR) << "WDS Get Current Settings failed";
        return false;
    }
    const auto& t = r->tlvs;
    s.mtu = t.u32(0x29).value_or(0);
    if (family == 4) {
        auto addr = t.u32(0x1e);
        if (!addr) {
            LOG(ERROR) << "no IPv4 address";
            return false;
        }
        s.address.address = ipv4(*addr);
        s.address.prefix = maskToPrefix(t.u32(0x21).value_or(0xffffffff));
        if (auto gw = t.u32(0x20)) s.gateway = ipv4(*gw);
        for (uint8_t id : {0x15, 0x16})
            if (auto d = t.u32(id); d && *d) s.dns.push_back(ipv4(*d));
    } else {
        auto a = t.get(0x25);
        if (!a || a->size() < 17) {
            LOG(ERROR) << "no IPv6 address";
            return false;
        }
        s.address.address = ipv6(a->data());
        s.address.prefix = (*a)[16];
        if (auto g = t.get(0x26); g && g->size() >= 16) s.gateway = ipv6(g->data());
        for (uint8_t id : {0x27, 0x28})
            if (auto d = t.get(id); d && d->size() >= 16) s.dns.push_back(ipv6(d->data()));
    }
    return true;
}

void Call::onIndication(int family, uint16_t msgId, const qmi::Tlvs& tlvs) {
    if (msgId != kWdsPacketServiceStatus) return;
    // Connection status: u8 status (1 = disconnected), u8 reconfiguration
    auto st = tlvs.get(0x01);
    bool disconnected = !st || st->empty() || (*st)[0] == 1;
    if (!disconnected) return;

    bool lost = false;
    {
        std::lock_guard<std::mutex> lk(mLock);
        FamilySettings& s = family == 4 ? mV4 : mV6;
        if (!s.up) return;
        s.up = false;
        lost = !mV4.up && !mV6.up;
    }
    LOG(WARNING) << "IPv" << family << " call on " << mIfname << " ended, reason "
                 << tlvs.u16(0x10).value_or(0);
    if (!st) mModem.invalidate();  // the modem went away
    if (lost && mLost) mLost(this);
}

void Call::stop() {
    std::unique_ptr<qmi::Client> c4, c6;
    FamilySettings s4, s6;
    {
        std::lock_guard<std::mutex> lk(mLock);
        c4 = std::move(mWds4);
        c6 = std::move(mWds6);
        s4 = mV4;
        s6 = mV6;
        mV4.up = mV6.up = false;
    }
    if (c4 && s4.up) c4->request(kWdsStopNetwork, qmi::Builder().u32(0x01, s4.handle));
    if (c6 && s6.up) c6->request(kWdsStopNetwork, qmi::Builder().u32(0x01, s6.handle));
    c4.reset();
    c6.reset();
    rmnet::deleteLink(mIfname);
}

}  // namespace gauguin::data
