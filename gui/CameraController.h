/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Forward declarations matching SDK typedefs
typedef struct u3v_camera u3v_camera_t;
typedef struct u3v_stream u3v_stream_t;
typedef struct u3v_pipeline u3v_pipeline_t;

struct DeviceInfo {
    uint16_t vendor_id;
    uint16_t product_id;
    std::string serial;
    std::string model;
    std::string manufacturer;
    int device_index;
};

struct CameraInfo {
    std::string manufacturer;
    std::string model;
    std::string serial;
    std::string firmware_version;
    uint32_t sensor_width;
    uint32_t sensor_height;
};

class CameraController
{
public:
    CameraController();
    ~CameraController();

    CameraController(const CameraController &) = delete;
    CameraController &operator=(const CameraController &) = delete;

    std::vector<DeviceInfo> discover();
    bool open(int device_index);
    void close();
    bool isOpen() const;

    bool startStream(uint32_t num_buffers = 8, uint32_t timeout_ms = 1000);
    /* Stop acquisition on the camera only. Unblocks any in-flight USB
     * reads without freeing the stream. Safe to call while grabber thread
     * is still running — it lets the grabber exit its loop cleanly before
     * we tear the stream down. */
    void stopAcquisition();
    void stopStream();
    void flushStream();
    bool restartStream();
    bool isStreaming() const;

    bool grabFrame(uint8_t *data, uint32_t capacity,
                   uint32_t &out_size, uint32_t &pixel_format,
                   uint32_t &width, uint32_t &height, uint64_t &timestamp,
                   uint64_t &block_id, uint32_t &dropped_frames);

    /* ISP pipeline (optional). Load .dll/.so files from `plugin_dir`; on
     * success the pipeline is attached to the stream and grabFrame() will
     * return processed frames. Safe to call before startStream. */
    bool loadIspPlugins(const std::string &plugin_dir);
    void unloadIsp();
    u3v_pipeline_t *pipeline() const { return m_pipeline; }

    bool setExposure(uint32_t us);
    bool setGain(uint32_t gain);
    bool setFrameRate(uint32_t fps);

    uint32_t getExposure();
    uint32_t getGain();
    uint32_t getFrameRate();
    uint32_t getPayloadSize();

    CameraInfo getInfo() const;

    bool setTriggerSelector(uint32_t selector);
    bool getTriggerMode(uint32_t &mode);
    bool setTriggerMode(uint32_t mode);
    bool getTriggerSource(uint32_t &source);
    bool setTriggerSource(uint32_t source);
    bool setTriggerActivation(uint32_t activation);
    bool sendSoftwareTrigger();

    /* ROI */
    uint32_t getWidth();
    uint32_t getHeight();
    uint32_t getOffsetX();
    uint32_t getOffsetY();
    bool setWidth(uint32_t w);
    bool setHeight(uint32_t h);
    bool setOffsetX(uint32_t x);
    bool setOffsetY(uint32_t y);

    /* Misc */
    uint32_t getTemperature();
    bool findMe();

    /* Frame drop statistics */
    void resetDropStats();
    uint64_t getTotalDroppedFrames() const { return m_totalDropped; }

private:
    u3v_camera_t   *m_cam = nullptr;
    u3v_stream_t   *m_stream = nullptr;
    u3v_pipeline_t *m_pipeline = nullptr;
    bool m_sdkInit = false;

    /* Frame drop detection */
    uint64_t m_lastBlockId = 0;
    bool m_firstFrame = true;
    uint64_t m_totalDropped = 0;
};
