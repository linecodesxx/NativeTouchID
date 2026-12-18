//
// ntid_gxfp_transport.hpp
// NativeTouchID
//
// Copyright © 2026 lzhoang2801. All rights reserved.
//

#ifndef NTID_GXFP_TRANSPORT_HPP
#define NTID_GXFP_TRANSPORT_HPP

#include <stddef.h>
#include <stdint.h>
#include <functional>
#include <vector>

#include "../sensors/gxfp5130/gxfp5130_proto.hpp"

class NTIDGxfpClient;

// Daemon-side GXFP5130 transport:
// - sendMp()/receiveFrame()/flushRxq() map to the UserClient bridge methods;
// - requestSelected() wraps a Goodix CMD frame in MP type CMD and waits for a
//   response with the expected command byte, skipping other frames.
// All methods return 0 on success or a negative errno-style value.
class NTIDGxfpTransport {
public:
    using Selector = std::function<bool(const gxfp5130::GoodixFrameView &)>;

    explicit NTIDGxfpTransport(NTIDGxfpClient &client) : client_(client) {}

    int sendMp(uint8_t type, const uint8_t *payload, size_t payloadLength);
    int receiveFrame(std::vector<uint8_t> &frameOut, uint32_t timeoutMs);
    int flushRxq();

    int requestSelected(uint8_t reqCmd,
                        uint8_t expectCmd,
                        const uint8_t *payload,
                        size_t payloadLength,
                        std::vector<uint8_t> &responseBodyOut,
                        uint32_t tries,
                        uint32_t timeoutMs,
                        const Selector &selector = {});

    // Read-only Goodix commands permitted during stage 3.
    int readFirmwareVersion(std::vector<uint8_t> &rawOut);
    int queryMcuState(std::vector<uint8_t> &statePayloadOut);
    int readRegister(uint16_t reg, uint8_t *out, uint16_t length);
    int readChipId(uint16_t &chipIdOut);
    int readOtp(std::vector<uint8_t> &otpOut);

private:
    int waitSelected(uint8_t expectCmd,
                     uint32_t timeoutMs,
                     const Selector &selector,
                     std::vector<uint8_t> &responseBodyOut);

    NTIDGxfpClient &client_;
};

#endif
