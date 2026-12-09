/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
#pragma once

/* How the pixels handed to ImageView should be interpreted. Kept in its own
 * header so the grabber (data side) and the view (render side) can share it
 * without either depending on the other. Values are stable so they can travel
 * through a queued signal as a plain int.
 *
 * The viewer does no colour reconstruction: a raw Bayer frame is shown as its
 * single-channel mosaic. A frame that already arrives as RGB (for example from
 * a processing plugin attached to the stream) is shown in colour. */
enum class FrameKind {
    Mono  = 0,   // 8-bit greyscale, one channel
    Bayer = 1,   // raw Bayer mosaic, one byte/pixel, shown as greyscale
    Rgb   = 2,   // interleaved RGB888
};
