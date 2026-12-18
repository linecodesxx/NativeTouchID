//
// ntid_sensor_gxfp5130.cpp
// NativeTouchID
//
// Copyright © 2026 lzhoang2801. All rights reserved.
//

#include "ntid_sensor_gxfp5130.hpp"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../transport/ntid_gxfp_transport.hpp"

static bool failWith(std::string *errorOut, const std::string &message) {
    if (errorOut)
        *errorOut = message;
    return false;
}

static std::string bytesToHex(const uint8_t *data, size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2U);
    for (size_t i = 0; i < len; i++) {
        out.push_back(kHex[(data[i] >> 4) & 0x0FU]);
        out.push_back(kHex[data[i] & 0x0FU]);
    }
    return out;
}

static std::string formatIoReturn(IOReturn err) {
    char buf[32];
    snprintf(buf, sizeof(buf), "0x%x", err);
    return buf;
}

static std::string bridgeActionError(int rc, const char *action) {
    if (rc == -EPERM)
        return std::string("GXFP5130 ") + action + " requires administrator privileges";
    if (rc == -ENODEV)
        return std::string("GXFP5130 ") + action + " bridge not ready (MMIO/GPIO unavailable)";
    if (rc == -ENOTSUP)
        return std::string("GXFP5130 ") + action + " bridge not supported by loaded NativeTouchID.kext";
    return std::string("GXFP5130 ") + action + " failed: " + strerror(-rc);
}

static uint32_t mcuStateFlagsFromRaw(uint8_t rawStateFlags) {
    uint32_t flags = 0;
    if (rawStateFlags & 0x01U)
        flags |= kNTIDGxfpMcuPovValid;
    if (rawStateFlags & 0x02U)
        flags |= kNTIDGxfpMcuTlsConnected;
    if (rawStateFlags & 0x04U)
        flags |= kNTIDGxfpMcuTlsUsed;
    if (rawStateFlags & 0x08U)
        flags |= kNTIDGxfpMcuLocked;
    return flags;
}

static std::string openErrorText(IOReturn err) {
    if (err == kIOReturnNotFound)
        return "GXFP5130 kernel service not found (NativeTouchID.kext not loaded or service did not match)";
    return "failed to open GXFP5130 service (" + formatIoReturn(err) + ")";
}

static std::string pinDiagText(const NTIDGxfpPinDiag &diag) {
    char buf[512];
    snprintf(buf,
             sizeof(buf),
             "raw=%u enc=0x%08x owned=%u in=%u out=%u pad0=0x%08x pad1=0x%08x mask=0x%x "
             "ret=[0x%x,0x%x,0x%x,0x%x,0x%x] val=[0x%x,0x%x,0x%x,0x%x,0x%x]",
             diag.rawPin,
             diag.encodedPin,
             diag.hostOwned,
             diag.inputLevel,
             diag.outputLatch,
             diag.padCfg0,
             diag.padCfg1,
             diag.methodMask,
             static_cast<uint32_t>(diag.methodRet[0]),
             static_cast<uint32_t>(diag.methodRet[1]),
             static_cast<uint32_t>(diag.methodRet[2]),
             static_cast<uint32_t>(diag.methodRet[3]),
             static_cast<uint32_t>(diag.methodRet[4]),
             diag.methodValue[0],
             diag.methodValue[1],
             diag.methodValue[2],
             diag.methodValue[3],
             diag.methodValue[4]);
    return buf;
}

static std::string mcuFlagsText(uint32_t flags) {
    std::string out;
    if (flags & kNTIDGxfpMcuPovValid)
        out += "pov_valid";
    if (flags & kNTIDGxfpMcuTlsConnected)
        out += out.empty() ? "tls_connected" : "|tls_connected";
    if (flags & kNTIDGxfpMcuTlsUsed)
        out += out.empty() ? "tls_used" : "|tls_used";
    if (flags & kNTIDGxfpMcuLocked)
        out += out.empty() ? "locked" : "|locked";
    if (out.empty())
        out = "none";
    return out;
}

