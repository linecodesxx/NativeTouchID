//
// NativeTouchIDGxfpShared.h
// NativeTouchID
//
// Copyright © 2026 lzhoang2801. All rights reserved.
//

#ifndef NATIVE_TOUCHID_GXFP_SHARED_H
#define NATIVE_TOUCHID_GXFP_SHARED_H

#include <stdint.h>

#define NTID_GXFP_SERVICE_NAME "GXFP5130Service"
#define NTID_GXFP_USER_CLIENT_TYPE 0x47584650U
#define NTID_GXFP_ABI_VERSION 1U

#define NTID_GXFP_MAILBOX_SIZE 0x1000U
#define NTID_GXFP_RX_OFFSET 0x200U
#define NTID_GXFP_READ_CHUNK_MAX 0xE00U
#define NTID_GXFP_TX_BUFFER_SIZE 0x200U
#define NTID_GXFP_MP_LEN_MAX 0x6C00U
#define NTID_GXFP_VERSION_RAW_MAX 512U
#define NTID_GXFP_VERSION_ASCII_MAX 32U
#define NTID_GXFP_MCU_STATE_PAYLOAD_MAX 256U
#define NTID_GXFP_MCU_STATE_LEN 20U
#define NTID_GXFP_RAW_CHUNK_MAX NTID_GXFP_READ_CHUNK_MAX

enum NTIDGxfpMethod : uint32_t {
    kNTIDGxfpMethodGetInfo = 0,
    kNTIDGxfpMethodGetVersion = 1,
    kNTIDGxfpMethodQueryMcuState = 2,
    kNTIDGxfpMethodReadRaw = 3,
    kNTIDGxfpMethodWriteRaw = 4,
    kNTIDGxfpMethodCount
};

enum NTIDGxfpInfoFlags : uint32_t {
    kNTIDGxfpInfoCrsParsed = 1U << 0,
    kNTIDGxfpInfoMmioMapped = 1U << 1,
    kNTIDGxfpInfoAcpiGpioMethods = 1U << 2,
    kNTIDGxfpInfoWriteDoneHostOwned = 1U << 3,
    kNTIDGxfpInfoReadDoneHostOwned = 1U << 4,
    kNTIDGxfpInfoGpioReady = 1U << 5,
    kNTIDGxfpInfoPinMapGpcl = 1U << 6,
    kNTIDGxfpInfoWriteDoneOutputLatch = 1U << 7,
    kNTIDGxfpInfoReadDoneOutputLatch = 1U << 8
};

enum NTIDGxfpAcpiPathMode : uint32_t {
    kNTIDGxfpAcpiPathNone = 0,
    kNTIDGxfpAcpiPathRelative = 1,
    kNTIDGxfpAcpiPathAbsolute = 2
};

enum NTIDGxfpPinMethodFlags : uint32_t {
    kNTIDGxfpPinGhpOk = 1U << 0,
    kNTIDGxfpPinGgivOk = 1U << 1,
    kNTIDGxfpPinGgovOk = 1U << 2,
    kNTIDGxfpPinGpc0Ok = 1U << 3,
    kNTIDGxfpPinGpc1Ok = 1U << 4
};

struct NTIDGxfpPinDiag {
    uint32_t rawPin;
    uint32_t encodedPin;
    uint32_t hostOwned;
    uint32_t inputLevel;
    uint32_t outputLatch;
    uint32_t padCfg0;
    uint32_t padCfg1;
    uint32_t methodMask;
};

struct NTIDGxfpInfoOut {
    uint32_t abiVersion;
    uint32_t flags;
    uint32_t mailboxPhysical;
    uint32_t mailboxSize;
    uint32_t acpiPathMode;
    uint32_t reserved[3];
    NTIDGxfpPinDiag writeDone;
    NTIDGxfpPinDiag readDone;
    NTIDGxfpPinDiag irq;
    char providerName[16];
    char providerHid[16];
};

struct NTIDGxfpVersionOut {
    uint32_t rawLength;
    uint32_t asciiLength;
    uint32_t asciiValid;
    uint32_t reserved;
    uint8_t raw[NTID_GXFP_VERSION_RAW_MAX];
    char ascii[NTID_GXFP_VERSION_ASCII_MAX];
};

enum NTIDGxfpMcuStateFlags : uint32_t {
    kNTIDGxfpMcuPovValid = 1U << 0,
    kNTIDGxfpMcuTlsConnected = 1U << 1,
    kNTIDGxfpMcuTlsUsed = 1U << 2,
    kNTIDGxfpMcuLocked = 1U << 3
};

struct NTIDGxfpMcuStateOut {
    uint32_t version;
    uint32_t rawStateFlags;
    uint32_t flags;
    uint32_t payloadLength;
    uint32_t rawLength;
    uint8_t stateReserved[18];
    uint8_t raw[NTID_GXFP_MCU_STATE_PAYLOAD_MAX];
};

struct NTIDGxfpRawReadIn {
    uint32_t offset;
    uint32_t length;
};

struct NTIDGxfpRawReadOut {
    uint32_t length;
    uint32_t reserved;
    uint8_t data[NTID_GXFP_RAW_CHUNK_MAX];
};

struct NTIDGxfpRawWriteIn {
    uint32_t offset;
    uint32_t length;
    uint8_t data[NTID_GXFP_TX_BUFFER_SIZE];
};

#endif
