//
// ntid_gxfp_transport.cpp
// NativeTouchID
//
// Copyright © 2026 lzhoang2801. All rights reserved.
//

#include "ntid_gxfp_transport.hpp"

#include <IOKit/IOKitLib.h>
#include <errno.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../core/ntid_gxfp_client.hpp"
#include "NativeTouchIDGxfpShared.h"

namespace {

constexpr uint32_t kXferWaitUs = 1000U;
constexpr uint32_t kPollIntervalUs = 2000U;

uint64_t monotonicMs() {
    struct timespec ts {};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000ULL + static_cast<uint64_t>(ts.tv_nsec) / 1000000ULL;
}

int errnoFromIoReturn(IOReturn ret) {
    if (ret == kIOReturnSuccess)
        return 0;
    if (ret == kIOReturnNotPrivileged)
        return -EPERM;
    if (ret == kIOReturnNotReady || ret == kIOReturnNotOpen || ret == kIOReturnNotFound ||
        ret == kIOReturnNotAttached)
        return -ENODEV;
    if (ret == kIOReturnBadArgument)
        return -EINVAL;
    if (ret == kIOReturnMessageTooLarge)
        return -EMSGSIZE;
    if (ret == kIOReturnBadMessageID)
        return -EBADMSG;
    if (ret == kIOReturnTimeout)
        return -ETIMEDOUT;
    return -EIO;
}

bool isNoResponseError(IOReturn ret) {
    return ret == kIOReturnBadMessageID || ret == kIOReturnMessageTooLarge || ret == kIOReturnTimeout;
}

} // namespace

int NTIDGxfpTransport::sendMp(uint8_t type, const uint8_t *payload, size_t payloadLength) {
    if (payloadLength > NTID_GXFP_MP_TX_PAYLOAD_MAX || (payloadLength != 0 && !payload))
        return -EMSGSIZE;
    IOReturn ret = client_.sendMp(type, payload, static_cast<uint32_t>(payloadLength));
    return errnoFromIoReturn(ret);
}

int NTIDGxfpTransport::receiveFrame(std::vector<uint8_t> &frameOut, uint32_t timeoutMs) {
    uint64_t deadline = monotonicMs() + timeoutMs;
    for (;;) {
        NTIDGxfpReceiveMpOut meta {};
        IOReturn ret = client_.receiveMp(meta);
        if (ret == kIOReturnSuccess) {
            if (meta.frameLength < gxfp5130::kMpHeaderLen || meta.frameLength > NTID_GXFP_MP_FRAME_MAX ||
                meta.mpLength + gxfp5130::kMpHeaderLen != meta.frameLength)
                return -EBADMSG;
            std::vector<uint8_t> frame(meta.frameLength);
            uint32_t off = 0;
            while (off < meta.frameLength) {
                uint32_t want = meta.frameLength - off;
                if (want > NTID_GXFP_READ_CHUNK_MAX)
                    want = NTID_GXFP_READ_CHUNK_MAX;
                NTIDGxfpReadRxOut chunk {};
                IOReturn readRet = client_.readRx(off, want, chunk);
                if (readRet != kIOReturnSuccess)
                    return errnoFromIoReturn(readRet);
                if (chunk.length != want)
                    return -EBADMSG;
                memcpy(frame.data() + off, chunk.data, want);
                off += want;
            }
            frameOut = std::move(frame);
            return 0;
        }
        if (!isNoResponseError(ret))
            return errnoFromIoReturn(ret);

        uint64_t now = monotonicMs();
        if (now >= deadline)
            return -ETIMEDOUT;
        uint64_t remainUs = (deadline - now) * 1000ULL;
        useconds_t sleepUs = static_cast<useconds_t>(remainUs < kPollIntervalUs ? remainUs : kPollIntervalUs);
        if (sleepUs != 0)
            usleep(sleepUs);
    }
}

int NTIDGxfpTransport::flushRxq() {
    return errnoFromIoReturn(client_.flushRx());
}

int NTIDGxfpTransport::waitSelected(uint8_t expectCmd,
                                    uint32_t timeoutMs,
                                    const Selector &selector,
                                    std::vector<uint8_t> &responseBodyOut) {
    uint64_t deadline = monotonicMs() + timeoutMs;
    for (;;) {
        uint64_t now = monotonicMs();
        uint32_t remain = now < deadline ? static_cast<uint32_t>(deadline - now) : 0U;
        std::vector<uint8_t> frame;
        int rc = receiveFrame(frame, remain);
        if (rc != 0)
            return rc;

        gxfp5130::MpFrameView mp {};
        if (!gxfp5130::parseMpFrame(frame.data(), frame.size(), mp)) {
            if (monotonicMs() >= deadline)
                return -ETIMEDOUT;
            continue;
        }
        if (mp.type != gxfp5130::kMpTypeCmd) {
            if (monotonicMs() >= deadline)
                return -ETIMEDOUT;
            continue;
        }
        gxfp5130::GoodixFrameView goodix {};
        if (!gxfp5130::parseGoodixFrame(mp.payload, mp.payloadLength, goodix) || !goodix.checksumOk ||
            goodix.cmd != expectCmd) {
            if (monotonicMs() >= deadline)
                return -ETIMEDOUT;
            continue;
        }
        if (selector && !selector(goodix)) {
            if (monotonicMs() >= deadline)
                return -ETIMEDOUT;
            continue;
        }
        responseBodyOut.assign(mp.payload, mp.payload + mp.payloadLength);
        return 0;
    }
}