static bool openClient(NTIDGxfpClient &client, std::string *errorOut) {
    IOReturn err = kIOReturnSuccess;
    if (!client.open(&err))
        return failWith(errorOut, openErrorText(err));
    return true;
}

static bool parseU32(const std::string &text, uint32_t &out, std::string *errorOut) {
    if (text.empty())
        return failWith(errorOut, "empty numeric argument");
    errno = 0;
    char *end = nullptr;
    unsigned long value = strtoul(text.c_str(), &end, 0);
    if (errno != 0 || !end || *end != '\0' || value > 0xFFFFFFFFUL)
        return failWith(errorOut, "invalid numeric argument '" + text + "'");
    out = static_cast<uint32_t>(value);
    return true;
}

const NTIDSensorDescriptor &NTIDGxfp5130Sensor::staticDescriptor() {
    static const NTIDSensorDescriptor kDesc {"gxfp5130",
                                             "Goodix GXFP5130 ACPI/eSPI Fingerprint Sensor",
                                             "Goodix",
                                             {},
                                             kNTIDSensorCapMatchOnHost | kNTIDSensorCapEncryptedTransport,
                                             16U,
                                             "GXFP5130-000000000001",
                                             NTID_GXFP_SERVICE_NAME};
    return kDesc;
}

NTIDGxfp5130Sensor::~NTIDGxfp5130Sensor() { close(); }

bool NTIDGxfp5130Sensor::probe(std::string *detailOut) const {
    NTIDGxfpClient client;
    IOReturn err = kIOReturnSuccess;
    if (!client.open(&err))
        return false;

    NTIDGxfpInfoOut info {};
    if (client.getInfo(info) != kIOReturnSuccess)
        return false;
    const uint32_t required = kNTIDGxfpInfoCrsParsed | kNTIDGxfpInfoMmioMapped;
    if ((info.flags & required) != required)
        return false;

    if (detailOut) {
        char buf[192];
        snprintf(buf,
                 sizeof(buf),
                 "ACPI %s mailbox=0x%08x/0x%x gpio=%s",
                 info.providerName[0] ? info.providerName : "SPBA",
                 info.mailboxPhysical,
                 info.mailboxSize,
                 (info.flags & kNTIDGxfpInfoGpioReady) ? "ready" : "not-ready");
        *detailOut = buf;
    }
    return true;
}

bool NTIDGxfp5130Sensor::open(const NTIDSensorInitOptions &options,
                              const NTIDSensorCallbacks &callbacks,
                              std::string *errorOut) {
    if (open_.load())
        return true;

    auto client = std::make_unique<NTIDGxfpClient>();
    if (!openClient(*client, errorOut))
        return false;

    NTIDGxfpInfoOut info {};
    IOReturn ret = client->getInfo(info);
    if (ret != kIOReturnSuccess)
        return failWith(errorOut, "GXFP5130 getInfo failed (" + formatIoReturn(ret) + ")");

    options_ = options;
    callbacks_ = callbacks;
    info_ = info;
    haveInfo_ = true;
    client_ = std::move(client);
    open_.store(true);
    return true;
}

void NTIDGxfp5130Sensor::close() {
    if (!open_.exchange(false))
        return;
    if (client_) {
        client_->close();
        client_.reset();
    }
    haveInfo_ = false;
    memset(&info_, 0, sizeof(info_));
}

std::string NTIDGxfp5130Sensor::serialNumber() const {
    return staticDescriptor().serialFallback;
}

