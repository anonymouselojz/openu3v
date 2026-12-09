/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
#pragma once

#include <QThread>
#include <QImage>
#include <QElapsedTimer>
#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

class CameraController;

class FrameGrabber : public QThread
{
    Q_OBJECT
public:
    explicit FrameGrabber(CameraController *ctrl, QObject *parent = nullptr);
    void requestStop();

    /* Display back-pressure release. The GUI thread calls this once it has
     * finished consuming the QImage from the previous frameReady (painted it,
     * and saved it if recording). Until then the grabber holds the emitted
     * ring slot stable and will not emit another display frame, which keeps
     * the zero-copy shallow-view emit safe even when the GUI can't keep up. */
    void notifyFrameConsumed() { m_displayBusy.store(false, std::memory_order_release); }

    /* Cap the *display* rate (fps). Capture always runs at full sensor rate;
     * this only throttles how often a frame is emitted to the GUI. Lowering it
     * cuts the GUI thread's per-frame upload/render/swap cost, which on loaded
     * hosts is what preempts the capture thread and causes preview drops. Safe
     * to call from any thread while streaming. */
    void setDisplayFps(int fps) {
        if (fps < 1)  fps = 1;
        if (fps > 120) fps = 120;
        m_minEmitIntervalMs.store(1000 / fps, std::memory_order_relaxed);
    }

signals:
    /* kind is a FrameKind value (passed as int so it rides the queued
     * connection cleanly): Mono / Bayer / Rgb. Bayer frames are the raw
     * single-channel mosaic. */
    void frameReady(const QImage &image, int kind);
    void fpsUpdated(double fps);
    void errorOccurred(const QString &msg);
    void frameDropDetected(uint32_t dropped, uint64_t total);

protected:
    void run() override;

private:
    CameraController *m_ctrl;
    std::atomic<bool> m_stop{false};
    /* Triple-buffered ring of frame backings. Grabber writes into ring[idx],
     * emits a shallow-view QImage, then advances idx. Combined with the
     * one-in-flight back-pressure below (m_displayBusy), the emitted slot is
     * never reused until the GUI has released it, so the shallow view the GUI
     * paints can't be overwritten mid-use. */
    std::array<std::vector<uint8_t>, 3> m_ring;
    int m_ringIdx = 0;
    /* true from the moment a display frame is emitted until the GUI calls
     * notifyFrameConsumed(). While true the grabber keeps capturing but skips
     * emitting, bounding the display queue to one frame. */
    std::atomic<bool> m_displayBusy{false};
    /* Minimum ms between emitted display frames (25 fps default). Lower display
     * rate = less GUI-thread contention with capture. Runtime-adjustable. */
    std::atomic<qint64> m_minEmitIntervalMs{40};
};
