/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Minimal QMI client over QRTR: finds a QMI service with a QRTR lookup,
 * sends requests (QMI header + TLVs, no QMUX on QRTR) and matches the
 * responses by transaction ID; indications go to a callback.
 */
#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace gauguin::qmi {

// QMI service IDs
constexpr uint32_t kServiceWds = 0x01;
constexpr uint32_t kServiceWda = 0x1a;

// TLVs of one message, by type
class Tlvs {
  public:
    Tlvs() = default;
    static std::optional<Tlvs> parse(const uint8_t* data, size_t len);

    bool has(uint8_t type) const { return mTlvs.count(type); }
    const std::vector<uint8_t>* get(uint8_t type) const;
    std::optional<uint8_t> u8(uint8_t type) const;
    std::optional<uint16_t> u16(uint8_t type) const;
    std::optional<uint32_t> u32(uint8_t type) const;
    std::optional<std::string> string(uint8_t type) const;

  private:
    std::map<uint8_t, std::vector<uint8_t>> mTlvs;
};

// Request TLVs, little endian
class Builder {
  public:
    Builder& u8(uint8_t type, uint8_t v);
    Builder& u16(uint8_t type, uint16_t v);
    Builder& u32(uint8_t type, uint32_t v);
    Builder& string(uint8_t type, const std::string& s);
    Builder& bytes(uint8_t type, const std::vector<uint8_t>& b);
    const std::vector<uint8_t>& data() const { return mData; }

  private:
    std::vector<uint8_t> mData;
};

// Little-endian packing helpers for structured TLVs
void putU8(std::vector<uint8_t>& v, uint8_t x);
void putU16(std::vector<uint8_t>& v, uint16_t x);
void putU32(std::vector<uint8_t>& v, uint32_t x);

struct Response {
    uint16_t result = 1;  // 0 = success
    uint16_t error = 0;   // QMI protocol error
    Tlvs tlvs;
    bool ok() const { return result == 0; }
};

class Client {
  public:
    using IndicationHandler = std::function<void(uint16_t msgId, const Tlvs& tlvs)>;
    using ServiceLostHandler = std::function<void()>;

    explicit Client(uint32_t service) : mService(service) {}
    ~Client();
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    void setIndicationHandler(IndicationHandler h) { mIndication = std::move(h); }
    void setServiceLostHandler(ServiceLostHandler h) { mServiceLost = std::move(h); }

    // Opens a socket and waits for the service to show up
    bool connect(std::chrono::milliseconds timeout);
    bool connected();
    void disconnect();

    // nullopt: no response (timeout, transport error)
    std::optional<Response> request(uint16_t msgId, const Builder& req,
                                    std::chrono::milliseconds timeout = std::chrono::seconds(5));

  private:
    void reader();
    void handleControl(const uint8_t* buf, size_t len);
    void handleData(const uint8_t* buf, size_t len);

    const uint32_t mService;
    int mSock = -1;
    int mStopFd = -1;
    std::thread mThread;

    std::mutex mLock;
    std::condition_variable mCond;
    bool mHaveServer = false;
    bool mServerLost = false;
    uint32_t mNode = 0;
    uint32_t mPort = 0;
    uint16_t mNextTxn = 1;
    std::map<uint16_t, std::optional<std::vector<uint8_t>>> mPending;

    IndicationHandler mIndication;
    ServiceLostHandler mServiceLost;
};

}  // namespace gauguin::qmi