std::string NTIDGxfp5130Sensor::statusSummary() const {
    if (!open_.load())
        return "gxfp5130:closed";
    if (!haveInfo_)
        return "gxfp5130:open";

    char buf[256];
    snprintf(buf,
             sizeof(buf),
             "gxfp5130:open provider=%s hid=%s mailbox=0x%08x/0x%x flags=0x%x gpio=%s",
             info_.providerName[0] ? info_.providerName : "?",
             info_.providerHid[0] ? info_.providerHid : "?",
             info_.mailboxPhysical,
             info_.mailboxSize,
             info_.flags,
             (info_.flags & kNTIDGxfpInfoGpioReady) ? "ready" : "not-ready");
    return buf;
}

bool NTIDGxfp5130Sensor::probeHardwareSummary(std::string &summaryOut, std::string *errorOut) const {
    NTIDGxfpClient client;
    if (!openClient(client, errorOut))
        return false;

    NTIDGxfpInfoOut info {};
    IOReturn ret = client.getInfo(info);
    if (ret != kIOReturnSuccess)
        return failWith(errorOut, "GXFP5130 getInfo failed (" + formatIoReturn(ret) + ")");

    char head[384];
    snprintf(head,
             sizeof(head),
             "abi=%u flags=0x%08x provider=%s hid=%s mailbox=0x%08x/0x%x acpi_path=%u gpio_ready=%u bridge_ready=%u",
             info.abiVersion,
             info.flags,
             info.providerName[0] ? info.providerName : "?",
             info.providerHid[0] ? info.providerHid : "?",
             info.mailboxPhysical,
             info.mailboxSize,
             info.acpiPathMode,
             (info.flags & kNTIDGxfpInfoGpioReady) ? 1U : 0U,
             (info.flags & kNTIDGxfpInfoBridgeReady) ? 1U : 0U);
    std::string out = head;
    out += " write_done{";
    out += pinDiagText(info.writeDone);
    out += "} read_done{";
    out += pinDiagText(info.readDone);
    out += "} irq{";
    out += pinDiagText(info.irq);
    out += "}";
    {
        const NTIDGxfpAcpiProbe &p = info.acpiProbe;
        char probeBuf[512];
        snprintf(probeBuf,
                 sizeof(probeBuf),
                 " acpi_probe{scope=%u name=%s ghp=0x%x(%u) ggrp=0x%x(%u) ginf=0x%x(0x%x) "
                 "gadr=0x%x(0x%x) gpcl=0x%x(type=%u count=%u) sta=0x%x(%u)}",
                 p.scopeResolved,
                 p.scopeName[0] ? p.scopeName : "?",
                 static_cast<uint32_t>(p.evalGhp),
                 p.evalGhpValue,
                 static_cast<uint32_t>(p.evalGgrp),
                 p.evalGgrpValue,
                 static_cast<uint32_t>(p.evalGinf),
                 p.evalGinfValue,
                 static_cast<uint32_t>(p.evalGadr),
                 p.evalGadrValue,
                 static_cast<uint32_t>(p.evalGpcl),
                 p.evalGpclType,
                 p.evalGpclCount,
                 static_cast<uint32_t>(p.evalSta),
                 p.evalStaValue);
        out += probeBuf;
    }

    const bool gpioReady = (info.flags & kNTIDGxfpInfoGpioReady) != 0;
    if (!gpioReady) {
        out += " version=unavailable(gpio_not_ready) mcu_state=unavailable(gpio_not_ready)";
        summaryOut = out;
        return true;
    }

    NTIDGxfpVersionOut version {};
    ret = client.getVersion(version);
    if (ret == kIOReturnSuccess) {
        char verBuf[96];
        snprintf(verBuf,
                 sizeof(verBuf),
                 " version=\"%s\" version_raw_len=%u",
                 version.asciiValid ? version.ascii : "",
                 version.rawLength);
        out += verBuf;
    } else {
        out += " version_status=" + formatIoReturn(ret);
    }

    NTIDGxfpMcuStateOut mcu {};
    ret = client.queryMcuState(mcu);
    if (ret == kIOReturnSuccess) {
        char mcuBuf[256];
        snprintf(mcuBuf,
                 sizeof(mcuBuf),
                 " mcu_version=%u mcu_state_raw=0x%02x mcu_flags=0x%x(%s) mcu_payload_len=%u mcu_reserved=%s",
                 mcu.version,
                 mcu.rawStateFlags,
                 mcu.flags,
                 mcuFlagsText(mcu.flags).c_str(),
                 mcu.payloadLength,
                 bytesToHex(mcu.stateReserved, sizeof(mcu.stateReserved)).c_str());
        out += mcuBuf;
    } else {
        out += " mcu_state_status=" + formatIoReturn(ret);
    }

    summaryOut = out;
    return true;
}

