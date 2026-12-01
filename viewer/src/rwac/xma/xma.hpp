// XMA decoding for the Skate 3 port.
//
// The Xbox 360 decoded XMA in hardware, so the game executable has no decoder to port. This
// is a port of the WMA Pro decoder in FFmpeg's libavcodec (wmaprodec.c and its tables),
// restricted to XMA2 streams of one or two channels.
//
// A stream is fed its 2048-byte packets in order with `XmaStream::decode_packet` and
// returns 512-sample frames of floats in [-1, 1).
//
// C++ port of skate2-xma `src/lib.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt). The skate2-xma crate itself is licensed under the GNU
// Lesser General Public License 2.1 or later, like the FFmpeg code it derives from (the copyright lines are
// kept in each header).
// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once

// `pub use decoder::{Error, PACKET_BYTES, SAMPLES_PER_FRAME, XmaStream};`: those are declared in
// decoder.hpp, in namespace skate3::viewer::audio::rwac::xma (the crate's modules bits, mdct, tables and
// vlc are the headers next to it).
#include "decoder.hpp"
