/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "radio-data.qmi"

#include "Qmi.h"

#include <android-base/logging.h>
#include <libqrtr.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstring>

namespace gauguin::qmi {

namespace {

// QMI message header on QRTR (no QMUX header): type, txn, msg id, length
constexpr uint8_t kTypeRequest = 0x00;
constexpr uint8_t kTypeResponse = 0x02;
constexpr uint8_t kTypeIndication = 0x04;
constexpr size_t kHeaderLen = 7;

// Result TLV of every response: u16 result, u16 error
constexpr uint8_t kTlvResult = 0x02;

uint16_t le16(const uint8_t* p) {
    return p[0] | (p[1] << 8);
}

}  // namespace

void putU8(std::vector<uint8_t>& v, uint8_t x) {
    v.push_back(x);
}

void putU16(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back(x & 0xff);
    v.push_back(x >> 8);
}

void putU32(std::vector<uint8_t>& v, uint32_t x) {
    for (int i = 0; i < 4; i++) v.push_back((x >> (8 * i)) & 0xff);
}

std::optional<Tlvs> Tlvs::parse(const uint8_t* data, size_t len) {
    Tlvs t;
    size_t off = 0;
    while (off < len) {
        if (len - off < 3) return std::nullopt;
        uint8_t type = data[off];
        uint16_t tlen = le16(data + off + 1);
        off += 3;
        if (len - off < tlen) return std::nullopt;
        t.mTlvs[type].assign(data + off, data + off + tlen);
        off += tlen;
    }
    return t;
}

const std::vector<uint8_t>* Tlvs::get(uint8_t type) const {
    auto it = mTlvs.find(type);
    return it == mTlvs.end() ? nullptr : &it->second;
}

std::optional<uint8_t> Tlvs::u8(uint8_t type) const {
    auto v = get(type);
    if (!v || v->size() < 1) return std::nullopt;
    return (*v)[0];
}

std::optional<uint16_t> Tlvs::u16(uint8_t type) const {
    auto v = get(type);
    if (!v || v->size() < 2) return std::nullopt;
    return le16(v->data());
}

std::optional<uint32_t> Tlvs::u32(uint8_t type) const {
    auto v = get(type);
    if (!v || v->size() < 4) return std::nullopt;
    const uint8_t* p = v->data();
    return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24);
}

std::optional<std::string> Tlvs::string(uint8_t type) const {
    auto v = get(type);
    if (!v) return std::nullopt;
    return std::string(v->begin(), v->end());
}

Builder& Builder::bytes(uint8_t type, const std::vector<uint8_t>& b) {
    mData.push_back(type);
    putU16(mData, b.size());
    mData.insert(mData.end(), b.begin(), b.end());
    return *this;
}

Builder& Builder::u8(uint8_t type, uint8_t v) {
    return bytes(type, {v});
}

Builder& Builder::u16(uint8_t type, uint16_t v) {
    std::vector<uint8_t> b;
    putU16(b, v);
    return bytes(type, b);
}

Builder& Builder::u32(uint8_t type, uint32_t v) {
    std::vector<uint8_t> b;
    putU32(b, v);
    return bytes(type, b);
}

Builder& Builder::string(uint8_t type, const std::string& s) {
    return bytes(type, std::vector<uint8_t>(s.begin(), s.end()));
}

Client::~Client() {
    disconnect();
}

bool Client::connect(std::chrono::milliseconds timeout) {
    disconnect();

    mSock = qrtr_open(0);
    if (mSock < 0) {
        PLOG(ERROR) << "qrtr_open";
        return false;
    }
    mStopFd = eventfd(0, EFD_CLOEXEC);
    {
        std::lock_guard<std::mutex> lk(mLock);
        mHaveServer = false;
        mServerLost = false;
    }
    mThread = std::thread(&Client::reader, this);

    // Instance 0 matches any instance
    if (qrtr_new_lookup(mSock, mService, 0, 0) < 0) {
        PLOG(ERROR) << "qrtr_new_lookup";
        disconnect();
        return false;
    }

    std::unique_lock<std::mutex> lk(mLock);
    if (!mCond.wait_for(lk, timeout, [this] { return mHaveServer; })) {
        LOG(ERROR) << "QMI service " << mService << " not found";
        lk.unlock();
        disconnect();
        return false;
    }
    LOG(INFO) << "QMI service " << mService << " at " << mNode << ":" << mPort;
    return true;
}

bool Client::connected() {
    std::lock_guard<std::mutex> lk(mLock);
    return mSock >= 0 && mHaveServer && !mServerLost;
}

void Client::disconnect() {
    if (mThread.joinable()) {
        uint64_t one = 1;
        (void)!write(mStopFd, &one, sizeof(one));
        mThread.join();
    }
    if (mSock >= 0) qrtr_close(mSock);
    if (mStopFd >= 0) close(mStopFd);
    mSock = mStopFd = -1;

    std::lock_guard<std::mutex> lk(mLock);
    mHaveServer = false;
    for (auto& [txn, resp] : mPending) resp.reset();
    mCond.notify_all();
}

