/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
#include "FrameGrabber.h"
#include "CameraController.h"
#include "FrameKind.h"
#include <u3v/u3v_types.h>

FrameGrabber::FrameGrabber(CameraController *ctrl, QObject *parent)
    : QThread(parent), m_ctrl(ctrl)
{
}

void FrameGrabber::requestStop()
{
    m_stop.store(true, std::memory_order_release);
}

void FrameGrabber::run()
{
    uint32_t payloadSize = m_ctrl->getPayloadSize();
    if (payloadSize == 0) {
        emit errorOccurred("Payload size is 0");
        return;
    }

    /* Preallocate ring backings once (worst case RGB8 = 3 bytes/pixel).
     * From here on the grabber does zero per-frame malloc. */
    const size_t slotSize = static_cast<size_t>(payloadSize) * 3u;
    for (auto &v : m_ring) v.resize(slotSize);

    QElapsedTimer fpsTimer;
    fpsTimer.start();
    QElapsedTimer emitTimer;
    emitTimer.start();
    /* Display throttle: capping the *display* rate (default 25 fps, adjustable
     * via setDisplayFps) bounds the GUI thread's per-frame upload/render/swap
     * cost — on loaded hosts that per-frame cost is what preempts this capture
     * thread and causes preview drops. Capture itself always runs full rate. */

    int frameCount = 0;
    int totalFrames = 0;
    int consecutiveErrors = 0;

    while (!m_stop.load(std::memory_order_acquire)) {
        auto &target = m_ring[m_ringIdx];
        uint32_t w = 0, h = 0;
        uint64_t ts = 0, block_id = 0;
        uint32_t dropped = 0;
        uint32_t out_size = 0, pf = 0;

        bool ok = m_ctrl->grabFrame(target.data(), static_cast<uint32_t>(target.size()),
                                     out_size, pf, w, h, ts, block_id, dropped);

        if (m_stop.load(std::memory_order_acquire))
            break;

        if (ok && w > 0 && h > 0) {
            consecutiveErrors = 0;
            ++frameCount;
            ++totalFrames;

            if (dropped > 0) {
                emit frameDropDetected(dropped, m_ctrl->getTotalDroppedFrames());
            }

            /* Emit a display frame only when BOTH the throttle interval has
             * elapsed AND the GUI has finished the previous frame
             * (m_displayBusy == false). This one-in-flight back-pressure is
             * what makes the zero-copy shallow-view emit safe: without it, on a
             * host whose GUI can't sustain the display rate (weak CPUs such as
             * Raspberry Pi 5), the queued frames pile up and the grabber laps
             * the ring, so the GUI paints a slot already overwritten by a newer
             * frame — the "top-green / bottom-red" torn-display flicker.
             * Bounding the queue to one keeps the emitted slot stable until the
             * GUI releases it, and — unlike deep-copying here — adds no per-frame
             * work to the grab loop, so it never stalls capture / drops frames.
             * A slow GUI simply sees fewer *display* frames; capture is
             * untouched. */
            if (emitTimer.elapsed() >= m_minEmitIntervalMs.load(std::memory_order_relaxed)
                && !m_displayBusy.load(std::memory_order_acquire)) {
                QImage img;
                FrameKind kind;
                if (pf == PFNC_RGB8) {
                    img = QImage(target.data(), w, h, w * 3, QImage::Format_RGB888);
                    kind = FrameKind::Rgb;
                } else if (pf == PFNC_BAYERRG8 || pf == PFNC_BAYERGR8 ||
                           pf == PFNC_BAYERGB8 || pf == PFNC_BAYERBG8) {
                    /* Raw Bayer mosaic, one byte/pixel, shown as greyscale. */
                    img = QImage(target.data(), w, h, w, QImage::Format_Grayscale8);
                    kind = FrameKind::Bayer;
                } else {
                    /* Mono8 (or anything else) — plain greyscale. */
                    img = QImage(target.data(), w, h, w, QImage::Format_Grayscale8);
                    kind = FrameKind::Mono;
                }
                m_displayBusy.store(true, std::memory_order_release);
                emit frameReady(img, static_cast<int>(kind));
                m_ringIdx = (m_ringIdx + 1) % static_cast<int>(m_ring.size());
                emitTimer.restart();
            }
        } else {
            consecutiveErrors++;
            if (consecutiveErrors >= 10) {
                if (!m_ctrl->restartStream())
                    emit errorOccurred("Stream restart failed");
                consecutiveErrors = 0;
            } else if (consecutiveErrors >= 5) {
                m_ctrl->flushStream();
            }
        }

        qint64 elapsed = fpsTimer.elapsed();
        if (elapsed >= 1000) {
            double fps = frameCount * 1000.0 / elapsed;
            emit fpsUpdated(fps);
            frameCount = 0;
            fpsTimer.restart();
        }
    }
}
