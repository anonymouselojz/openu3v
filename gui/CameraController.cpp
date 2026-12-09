/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
#include "CameraController.h"
#include <u3v/u3v_sdk.h>
#include <cstring>

CameraController::CameraController()
{
    if (u3v_sdk_init() == U3V_OK)
        m_sdkInit = true;
}

CameraController::~CameraController()
{
    close();
    if (m_sdkInit)
        u3v_sdk_shutdown();
}

std::vector<DeviceInfo> CameraController::discover()
{
    std::vector<DeviceInfo> result;
    u3v_device_info_t devs[8];
    int n = u3v_discover(devs, 8);
    for (int i = 0; i < n; ++i) {
        DeviceInfo d;
        d.vendor_id = devs[i].vendor_id;
        d.product_id = devs[i].product_id;
        d.serial = devs[i].serial;
        d.model = devs[i].model;
        d.manufacturer = devs[i].manufacturer;
        d.device_index = devs[i].device_index;
        result.push_back(d);
    }
    return result;
}

bool CameraController::open(int device_index)
{
    if (m_cam) close();
    return u3v_camera_open(&m_cam, device_index) == U3V_OK;
}

void CameraController::close()
{
    stopStream();
    unloadIsp();
    if (m_cam) {
        u3v_camera_close(m_cam);
        m_cam = nullptr;
    }
}

bool CameraController::isOpen() const { return m_cam != nullptr; }

bool CameraController::startStream(uint32_t num_buffers, uint32_t timeout_ms)
{
    if (!m_cam || m_stream) return false;

    u3v_stream_config_t cfg{};
    cfg.num_buffers = num_buffers;
    cfg.timeout_ms = timeout_ms ? timeout_ms : 1000;
    cfg.transfer_size = 0;

    if (u3v_stream_create(&m_stream, m_cam, &cfg) != U3V_OK)
        return false;

    /* Prime start/stop cycle so that trigger / acquisition settings written
     * just before this call are in effect for the real start below. */
    u3v_camera_start(m_cam);
    u3v_camera_stop(m_cam);

    if (u3v_camera_start(m_cam) != U3V_OK) {
        u3v_stream_destroy(m_stream);
        m_stream = nullptr;
        return false;
    }

    /* If a pipeline was pre-loaded (e.g. right after open()), attach it now. */
    if (m_pipeline) u3v_stream_set_pipeline(m_stream, m_pipeline);

    resetDropStats();
    return true;
}

void CameraController::stopAcquisition()
{
    if (m_cam) u3v_camera_stop(m_cam);
}

void CameraController::stopStream()
{
    /* stopStream may be called on its own (external teardown) OR after
     * stopAcquisition() has already stopped the camera. Re-stopping is
     * cheap and idempotent, so unconditionally call u3v_camera_stop. */
    if (m_cam) u3v_camera_stop(m_cam);
    if (m_stream) {
        u3v_stream_destroy(m_stream);
        m_stream = nullptr;
    }
}

bool CameraController::isStreaming() const { return m_stream != nullptr; }

void CameraController::flushStream()
{
    if (m_cam)
        u3v_camera_flush_stream(m_cam);
}

bool CameraController::restartStream()
{
    if (!m_cam) return false;

    /* Save current stream config before destroying */
    u3v_camera_stop(m_cam);

    if (m_stream) {
        u3v_stream_destroy(m_stream);
        m_stream = nullptr;
    }

    /* Re-create stream with same config */
    u3v_stream_config_t cfg{};
    cfg.num_buffers = 8;
    cfg.timeout_ms = 1000;
    cfg.transfer_size = 0;

    if (u3v_stream_create(&m_stream, m_cam, &cfg) != U3V_OK)
        return false;

    if (u3v_camera_start(m_cam) != U3V_OK) {
        u3v_stream_destroy(m_stream);
        m_stream = nullptr;
        return false;
    }
    return true;
}

