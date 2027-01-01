# Native raster sharing prototype (D3D11, opt-in design)

This isolated source-first slice is **not a launchable exporter**. It does not change
normal MAME/CAP behavior, command line, BGFX scheduling or output. It adds a narrow
candidate-source accessor, a render-thread-only NT shared resource/copy helper,
and a portable packet/epoch contract. No handle is exported unless a future
explicit opt-in launcher invokes the helper on the owning render thread.

## Scope and next integration

* Source: chain_manager::update_screen_textures runs under primitive-list lock before
  process_screen_chains and window composition. native_export_source returns a
  candidate handle only while that lock is held and the current primitive list is
  valid. It is limited to one unpadded, unadjusted, untinted ARGB32/BGRA8 screen,
  window zero, no palette conversion; reject all other cases. A later native
  post-converter tap is required for common RGB32/palette/YUV screens, such as
  games whose source is indexed. Never expose a raw palette upload as game pixels.
* BGFX API thread cannot access the D3D11 resource; platform.h marks native
  handle access as render-thread-only. The ordinary D3D11 texture creation has
  MiscFlags=0. A future reviewed bridge must carry the candidate to a bounded
  BGFX render command, ensure the latest canonical source upload/conversion has
  actually executed, and verify texture lifetime/alpha and exact geometry.
  Do not call getInternal/overrideInternal from the MAME API thread. Do not
  globally alter BGFX texture creation or inject DLLs.
* d3d11_slot takes a caller-supplied owning D3D11 device, expected hardware
  adapter LUID and unique nonzero generation. It creates the R36 typeless
  BGRA keyed-mutex + NT-handle resource; it exports an unnamed handle only.
  One native-size GPU CopyResource into that resource, Flush and ReleaseSync(1)
  follows nonblocking AcquireSync(0,0); timeout means busy/drop, device-loss
  or abandoned ownership retires that slot. No CPU readback or second CPU upload.
  Same-device source/context required. No source resizing, scaling or conversion.
  This is not producer-side zero copy. Consumer imports using its exact child
  process handle, never PID discovery or named-resource lookup.
* R36 packet compatibility (64-byte little-endian words) hello encodes adapter
  in sequence, native width/height in timestamp, producer PID in status and NT
  handle in value. For live data, stamps are monotonically increasing 100 ns
  units with explicit clock domain, not the fixture's seq*166667. The parent
  must establish orientation/display aspect/color and actual controllable
  readiness independently (a video frame is not readiness). No stale generations
  or duplicate sequence/stamp; busy does not advance epoch.
* Future IPC: launcher passes only explicit inherited private handles and the
  approved adapter/generation; no stdout diagnostics mixed with packets. A
  dedicated IPC worker owns bounded control and receipt queues to ensure a
  blocked peer never blocks render/emulation. Only one outstanding published
  frame; avoid waiting in renderer. Stop/close/peer loss retire resources;
  restart/mode change must establish fresh generation and handle. HoldExit is
  R36 test-only, not a production command.
* Preserve stock MAME WGC/window/fullscreen fallback for prior versions and
  unsupported games. This design is for native raster only; no vector,
  multi-screen, audio/input, physical CRT, or window ownership proof.

## Validation

Compile-time C++17 assertions in native_raster_protocol_smoke.cpp test packet
identity/geometry refusal and sequence/epoch invariants. Isolated GCC -fsyntax-only
passed with -Wall -Wextra -Werror -pedantic (same contents concatenated in stdin).
No native MAME or D3D11 compile/run has been performed. Before native admission,
compile MAME's Windows/BGFX target and an isolated same-adapter hardware fixture
with the exact helper, verifying both source and consumer pixels, drop, stale,
resize/restart, peer death; then implement upstream-style typed opt-in render
command + IPC with stock unchanged tests. Real MAME raster bridge acceptance
must include post-conversion palette and RGB32 sources. This is a fork-local
draft for review, BSD-3-Clause like adjacent MAME OSD code; upstream submission
requires complete integration, license review, and MAME maintainers' feedback.

## Follow-up: canonical RGB32 and indexed16 candidates

The first accessor intentionally refuses packed and indexed uploads. MAME's
screen.cpp selects TEXFORMAT_RGB32 for bitmap_rgb32 updates (Metal Slug) and
TEXFORMAT_PALETTE16 for bitmap_ind16 updates (for example Pac-Man's
screen_update_pacman, pacman_v.cpp blob 00639d08555f0401fa99cecef4efa3604deffa72).
These are source inspection witnesses, not executed game captures.

The optional native_candidate out-parameter of process_screen_chains now
observes the mandatory converter/adjuster prefix for a single window-zero
screen. Only dynamically inserted converter/adjuster entries tagged with exact
source format qualify; arbitrary JSON names do not. RGB32 requires converter
and, if palette adjustment is required, adjuster; indexed16 requires a live
palette and converter. A currently tinted source must have tint enabled on
the converter. ARGB32 uses the prior direct candidate only if unadjusted.
Unsupported formats, skipped/failed prefix, non-native guest target geometry,
unexpected passes or later writes to screen all produce no converted candidate.

chain::insert_effect uses a BGRA8 guest-sized, double-buffered screen target;
chain_entry::submit queues the draw, then page_flip. At that moment texture()
identifies the newly queued output page, not the previous page. The candidate
contains that handle and the view ID after which a future render-thread
export command must run. It proves queued API submission only, not GPU
completion, and cannot be used after resource destruction/resize. The actual
copy command, explicit bounded IPC, renderer lifetime integration and
native GPU equivalence remain pending. No opt-in caller is wired yet. No
existing MAME chain or texture is replaced. Allocation exhaustion now refuses
submission rather than accessing undefined transient vertex data; adjuster
state is explicitly initialized. Otherwise normal chain behavior unchanged.

Portable C++17 compile-time tests now cover RGB32, adjusted RGB32, indexed16,
ARGB32, invalid palette/format/size/multiscreen, prefix stage ordering and
wrong-size/format/style target rejection; GCC -fsyntax-only with
-Wall -Wextra -Werror -pedantic passed. Next native verification should use
Metal Slug RGB32 and Pac-Man indexed16, comparing post-converter canonical
image to the independent stock raster witness at source dimensions; check
palette changes, padded uploads and exact pixel alpha, frame-page freshness,
prescale refusal, and default unmodified behavior. This does not claim either
game is already runtime-exportable.
