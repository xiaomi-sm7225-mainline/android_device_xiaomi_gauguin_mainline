/*
 * Mobile data calls on a QRTR modem with the upstream IPA + rmnet data
 * path, in the way ModemManager does it:
 *  - once per modem boot: DPM Open Port (IPA endpoint IDs from sysfs) and
 *    WDA Set Data Format (raw IP, QMAP aggregation) for endpoint (4, 1);
 *  - per call: an rmnet link with its own mux ID on rmnet_ipa0, and one WDS
 *    client per IP family, bound to that mux ID, started with the APN.
 * Android (netd) then puts the addresses and routes on the rmnet link.
 */
#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "Qmi.h"

namespace gauguin::data {

struct Address {
    std::string address;  // without prefix
    int prefix = 0;
};

struct FamilySettings {
    bool up = false;
    uint32_t handle = 0;
    Address address;
    std::string gateway;
    std::vector<std::string> dns;
    unsigned mtu = 0;
};

struct CallParams {
    std::string apn;
    int auth = 0;  // QMI bitmask: 1 PAP, 2 CHAP
    std::string user;
    std::string password;
    bool ipv4 = true;
    bool ipv6 = false;
};

class Call;

// Modem-wide data path setup; redone after a modem restart
class Modem {
  public:
    static constexpr const char* kParent = "rmnet_ipa0";

    bool setup();
    void invalidate();
    // From the modem's serving system (NAS); false if unknown
    bool isRoaming();
    uint32_t rmnetFlags() const { return mRmnetFlags; }
    unsigned linkMtu() const { return mLinkMtu; }

  private:
    bool openDpmPort();
    bool setDataFormat();

    std::mutex mLock;
    bool mReady = false;
    uint32_t mRmnetFlags = 0;
    unsigned mLinkMtu = 1500;
};

class Call {
  public:
    // Called (from a QMI thread) when the network ends the call
    using LostHandler = std::function<void(Call*)>;

    Call(Modem& modem, int cid, uint8_t muxId);
    ~Call();

    // On failure, *qmiCallEnd holds the WDS call end reason if any
    bool start(const CallParams& p, int* qmiCallEnd, int* verboseType, int* verboseReason);
    void stop();

    void setLostHandler(LostHandler h) { mLost = std::move(h); }

    int cid() const { return mCid; }
    const std::string& ifname() const { return mIfname; }
    bool active();
    FamilySettings v4();
    FamilySettings v6();

  private:
    bool startFamily(const CallParams& p, int family, std::unique_ptr<qmi::Client>& client,
                     FamilySettings& s, int* qmiCallEnd, int* verboseType, int* verboseReason);
    bool readSettings(qmi::Client& client, int family, FamilySettings& s);
    void onIndication(int family, uint16_t msgId, const qmi::Tlvs& tlvs);

    Modem& mModem;
    const int mCid;
    const uint8_t mMuxId;
    const std::string mIfname;

    std::mutex mLock;
    std::unique_ptr<qmi::Client> mWds4;
    std::unique_ptr<qmi::Client> mWds6;
    FamilySettings mV4;
    FamilySettings mV6;
    LostHandler mLost;
};

}  // namespace gauguin::data