bool CameraController::grabFrame(uint8_t *data, uint32_t capacity,
                                  uint32_t &out_size, uint32_t &pixel_format,
                                  uint32_t &width, uint32_t &height,
                                  uint64_t &timestamp,
                                  uint64_t &block_id, uint32_t &dropped_frames)
{
    if (!m_stream) return false;
    dropped_frames = 0;
    out_size = 0;
    pixel_format = 0;

    /* Pipeline attached: use grab_view (stream owns raw storage; pipeline
     * owns processed scratch). No caller allocation, one memcpy. */
    if (m_pipeline) {
        u3v_buffer_t view{};
        if (u3v_stream_grab_view(m_stream, &view) != U3V_OK) return false;
        if (view.status != 0 || view.received_size == 0) return false;
        if (view.received_size > capacity) return false;
        std::memcpy(data, view.data, view.received_size);
        out_size     = view.received_size;
        pixel_format = view.pixel_format;
        width        = view.width;
        height       = view.height;
        timestamp    = view.timestamp;
        block_id     = view.block_id;
    } else {
        /* Raw path — grab DIRECTLY into the caller's buffer (the display ring
         * slot) by wrapping it in a stack u3v_buffer_t. No intermediate buffer,
         * no per-frame calloc/zero-fill/free, no memcpy: the grab loop is then
         * as tight as loss_bench, which is what keeps the synchronous, unqueued
         * stream drained at high fps. The old raw path did a per-frame alloc +
         * zero-fill + copy between grabs, and that latency dropped frames at
         * free-run (~106 fps). buf does not own `data`, so it is never freed. */
        u3v_buffer_t buf{};
        buf.data = data;
        buf.size = capacity;
        bool ok = (u3v_stream_grab(m_stream, &buf) == U3V_OK && buf.status == 0);
        if (ok) {
            width        = buf.width;
            height       = buf.height;
            timestamp    = buf.timestamp;
            block_id     = buf.block_id;
            pixel_format = buf.pixel_format;
            out_size     = buf.received_size;
        }
        if (!ok) return false;
    }

    /* Block-ID gap analysis. */
    if (m_firstFrame) {
        m_firstFrame = false;
    } else {
        uint64_t expected = m_lastBlockId + 2;
        if (block_id > expected) {
            uint32_t gap = static_cast<uint32_t>(block_id - expected);
            dropped_frames = (gap + 1) / 2;
            m_totalDropped += dropped_frames;
        }
    }
    m_lastBlockId = block_id;
    return true;
}

bool CameraController::loadIspPlugins(const std::string &plugin_dir)
{
    unloadIsp();
    if (u3v_pipeline_create(&m_pipeline) != U3V_OK) return false;
    u3v_pipeline_load_dir(m_pipeline, plugin_dir.c_str());
    if (u3v_pipeline_plugin_count(m_pipeline) == 0) {
        u3v_pipeline_destroy(m_pipeline);
        m_pipeline = nullptr;
        return false;
    }
    /* Attach to stream if one is already up; otherwise startStream will
     * pick up the pipeline when the stream is created. */
    if (m_stream) u3v_stream_set_pipeline(m_stream, m_pipeline);
    return true;
}

void CameraController::unloadIsp()
{
    if (m_stream) u3v_stream_set_pipeline(m_stream, nullptr);
    if (m_pipeline) {
        u3v_pipeline_destroy(m_pipeline);
        m_pipeline = nullptr;
    }
}

void CameraController::resetDropStats()
{
    m_lastBlockId = 0;
    m_firstFrame = true;
    m_totalDropped = 0;
}

bool CameraController::setExposure(uint32_t us)
{
    return m_cam && u3v_camera_set_exposure(m_cam, us) == U3V_OK;
}

bool CameraController::setGain(uint32_t gain)
{
    return m_cam && u3v_camera_set_gain(m_cam, gain) == U3V_OK;
}

bool CameraController::setFrameRate(uint32_t fps)
{
    return m_cam && u3v_camera_set_frame_rate(m_cam, fps) == U3V_OK;
}