bool NTIDGxfp5130Sensor::runStandaloneTool(const std::string &tool,
                                           const std::string &arg,
                                           std::string &outputOut,
                                           std::string *errorOut) const {
    if (tool == "info")
        return probeHardwareSummary(outputOut, errorOut);

    if (tool == "version") {
        NTIDGxfpClient client;
        if (!openClient(client, errorOut))
            return false;
        NTIDGxfpVersionOut version {};
        IOReturn ret = client.getVersion(version);
        if (ret != kIOReturnSuccess)
            return failWith(errorOut, "GXFP5130 getVersion failed (" + formatIoReturn(ret) + ")");
        uint32_t rawLen = version.rawLength;
        if (rawLen > sizeof(version.raw))
            rawLen = sizeof(version.raw);
        char head[128];
        snprintf(head,
                 sizeof(head),
                 "firmware=%s ascii_valid=%u raw_len=%u raw=",
                 version.asciiValid ? version.ascii : "",
                 version.asciiValid,
                 version.rawLength);
        outputOut = head + bytesToHex(version.raw, rawLen);
        return true;
    }

    if (tool == "mcu-state") {
        NTIDGxfpClient client;
        if (!openClient(client, errorOut))
            return false;
        NTIDGxfpMcuStateOut mcu {};
        IOReturn ret = client.queryMcuState(mcu);
        if (ret != kIOReturnSuccess)
            return failWith(errorOut, "GXFP5130 queryMcuState failed (" + formatIoReturn(ret) + ")");
        uint32_t rawLen = mcu.rawLength;
        if (rawLen > sizeof(mcu.raw))
            rawLen = sizeof(mcu.raw);
        char head[320];
        snprintf(head,
                 sizeof(head),
                 "version=%u state_raw=0x%02x flags=0x%x(%s) payload_len=%u reserved=%s raw=",
                 mcu.version,
                 mcu.rawStateFlags,
                 mcu.flags,
                 mcuFlagsText(mcu.flags).c_str(),
                 mcu.payloadLength,
                 bytesToHex(mcu.stateReserved, sizeof(mcu.stateReserved)).c_str());
        outputOut = head + bytesToHex(mcu.raw, rawLen);
        return true;
    }

    if (tool == "read-raw") {
        uint32_t offset = 0;
        uint32_t length = 8;
        if (!arg.empty()) {
            size_t sep = arg.find_first_of(":,");
            if (sep == std::string::npos) {
                if (!parseU32(arg, offset, errorOut))
                    return false;
            } else {
                if (!parseU32(arg.substr(0, sep), offset, errorOut) ||
                    !parseU32(arg.substr(sep + 1), length, errorOut))
                    return false;
            }
        }
        NTIDGxfpClient client;
        if (!openClient(client, errorOut))
            return false;
        NTIDGxfpRawReadOut data {};
        IOReturn ret = client.readRaw(offset, length, data);
        if (ret == kIOReturnNotPrivileged)
            return failWith(errorOut, "GXFP5130 read-raw requires administrator privileges");
        if (ret != kIOReturnSuccess)
            return failWith(errorOut, "GXFP5130 readRaw failed (" + formatIoReturn(ret) + ")");
        uint32_t dataLen = data.length;
        if (dataLen > sizeof(data.data))
            dataLen = sizeof(data.data);
        char head[96];
        snprintf(head, sizeof(head), "offset=0x%x length=0x%x data=", offset, dataLen);
        outputOut = head + bytesToHex(data.data, dataLen);
        return true;
    }

    if (tool == "mp-version") {
        NTIDGxfpClient client;
        if (!openClient(client, errorOut))
            return false;
        NTIDGxfpTransport transport(client);
        std::vector<uint8_t> raw;
        int rc = transport.readFirmwareVersion(raw);
        if (rc != 0)
            return failWith(errorOut, bridgeActionError(rc, "mp-version"));
        if (raw.size() > NTID_GXFP_VERSION_RAW_MAX)
            return failWith(errorOut, "GXFP5130 mp-version response too large");
        char ascii[NTID_GXFP_VERSION_ASCII_MAX] {};
        size_t asciiLen = 0;
        while (asciiLen + 1U < sizeof(ascii) && asciiLen < raw.size()) {
            uint8_t ch = raw[asciiLen];
            if (ch == 0 || ch < 0x20U || ch > 0x7EU)
                break;
            ascii[asciiLen] = static_cast<char>(ch);
            asciiLen++;
        }
        char head[160];
        snprintf(head,
                 sizeof(head),
                 "via=bridge firmware=\"%s\" ascii_valid=%u raw_len=%zu raw=",
                 asciiLen ? ascii : "",
                 asciiLen ? 1U : 0U,
                 raw.size());
        outputOut = head + bytesToHex(raw.data(), raw.size());
        return true;
    }

    if (tool == "mp-mcu-state") {
        NTIDGxfpClient client;
        if (!openClient(client, errorOut))
            return false;
        NTIDGxfpTransport transport(client);
        std::vector<uint8_t> state;
        int rc = transport.queryMcuState(state);
        if (rc != 0)
            return failWith(errorOut, bridgeActionError(rc, "mp-mcu-state"));
        uint8_t rawStateFlags = state.size() > 1U ? state[1] : 0U;
        uint32_t flags = mcuStateFlagsFromRaw(rawStateFlags);
        std::string reservedHex =
            state.size() > 2U ? bytesToHex(state.data() + 2, state.size() < NTID_GXFP_MCU_STATE_LEN ? state.size() - 2U
                                                                                                   : NTID_GXFP_MCU_STATE_LEN - 2U)
                              : std::string();
        char head[320];
        snprintf(head,
                 sizeof(head),
                 "via=bridge version=%u state_raw=0x%02x flags=0x%x(%s) payload_len=%zu reserved=%s raw=",
                 state.empty() ? 0U : state[0],
                 rawStateFlags,
                 flags,
                 mcuFlagsText(flags).c_str(),
                 state.size(),
                 reservedHex.c_str());
        outputOut = head + bytesToHex(state.data(), state.size());
        return true;
    }

    if (tool == "reg-read") {
        uint32_t reg = 0;
        uint32_t len = 4;
        if (!arg.empty()) {
            size_t sep = arg.find_first_of(":,");
            if (sep == std::string::npos) {
                if (!parseU32(arg, reg, errorOut))
                    return false;
            } else {
                if (!parseU32(arg.substr(0, sep), reg, errorOut) ||
                    !parseU32(arg.substr(sep + 1), len, errorOut))
                    return false;
            }
        }
        if (reg > 0xFFFFU)
            return failWith(errorOut, "GXFP5130 reg-read register must fit in 16 bits");
        if (len == 0 || len > 64U)
            return failWith(errorOut, "GXFP5130 reg-read length must be 1..64 bytes");
        NTIDGxfpClient client;
        if (!openClient(client, errorOut))
            return false;
        NTIDGxfpTransport transport(client);
        std::vector<uint8_t> data(len);
        int rc = transport.readRegister(static_cast<uint16_t>(reg), data.data(), static_cast<uint16_t>(len));
        if (rc != 0)
            return failWith(errorOut, bridgeActionError(rc, "reg-read"));
        char head[96];
        snprintf(head, sizeof(head), "via=bridge reg=0x%04x len=%u data=", reg, len);
        outputOut = head + bytesToHex(data.data(), data.size());
        return true;
    }

    if (tool == "chip-id") {
        NTIDGxfpClient client;
        if (!openClient(client, errorOut))
            return false;
        NTIDGxfpTransport transport(client);
        uint16_t chipId = 0;
        int rc = transport.readChipId(chipId);
        if (rc != 0)
            return failWith(errorOut, bridgeActionError(rc, "chip-id"));
        char buf[160];
        snprintf(buf,
                 sizeof(buf),
                 "via=bridge chip_id=0x%04x expected_gxfp5130=0x%04x match=%u expected_milanl=0x%04x milanl_match=%u",
                 chipId,
                 gxfp5130::kExpectedChipIdGxfp5130,
                 chipId == gxfp5130::kExpectedChipIdGxfp5130 ? 1U : 0U,
                 gxfp5130::kExpectedChipIdMilanL,
                 chipId == gxfp5130::kExpectedChipIdMilanL ? 1U : 0U);
        outputOut = buf;
        return true;
    }

    if (tool == "read-otp") {
        NTIDGxfpClient client;
        if (!openClient(client, errorOut))
            return false;
        NTIDGxfpTransport transport(client);
        std::vector<uint8_t> otp;
        int rc = transport.readOtp(otp);
        if (rc != 0)
            return failWith(errorOut, bridgeActionError(rc, "read-otp"));
        char head[96];
        snprintf(head, sizeof(head), "via=bridge otp_len=%zu raw=", otp.size());
        outputOut = head + bytesToHex(otp.data(), otp.size());
        return true;
    }

    return INTIDSensorDriver::runStandaloneTool(tool, arg, outputOut, errorOut);
}

