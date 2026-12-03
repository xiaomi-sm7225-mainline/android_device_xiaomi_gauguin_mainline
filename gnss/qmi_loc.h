/*
 * The few QMI LOC v02 definitions this HAL uses to talk to the modem's
 * location service directly (XTRA injection, UTC time), through the client
 * API of the official libloc_api_v02 blob. Extracted from Qualcomm's
 * open-source loc_api_v02 headers (location_service_v02.h,
 * loc_api_v02_client.h).
 *
 * Copyright (c) 2011-2021, The Linux Foundation. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *     * Redistributions of source code must retain the above copyright
 *       notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 *       copyright notice, this list of conditions and the following
 *       disclaimer in the documentation and/or other materials provided
 *       with the distribution.
 *     * Neither the name of The Linux Foundation nor the names of its
 *       contributors may be used to endorse or promote products derived
 *       from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED "AS IS" AND ANY EXPRESS OR IMPLIED
 * WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR
 * BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
 * WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE
 * OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN
 * IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
#pragma once

#include <stdint.h>

extern "C" {

/* loc_api_v02_client.h */
typedef void* locClientHandleType;
typedef uint64_t locClientEventMaskType;

typedef enum {
    eLOC_CLIENT_SUCCESS = 0,
} locClientStatusEnumType;

typedef enum {
    eLOC_CLIENT_ERROR_SERVICE_UNAVAILABLE = 1,
} locClientErrorEnumType;

/*
 * The request, response and event payload unions are unions of pointers to
 * the message structs, passed by value; a single pointer is the same thing
 * in the AAPCS64.
 */
typedef const void* locClientReqUnionType;
typedef const void* locClientRespIndUnionType;
typedef const void* locClientEventIndUnionType;

typedef void (*locClientEventIndCbType)(locClientHandleType handle, uint32_t eventIndId,
                                        const locClientEventIndUnionType eventIndPayload,
                                        void* pClientCookie);
typedef void (*locClientRespIndCbType)(locClientHandleType handle, uint32_t respIndId,
                                       const locClientRespIndUnionType respIndPayload,
                                       uint32_t respIndPayloadSize, void* pClientCookie);
typedef void (*locClientErrorCbType)(locClientHandleType handle, locClientErrorEnumType errorId,
                                     void* pClientCookie);

typedef struct {
    uint32_t size;
    locClientEventIndCbType eventIndCb;
    locClientRespIndCbType respIndCb;
    locClientErrorCbType errorCb;
} locClientCallbacksType;

locClientStatusEnumType locClientOpen(locClientEventMaskType eventRegMask,
                                      const locClientCallbacksType* pLocClientCallbacks,
                                      locClientHandleType* pLocClientHandle,
                                      const void* pLocClientCookie);
locClientStatusEnumType locClientClose(locClientHandleType* handle);
locClientStatusEnumType locClientSendReq(locClientHandleType handle, uint32_t reqId,
                                         locClientReqUnionType reqPayload);

/* location_service_v02.h */
#define QMI_LOC_EVENT_MASK_INJECT_PREDICTED_ORBITS_REQ_V02 0x00000020ull
#define QMI_LOC_EVENT_INJECT_PREDICTED_ORBITS_REQ_IND_V02 0x0029
#define QMI_LOC_INJECT_UTC_TIME_REQ_V02 0x0038
#define QMI_LOC_INJECT_UTC_TIME_IND_V02 0x0038
#define QMI_LOC_INJECT_XTRA_DATA_REQ_V02 0x00A7
#define QMI_LOC_INJECT_XTRA_DATA_IND_V02 0x00A7

#define QMI_LOC_MAX_XTRA_PART_LEN_V02 1024

typedef enum {
    eQMI_LOC_SUCCESS_V02 = 0,
    QMILOCSTATUSENUMT_MAX_ENUM_VAL_V02 = 2147483647,
} qmiLocStatusEnumT_v02;

typedef enum {
    eQMI_LOC_XTRA_DATA_V02 = 0,
    QMILOCXTRADATAFORMATENUMT_MAX_ENUM_VAL_V02 = 2147483647,
} qmiLocXtraDataFormatEnumT_v02;

typedef enum {
    QMILOCINJECTEDORBITSPECIALFILETYPEENUMT_MAX_ENUM_VAL_V02 = 2147483647,
} qmiLocInjectedOrbitSpecialFileTypeEnumT_v02;

typedef struct {
    qmiLocInjectedOrbitSpecialFileTypeEnumT_v02 fileType;
    uint32_t downloadInterval;
} qmiLocPredictedOrbitsSpecialFileTypeStructT_v02;

typedef struct {
    uint32_t totalSize;
    uint16_t totalParts;
    uint16_t partNum;
    uint32_t partData_len;
    uint8_t partData[QMI_LOC_MAX_XTRA_PART_LEN_V02];
    uint8_t formatType_valid;
    qmiLocXtraDataFormatEnumT_v02 formatType;
    uint8_t fileInfo_valid;
    qmiLocPredictedOrbitsSpecialFileTypeStructT_v02 fileInfo;
} qmiLocInjectXtraDataReqMsgT_v02;

typedef struct {
    qmiLocStatusEnumT_v02 status;
    uint8_t partNum_valid;
    uint16_t partNum;
    /* optional fields after this are not used */
} qmiLocInjectXtraDataIndMsgT_v02;

typedef enum {
    QMILOCCOARSETIMEENUMT_MAX_ENUM_VAL_V02 = 2147483647,
} qmiLocCoarseTimeEnumT_v02;

typedef struct {
    uint64_t timeUtc;
    uint32_t timeUnc;
    uint8_t timeSrc_valid;
    qmiLocCoarseTimeEnumT_v02 timeSrc;
} qmiLocInjectUtcTimeReqMsgT_v02;

typedef struct {
    qmiLocStatusEnumT_v02 status;
} qmiLocInjectUtcTimeIndMsgT_v02;

}  // extern "C"