int NTIDGxfpTransport::requestSelected(uint8_t reqCmd,
                                       uint8_t expectCmd,
                                       const uint8_t *payload,
                                       size_t payloadLength,
                                       std::vector<uint8_t> &responseBodyOut,
                                       uint32_t tries,
                                       uint32_t timeoutMs,
                                       const Selector &selector) {
    std::vector<uint8_t> goodixBody;
    if (!gxfp5130::buildGoodixFrame(reqCmd, payload, payloadLength, goodixBody))
        return -EMSGSIZE;

    uint32_t attempts = tries ? tries : 1U;
    for (uint32_t attempt = 0; attempt < attempts; attempt++) {
        int rc = sendMp(gxfp5130::kMpTypeCmd, goodixBody.data(), goodixBody.size());
        if (rc != 0)
            return rc;
        // Matches the synchronous Linux xfer wait (gxfp_espi_xfer: 1000 us).
        usleep(kXferWaitUs);
        rc = waitSelected(expectCmd, timeoutMs, selector, responseBodyOut);
        if (rc == -ETIMEDOUT)
            continue;
        return rc;
    }
    return -ETIMEDOUT;
}

int NTIDGxfpTransport::readFirmwareVersion(std::vector<uint8_t> &rawOut) {
    const uint8_t reqPayload[1] {0x01};
    std::vector<uint8_t> body;
    int rc = requestSelected(gxfp5130::kCmdFirmwareVersion,
                             gxfp5130::kCmdFirmwareVersion,
                             reqPayload,
                             sizeof(reqPayload),
                             body,
                             3,
                             500);
    if (rc != 0)
        return rc;
    gxfp5130::GoodixFrameView frame {};
    if (!gxfp5130::parseGoodixFrame(body.data(), body.size(), frame) || !frame.checksumOk ||
        frame.cmd != gxfp5130::kCmdFirmwareVersion)
        return -EBADMSG;
    if (frame.payloadLength == 0)
        return -ENODATA;
    rawOut.assign(frame.payload, frame.payload + frame.payloadLength);
    return 0;
}

int NTIDGxfpTransport::queryMcuState(std::vector<uint8_t> &statePayloadOut) {
    int rc = flushRxq();
    if (rc != 0)
        return rc;

    struct timespec ts {};
    clock_gettime(CLOCK_REALTIME, &ts);
    uint8_t trigger[5] {};
    gxfp5130::buildMcuStateTrigger(static_cast<uint64_t>(ts.tv_sec), static_cast<uint64_t>(ts.tv_nsec), trigger);

    std::vector<uint8_t> body;
    rc = requestSelected(gxfp5130::kCmdMcuStateTrigger,
                         gxfp5130::kCmdMcuStateQuery,
                         trigger,
                         sizeof(trigger),
                         body,
                         1,
                         500);
    if (rc != 0)
        return rc;
    gxfp5130::GoodixFrameView frame {};
    if (!gxfp5130::parseGoodixFrame(body.data(), body.size(), frame) || !frame.checksumOk ||
        frame.cmd != gxfp5130::kCmdMcuStateQuery || !frame.payload ||
        frame.payloadLength < gxfp5130::kMcuStateLen)
        return -EBADMSG;
    statePayloadOut.assign(frame.payload, frame.payload + frame.payloadLength);
    return 0;
}

int NTIDGxfpTransport::readRegister(uint16_t reg, uint8_t *out, uint16_t length) {
    if (!out || length == 0)
        return -EINVAL;
    uint8_t reqPayload[5] {};
    gxfp5130::buildRegisterReadRequest(reg, length, reqPayload);
    std::vector<uint8_t> body;
    int rc = requestSelected(gxfp5130::kCmdRegRead,
                             gxfp5130::kCmdRegRead,
                             reqPayload,
                             sizeof(reqPayload),
                             body,
                             3,
                             500);
    if (rc != 0)
        return rc;
    gxfp5130::GoodixFrameView frame {};
    if (!gxfp5130::parseGoodixFrame(body.data(), body.size(), frame) || !frame.checksumOk ||
        frame.cmd != gxfp5130::kCmdRegRead || !frame.payload || frame.payloadLength < length)
        return -EBADMSG;
    memcpy(out, frame.payload, length);
    return 0;
}

int NTIDGxfpTransport::readChipId(uint16_t &chipIdOut) {
    chipIdOut = 0;
    uint8_t regData[4] {};
    int rc = readRegister(0x0000, regData, sizeof(regData));
    if (rc != 0)
        return rc;
    if (!gxfp5130::parseChipId(regData, sizeof(regData), chipIdOut))
        return -EBADMSG;
    return 0;
}

int NTIDGxfpTransport::readOtp(std::vector<uint8_t> &otpOut) {
    const uint8_t reqPayload[2] {0x00, 0x00};
    std::vector<uint8_t> body;
    int rc = requestSelected(gxfp5130::kCmdReadOtp,
                             gxfp5130::kCmdReadOtp,
                             reqPayload,
                             sizeof(reqPayload),
                             body,
                             8,
                             500);
    if (rc != 0)
        return rc;
    gxfp5130::GoodixFrameView frame {};
    if (!gxfp5130::parseGoodixFrame(body.data(), body.size(), frame) || !frame.checksumOk ||
        frame.cmd != gxfp5130::kCmdReadOtp || !frame.payload)
        return -EBADMSG;
    otpOut.assign(frame.payload, frame.payload + frame.payloadLength);
    return 0;
}