bool NTIDGxfp5130Sensor::startEnroll(uint64_t opId,
                                     uint32_t uid,
                                     const uint8_t identityUUID[16],
                                     std::string *errorOut) {
    (void)opId;
    (void)uid;
    (void)identityUUID;
    (void)options_;
    return failWith(errorOut, "GXFP5130 enroll/capture is not implemented yet (stage 5)");
}

bool NTIDGxfp5130Sensor::continueEnroll(uint64_t opId, std::string *errorOut) {
    (void)opId;
    return failWith(errorOut, "GXFP5130 enroll/capture is not implemented yet (stage 5)");
}

bool NTIDGxfp5130Sensor::startMatch(uint64_t opId,
                                    const std::vector<NTIDIdentityBlob> &gallery,
                                    bool extendEnroll,
                                    bool allowAdaptiveUpdate,
                                    std::string *errorOut) {
    (void)opId;
    (void)gallery;
    (void)extendEnroll;
    (void)allowAdaptiveUpdate;
    return failWith(errorOut, "GXFP5130 match/capture is not implemented yet (stage 5)");
}

bool NTIDGxfp5130Sensor::startPresenceDetect(uint64_t opId, std::string *errorOut) {
    (void)opId;
    return failWith(errorOut, "GXFP5130 presence detection is not implemented yet (stage 5)");
}

void NTIDGxfp5130Sensor::cancelOperation(uint64_t opId) { (void)opId; }

void NTIDGxfp5130Sensor::prepareForSleep() {}

void NTIDGxfp5130Sensor::handleWake() {}

bool NTIDGxfp5130Sensor::handleControlCommand(const std::string &cmd,
                                              const std::string &arg,
                                              std::string &replyOut) {
    (void)arg;
    if (cmd == "info") {
        replyOut = statusSummary() + "\n";
        return true;
    }
    return false;
}
