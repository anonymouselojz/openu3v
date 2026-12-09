/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
/**
 * u3v_protocol.h - GenCP / U3V protocol layer
 *
 * Implements READMEM / WRITEMEM commands over USB bulk endpoints.
 * Provides register read/write access to ABRM, SBRM, SIRM and device registers.
 */
#ifndef U3V_PROTOCOL_H
#define U3V_PROTOCOL_H

#include "u3v_types.h"
#include "u3v_usb.h"

#ifdef __cplusplus
extern "C" {
#endif

#define U3V_DEFAULT_TIMEOUT_MS  1000
#define U3V_MAX_ACK_BUFFER      1024

/* --------------------------------------------------------------------------
 * GenCP (Generic Control Protocol) command IDs
 * ----------------------------------------------------------------------- */
#define GENCP_READMEM_CMD       0x0800
#define GENCP_READMEM_ACK       0x0801
#define GENCP_WRITEMEM_CMD      0x0802
#define GENCP_WRITEMEM_ACK      0x0803
#define GENCP_PENDING_ACK       0x0805
#define GENCP_EVENT_CMD         0x0C00

/* GenCP status codes */
#define GENCP_STATUS_SUCCESS            0x0000
#define GENCP_STATUS_NOT_IMPLEMENTED    0x8001
#define GENCP_STATUS_INVALID_PARAM      0x8002
#define GENCP_STATUS_INVALID_ADDRESS    0x8003
#define GENCP_STATUS_WRITE_PROTECT      0x8004
#define GENCP_STATUS_BAD_ALIGNMENT      0x8005
#define GENCP_STATUS_ACCESS_DENIED      0x8006
#define GENCP_STATUS_BUSY               0x8007
#define GENCP_STATUS_MSG_TIMEOUT        0x800B

#define GENCP_PREFIX_MAGIC      0x43563355  /* "U3VC" little-endian */
#define GENCP_CCD_SIZE          8
#define GENCP_SCD_READMEM_SIZE  8

#pragma pack(push, 1)

typedef struct {
    uint32_t prefix;
    uint16_t flag;
    uint16_t command_id;
    uint16_t length;
    uint16_t request_id;
} gencp_header_t;

typedef struct {
    uint64_t address;
    uint16_t reserved;
    uint16_t count;
} gencp_readmem_cmd_t;

typedef struct {
    uint64_t address;
    uint8_t  data[];
} gencp_writemem_cmd_t;

typedef struct {
    uint16_t reserved;
    uint16_t bytes_written;
} gencp_writemem_ack_t;

typedef struct {
    uint16_t reserved;
    uint16_t timeout_ms;
} gencp_pending_ack_t;

#pragma pack(pop)

/* --------------------------------------------------------------------------
 * ABRM (Application Bootstrap Register Map)
 * ----------------------------------------------------------------------- */
#define ABRM_GENCP_VERSION              0x0000
#define ABRM_MANUFACTURER_NAME          0x0004
#define ABRM_MODEL_NAME                 0x0044
#define ABRM_FAMILY_NAME                0x0084
#define ABRM_DEVICE_VERSION             0x00C4
#define ABRM_MANUFACTURER_INFO          0x0104
#define ABRM_SERIAL_NUMBER              0x0144
#define ABRM_USER_DEFINED_NAME          0x0184
#define ABRM_DEVICE_CAPABILITY          0x0208
#define ABRM_MAX_CMD_TRANSFER           0x0214
#define ABRM_MAX_ACK_TRANSFER           0x0218
#define ABRM_NUM_STREAM_CHANNELS        0x021C
#define ABRM_SBRM_ADDRESS               0x01D8
#define ABRM_SBRM_LENGTH                0x0228
#define ABRM_MANIFEST_TABLE_ADDR        0x01D0
#define ABRM_FIRST_URL                  0x0400
#define ABRM_SECOND_URL                 0x0600
#define ABRM_SIRM_ADDRESS               0x0020
#define ABRM_SIRM_LENGTH                0x0028
#define ABRM_EIRM_ADDRESS               0x002C
#define ABRM_EIRM_LENGTH                0x0034

/* --------------------------------------------------------------------------
 * SBRM (Serial Bootstrap Register Map)
 * ----------------------------------------------------------------------- */
#define SBRM_U3V_VERSION                0x0000
#define SBRM_U3VCP_CAPABILITY           0x0004
#define SBRM_U3VCP_CONFIGURATION        0x000C
#define SBRM_MAX_CMD_TRANSFER           0x0014
#define SBRM_MAX_ACK_TRANSFER           0x0018
#define SBRM_NUM_STREAM_CHANNELS        0x001C
#define SBRM_SIRM_ADDRESS               0x0020
#define SBRM_SIRM_LENGTH                0x0028
#define SBRM_EIRM_ADDRESS               0x002C
#define SBRM_EIRM_LENGTH                0x0034
#define SBRM_IIDC2_ADDRESS              0x0038
#define SBRM_CURRENT_SPEED              0x0040

/* --------------------------------------------------------------------------
 * SIRM (Streaming Interface Register Map)
 * ----------------------------------------------------------------------- */
#define SIRM_INFO                       0x0000
#define SIRM_CONTROL                    0x0004
#define SIRM_REQ_PAYLOAD_SIZE           0x0008
#define SIRM_REQ_LEADER_SIZE            0x0010
#define SIRM_REQ_TRAILER_SIZE           0x0014
#define SIRM_MAX_LEADER_SIZE            0x0018
#define SIRM_PAYLOAD_TRANSFER_SIZE      0x001C
#define SIRM_PAYLOAD_TRANSFER_COUNT     0x0020
#define SIRM_PAYLOAD_FINAL1_SIZE        0x0024
#define SIRM_PAYLOAD_FINAL2_SIZE        0x0028
#define SIRM_MAX_TRAILER_SIZE           0x002C

#define SIRM_CTRL_STREAM_ENABLE         (1 << 0)

/* --------------------------------------------------------------------------
 * USB3 Vision Stream Leader/Trailer wire structs
 * ----------------------------------------------------------------------- */
#define U3V_LEADER_MAGIC                0x4C563355  /* "U3VL" */
#define U3V_TRAILER_MAGIC               0x54563355  /* "U3VT" */

#pragma pack(push, 1)

typedef struct {
    uint32_t magic;
    uint16_t reserved;
    uint16_t leader_size;
    uint64_t block_id;
    uint16_t reserved2;
    uint16_t payload_type;
    uint64_t timestamp;
    uint32_t pixel_format;
    uint32_t width;
    uint32_t height;
    uint32_t offset_x;
    uint32_t offset_y;
    uint16_t padding_x;
    uint16_t padding_y;
} u3v_image_leader_t;

typedef struct {
    uint32_t magic;
    uint16_t reserved;
    uint16_t trailer_size;
    uint64_t block_id;
    uint16_t status;
    uint16_t reserved2;
    uint64_t valid_payload_size;
    uint32_t size_y;
} u3v_image_trailer_t;

#pragma pack(pop)

#define U3V_PAYLOAD_TYPE_IMAGE          0x0001
#define U3V_PAYLOAD_TYPE_IMAGE_EXT      0x4001
#define U3V_PAYLOAD_TYPE_CHUNK          0x4000

/* Protocol context (wraps USB handle + state) */
typedef struct {
    u3v_usb_handle_t *usb;
    uint16_t          request_id;       /* auto-incrementing */
    uint32_t          max_cmd_transfer;
    uint32_t          max_ack_transfer;
    uint64_t          sbrm_address;
    uint64_t          sirm_address;
    uint32_t          sirm_length;
    uint32_t          timeout_ms;
} u3v_protocol_t;

/* Initialize protocol context after USB is opened */
u3v_status_t u3v_protocol_init(u3v_protocol_t *proto, u3v_usb_handle_t *usb);

/* Read memory from device (GenCP READMEM) */
u3v_status_t u3v_read_mem(u3v_protocol_t *proto,
                           uint64_t address, void *data, uint32_t size);

/* Write memory to device (GenCP WRITEMEM) */
u3v_status_t u3v_write_mem(u3v_protocol_t *proto,
                            uint64_t address, const void *data, uint32_t size);

/* Convenience: read a 32-bit register */
u3v_status_t u3v_read_reg32(u3v_protocol_t *proto, uint64_t address, uint32_t *value);

/* Convenience: write a 32-bit register */
u3v_status_t u3v_write_reg32(u3v_protocol_t *proto, uint64_t address, uint32_t value);

/* Convenience: read a 64-bit register */
u3v_status_t u3v_read_reg64(u3v_protocol_t *proto, uint64_t address, uint64_t *value);

/* Read a string register (null-terminated, up to max_len) */
u3v_status_t u3v_read_string(u3v_protocol_t *proto,
                              uint64_t address, char *buf, uint32_t max_len);

/* Bootstrap: read SBRM and SIRM addresses from ABRM */
u3v_status_t u3v_protocol_bootstrap(u3v_protocol_t *proto);

#ifdef __cplusplus
}
#endif

#endif /* U3V_PROTOCOL_H */