uint32_t CameraController::getFrameRate()
{
    uint32_t v = 0;
    if (m_cam) u3v_camera_get_frame_rate(m_cam, &v);
    return v;
}

uint32_t CameraController::getExposure()
{
    uint32_t v = 0;
    if (m_cam) u3v_camera_get_exposure(m_cam, &v);
    return v;
}

uint32_t CameraController::getGain()
{
    uint32_t v = 0;
    if (m_cam) u3v_camera_get_gain(m_cam, &v);
    return v;
}

uint32_t CameraController::getPayloadSize()
{
    uint32_t v = 0;
    if (m_cam) u3v_camera_get_payload_size(m_cam, &v);
    return v;
}

CameraInfo CameraController::getInfo() const
{
    CameraInfo info{};
    if (!m_cam) return info;
    const u3v_cam_info_t *ci = u3v_camera_get_info(m_cam);
    if (!ci) return info;
    info.manufacturer = ci->manufacturer;
    info.model = ci->model;
    info.serial = ci->serial;
    info.firmware_version = ci->firmware_version;
    info.sensor_width = ci->sensor_width;
    info.sensor_height = ci->sensor_height;
    return info;
}

bool CameraController::setTriggerSelector(uint32_t selector)
{
    return m_cam && u3v_camera_set_trigger_selector(m_cam, selector) == U3V_OK;
}

bool CameraController::getTriggerMode(uint32_t &mode)
{
    return m_cam && u3v_camera_get_trigger_mode(m_cam, &mode) == U3V_OK;
}

bool CameraController::setTriggerMode(uint32_t mode)
{
    return m_cam && u3v_camera_set_trigger_mode(m_cam, mode) == U3V_OK;
}

bool CameraController::getTriggerSource(uint32_t &source)
{
    return m_cam && u3v_camera_get_trigger_source(m_cam, &source) == U3V_OK;
}

bool CameraController::setTriggerSource(uint32_t source)
{
    return m_cam && u3v_camera_set_trigger_source(m_cam, source) == U3V_OK;
}

bool CameraController::setTriggerActivation(uint32_t activation)
{
    return m_cam && u3v_camera_set_trigger_activation(m_cam, activation) == U3V_OK;
}

bool CameraController::sendSoftwareTrigger()
{
    return m_cam && u3v_camera_send_software_trigger(m_cam) == U3V_OK;
}

uint32_t CameraController::getWidth()
{
    uint32_t v = 0;
    if (m_cam) u3v_camera_get_width(m_cam, &v);
    return v;
}

uint32_t CameraController::getHeight()
{
    uint32_t v = 0;
    if (m_cam) u3v_camera_get_height(m_cam, &v);
    return v;
}

uint32_t CameraController::getOffsetX()
{
    uint32_t v = 0;
    if (m_cam) u3v_camera_get_offset_x(m_cam, &v);
    return v;
}

uint32_t CameraController::getOffsetY()
{
    uint32_t v = 0;
    if (m_cam) u3v_camera_get_offset_y(m_cam, &v);
    return v;
}

bool CameraController::setWidth(uint32_t w)
{
    return m_cam && u3v_camera_set_width(m_cam, w) == U3V_OK;
}

bool CameraController::setHeight(uint32_t h)
{
    return m_cam && u3v_camera_set_height(m_cam, h) == U3V_OK;
}

bool CameraController::setOffsetX(uint32_t x)
{
    return m_cam && u3v_camera_set_offset_x(m_cam, x) == U3V_OK;
}

bool CameraController::setOffsetY(uint32_t y)
{
    return m_cam && u3v_camera_set_offset_y(m_cam, y) == U3V_OK;
}

uint32_t CameraController::getTemperature()
{
    uint32_t v = 0;
    if (m_cam) u3v_camera_get_temperature(m_cam, &v);
    return v;
}

bool CameraController::findMe()
{
    return m_cam && u3v_camera_find_me(m_cam) == U3V_OK;
}