std::optional<Response> Client::request(uint16_t msgId, const Builder& req,
                                        std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> lk(mLock);
    if (mSock < 0 || !mHaveServer || mServerLost) return std::nullopt;

    uint16_t txn = mNextTxn++;
    if (mNextTxn == 0) mNextTxn = 1;

    const auto& body = req.data();
    std::vector<uint8_t> msg;
    putU8(msg, kTypeRequest);
    putU16(msg, txn);
    putU16(msg, msgId);
    putU16(msg, body.size());
    msg.insert(msg.end(), body.begin(), body.end());

    mPending[txn] = std::nullopt;
    if (qrtr_sendto(mSock, mNode, mPort, msg.data(), msg.size()) < 0) {
        PLOG(ERROR) << "qrtr_sendto msg 0x" << std::hex << msgId;
        mPending.erase(txn);
        return std::nullopt;
    }

    bool got = mCond.wait_for(lk, timeout, [&] {
        return mPending[txn].has_value() || mServerLost || mSock < 0;
    });
    auto raw = std::move(mPending[txn]);
    mPending.erase(txn);
    if (!got || !raw) {
        LOG(ERROR) << "no response to msg 0x" << std::hex << msgId;
        return std::nullopt;
    }

    auto tlvs = Tlvs::parse(raw->data(), raw->size());
    if (!tlvs) {
        LOG(ERROR) << "malformed response to msg 0x" << std::hex << msgId;
        return std::nullopt;
    }
    Response r;
    auto res = tlvs->get(kTlvResult);
    if (!res || res->size() < 4) {
        LOG(ERROR) << "no result TLV in response to msg 0x" << std::hex << msgId;
        return std::nullopt;
    }
    r.result = le16(res->data());
    r.error = le16(res->data() + 2);
    r.tlvs = std::move(*tlvs);
    return r;
}

void Client::reader() {
    std::vector<uint8_t> buf(65536);
    for (;;) {
        struct pollfd fds[2] = {{mSock, POLLIN, 0}, {mStopFd, POLLIN, 0}};
        if (poll(fds, 2, -1) < 0) {
            if (errno == EINTR) continue;
            PLOG(ERROR) << "poll";
            return;
        }
        if (fds[1].revents) return;
        if (!(fds[0].revents & POLLIN)) continue;

        uint32_t node, port;
        int n = qrtr_recvfrom(mSock, buf.data(), buf.size(), &node, &port);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            // ENETRESET etc. when the remote goes away; wait for the
            // control messages instead of spinning
            PLOG(WARNING) << "qrtr_recvfrom";
            continue;
        }
        if (port == QRTR_PORT_CTRL)
            handleControl(buf.data(), n);
        else
            handleData(buf.data(), n);
    }
}

void Client::handleControl(const uint8_t* buf, size_t len) {
    struct sockaddr_qrtr sq = {};
    sq.sq_family = AF_QIPCRTR;
    sq.sq_port = QRTR_PORT_CTRL;
    struct qrtr_packet pkt = {};
    if (qrtr_decode(&pkt, const_cast<uint8_t*>(buf), len, &sq) < 0) return;

    bool lost = false;
    {
        std::lock_guard<std::mutex> lk(mLock);
        if (pkt.type == QRTR_TYPE_NEW_SERVER) {
            // The end of the initial lookup list is an all-zero entry
            if (pkt.service == mService && !mHaveServer) {
                mNode = pkt.node;
                mPort = pkt.port;
                mHaveServer = true;
                mServerLost = false;
                mCond.notify_all();
            }
        } else if (pkt.type == QRTR_TYPE_DEL_SERVER) {
            if (mHaveServer && pkt.node == mNode && pkt.port == mPort) lost = true;
        } else if (pkt.type == QRTR_TYPE_BYE) {
            if (mHaveServer && pkt.node == mNode) lost = true;
        }
        if (lost) {
            LOG(WARNING) << "QMI service " << mService << " went away";
            mHaveServer = false;
            mServerLost = true;
            mCond.notify_all();
        }
    }
    if (lost && mServiceLost) mServiceLost();
}

void Client::handleData(const uint8_t* buf, size_t len) {
    if (len < kHeaderLen) return;
    uint8_t type = buf[0];
    uint16_t txn = le16(buf + 1);
    uint16_t msgId = le16(buf + 3);
    uint16_t msgLen = le16(buf + 5);
    if (len - kHeaderLen < msgLen) return;
    const uint8_t* body = buf + kHeaderLen;

    if (type == kTypeResponse) {
        std::lock_guard<std::mutex> lk(mLock);
        auto it = mPending.find(txn);
        if (it == mPending.end()) return;
        it->second.emplace(body, body + msgLen);
        mCond.notify_all();
    } else if (type == kTypeIndication) {
        auto tlvs = Tlvs::parse(body, msgLen);
        if (tlvs && mIndication) mIndication(msgId, *tlvs);
    }
}

}  // namespace gauguin::qmi
