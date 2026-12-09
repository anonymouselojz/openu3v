/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
/**
 * u3v_protocol.c - GenCP protocol implementation
 */
#include "u3v/u3v_protocol.h"
#include "u3v/u3v_imx296.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* Max single GenCP transfer (conservative default before bootstrap) */
#define INITIAL_MAX_CMD  512
#define INITIAL_MAX_ACK  512

u3v_status_t u3v_protocol_init(u3v_protocol_t *proto, u3v_usb_handle_t *usb) {
    if (!proto || !usb) return U3V_ERR_INVALID_PARAM;
    memset(proto, 0, sizeof(*proto));
    proto->usb = usb;
    proto->request_id = 1;
    proto->max_cmd_transfer = INITIAL_MAX_CMD;
    proto->max_ack_transfer = INITIAL_MAX_ACK;
    proto->timeout_ms = U3V_DEFAULT_TIMEOUT_MS;
    return U3V_OK;
}

/* Build and send a READMEM command, receive acknowledge */
u3v_status_t u3v_read_mem(u3v_protocol_t *proto,
                           uint64_t address, void *data, uint32_t size)
{
    if (!proto || !data || size == 0) return U3V_ERR_INVALID_PARAM;

    uint32_t offset = 0;
    while (offset < size) {
        /* Chunk size limited by max ack transfer minus header overhead */
        uint32_t chunk = size - offset;
        uint32_t max_payload = proto->max_ack_transfer - sizeof(gencp_header_t);
        if (chunk > max_payload) chunk = max_payload;

        /* Build command packet */
        uint8_t cmd_buf[sizeof(gencp_header_t) + sizeof(gencp_readmem_cmd_t)];
        gencp_header_t *hdr = (gencp_header_t *)cmd_buf;
        gencp_readmem_cmd_t *cmd = (gencp_readmem_cmd_t *)(cmd_buf + sizeof(gencp_header_t));

        hdr->prefix     = GENCP_PREFIX_MAGIC;
        hdr->flag       = 0x4000;  /* request acknowledge */
        hdr->command_id = GENCP_READMEM_CMD;
        hdr->length     = sizeof(gencp_readmem_cmd_t);
        hdr->request_id = proto->request_id++;

        cmd->address  = address + offset;
        cmd->reserved = 0;
        cmd->count    = (uint16_t)chunk;

        u3v_status_t st = u3v_usb_control_write(proto->usb, cmd_buf, sizeof(cmd_buf),
                                                  proto->timeout_ms);
        if (st != U3V_OK) return st;

        /* Read acknowledge */
        uint8_t ack_buf[U3V_MAX_ACK_BUFFER];
        uint32_t ack_len = 0;
        st = u3v_usb_control_read(proto->usb, ack_buf, sizeof(ack_buf),
                                   &ack_len, proto->timeout_ms);
        if (st != U3V_OK) return st;

        if (ack_len < sizeof(gencp_header_t)) return U3V_ERR_PROTOCOL;

        gencp_header_t *ack_hdr = (gencp_header_t *)ack_buf;

        /* Handle PENDING_ACK - device needs more time */
        while (ack_hdr->command_id == GENCP_PENDING_ACK) {
            if (ack_len < sizeof(gencp_header_t) + sizeof(gencp_pending_ack_t))
                return U3V_ERR_PROTOCOL;
            gencp_pending_ack_t *pending =
                (gencp_pending_ack_t *)(ack_buf + sizeof(gencp_header_t));
            uint32_t wait_ms = pending->timeout_ms;
            if (wait_ms == 0) wait_ms = 100;

            /* Re-read with extended timeout */
            st = u3v_usb_control_read(proto->usb, ack_buf, sizeof(ack_buf),
                                       &ack_len, wait_ms + 500);
            if (st != U3V_OK) return st;
            if (ack_len < sizeof(gencp_header_t)) return U3V_ERR_PROTOCOL;
            ack_hdr = (gencp_header_t *)ack_buf;
        }

        if (ack_hdr->prefix != GENCP_PREFIX_MAGIC) return U3V_ERR_PROTOCOL;
        if (ack_hdr->command_id != GENCP_READMEM_ACK) return U3V_ERR_PROTOCOL;

        /* Check GenCP status in flag field */
        uint16_t status = ack_hdr->flag & 0x7FFF;
        if (status != GENCP_STATUS_SUCCESS) return U3V_ERR_PROTOCOL;

        uint32_t payload_len = ack_hdr->length;
        if (payload_len < chunk) return U3V_ERR_PROTOCOL;

        memcpy((uint8_t *)data + offset, ack_buf + sizeof(gencp_header_t), chunk);
        offset += chunk;
    }
    return U3V_OK;
}

