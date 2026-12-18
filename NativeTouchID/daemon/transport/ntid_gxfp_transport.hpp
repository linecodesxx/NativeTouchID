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
// - sendMp()/flushRxq() map to the UserClient bridge methods;
// - receiveFrame() performs one synchronous mailbox read into the kext RX
//   buffer and copies the full MP frame out in <= NTID_GXFP_READ_CHUNK_MAX
//   chunks;
// - requestSelected() mirrors the synchronous Linux/kext xfer: send one
//   Goodix CMD frame wrapped in MP type CMD, wait 1 ms, read once, and retry
//   the whole exchange after a short delay when the response is missing or
//   does not match the expected command/selector.
// All methods return 0 on success or a negative errno value.
class NTIDGxfpTransport {
public:
    using Selector = std::function<bool(const gxfp5130::GoodixFrameView &)>;

    explicit NTIDGxfpTransport(NTIDGxfpClient &client) : client_(client) {}

    int sendMp(uint8_t type, const uint8_t *payload, size_t payloadLength);

    // Single synchronous mailbox read. Returns 0 with the full MP frame, or
    // -EBADMSG/-EMSGSIZE when the mailbox did not hold a valid frame.
    int receiveFrame(std::vector<uint8_t> &frameOut);

    int flushRxq();

    int requestSelected(uint8_t reqCmd,
                        uint8_t expectCmd,
                        const uint8_t *payload,
                        size_t payloadLength,
                        std::vector<uint8_t> &responseBodyOut,
                        uint32_t tries = 8U,
                        uint32_t retryDelayUs = 15000U,
                        const Selector &selector = {});

    // Read-only Goodix commands permitted during stage 3.
    int readFirmwareVersion(std::vector<uint8_t> &rawOut);
    int queryMcuState(std::vector<uint8_t> &statePayloadOut);
    int readRegister(uint16_t reg, uint8_t *out, uint16_t length);
    int readChipId(uint16_t &chipIdOut);
    int readOtp(std::vector<uint8_t> &otpOut);

private:
    NTIDGxfpClient &client_;
};

#endif