u3v_status_t u3v_write_mem(u3v_protocol_t *proto,
                            uint64_t address, const void *data, uint32_t size)
{
    if (!proto || !data || size == 0) return U3V_ERR_INVALID_PARAM;

    uint32_t offset = 0;
    while (offset < size) {
        uint32_t chunk = size - offset;
        uint32_t max_payload = proto->max_cmd_transfer - sizeof(gencp_header_t) - 8;
        if (chunk > max_payload) chunk = max_payload;

        uint32_t pkt_size = sizeof(gencp_header_t) + 8 + chunk; /* 8 = address field */
        uint8_t *cmd_buf = (uint8_t *)malloc(pkt_size);
        if (!cmd_buf) return U3V_ERR_NO_MEMORY;

        gencp_header_t *hdr = (gencp_header_t *)cmd_buf;
        hdr->prefix     = GENCP_PREFIX_MAGIC;
        hdr->flag       = 0x4000;
        hdr->command_id = GENCP_WRITEMEM_CMD;
        hdr->length     = (uint16_t)(8 + chunk);
        hdr->request_id = proto->request_id++;

        /* Write address (64-bit) followed by data */
        uint64_t addr = address + offset;
        memcpy(cmd_buf + sizeof(gencp_header_t), &addr, 8);
        memcpy(cmd_buf + sizeof(gencp_header_t) + 8, (const uint8_t *)data + offset, chunk);

        u3v_status_t st = u3v_usb_control_write(proto->usb, cmd_buf, pkt_size,
                                                  proto->timeout_ms);
        free(cmd_buf);
        if (st != U3V_OK) return st;

        /* Read acknowledge */
        uint8_t ack_buf[64];
        uint32_t ack_len = 0;
        st = u3v_usb_control_read(proto->usb, ack_buf, sizeof(ack_buf),
                                   &ack_len, proto->timeout_ms);
        if (st != U3V_OK) return st;
        if (ack_len < sizeof(gencp_header_t)) return U3V_ERR_PROTOCOL;

        gencp_header_t *ack_hdr = (gencp_header_t *)ack_buf;
        if (ack_hdr->command_id != GENCP_WRITEMEM_ACK) return U3V_ERR_PROTOCOL;

        uint16_t status = ack_hdr->flag & 0x7FFF;
        if (status != GENCP_STATUS_SUCCESS) return U3V_ERR_PROTOCOL;

        offset += chunk;
    }
    return U3V_OK;
}

u3v_status_t u3v_read_reg32(u3v_protocol_t *proto, uint64_t address, uint32_t *value) {
    return u3v_read_mem(proto, address, value, 4);
}

u3v_status_t u3v_write_reg32(u3v_protocol_t *proto, uint64_t address, uint32_t value) {
    return u3v_write_mem(proto, address, &value, 4);
}

u3v_status_t u3v_read_reg64(u3v_protocol_t *proto, uint64_t address, uint64_t *value) {
    return u3v_read_mem(proto, address, value, 8);
}

u3v_status_t u3v_read_string(u3v_protocol_t *proto,
                              uint64_t address, char *buf, uint32_t max_len)
{
    if (!buf || max_len == 0) return U3V_ERR_INVALID_PARAM;
    memset(buf, 0, max_len);
    uint32_t read_len = (max_len > 64) ? 64 : max_len;
    return u3v_read_mem(proto, address, buf, read_len);
}

u3v_status_t u3v_protocol_bootstrap(u3v_protocol_t *proto) {
    if (!proto) return U3V_ERR_INVALID_PARAM;

    u3v_status_t st;

    /* Read SBRM address from ABRM */
    uint64_t sbrm_addr = 0;
    st = u3v_read_reg64(proto, ABRM_SBRM_ADDRESS, &sbrm_addr);
    if (st != U3V_OK || sbrm_addr == 0)
        sbrm_addr = IMX296_SBRM_BASE;
    proto->sbrm_address = sbrm_addr;

    /* Read max command/ack transfer lengths from SBRM */
    st = u3v_read_reg32(proto, sbrm_addr + SBRM_MAX_CMD_TRANSFER, &proto->max_cmd_transfer);
    if (st != U3V_OK || proto->max_cmd_transfer == 0)
        proto->max_cmd_transfer = INITIAL_MAX_CMD;

    st = u3v_read_reg32(proto, sbrm_addr + SBRM_MAX_ACK_TRANSFER, &proto->max_ack_transfer);
    if (st != U3V_OK || proto->max_ack_transfer == 0)
        proto->max_ack_transfer = INITIAL_MAX_ACK;

    /* Read SIRM address from SBRM */
    st = u3v_read_reg64(proto, sbrm_addr + SBRM_SIRM_ADDRESS, &proto->sirm_address);
    if (st != U3V_OK || proto->sirm_address == 0)
        proto->sirm_address = IMX296_SIRM_BASE;

    st = u3v_read_reg32(proto, sbrm_addr + SBRM_SIRM_LENGTH, &proto->sirm_length);
    if (st != U3V_OK || proto->sirm_length == 0)
        proto->sirm_length = 0x30;

    return U3V_OK;
}
