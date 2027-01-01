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

## Opt-in backend/IPC experiment

This follow-up wires the previously unused producer into drawbgfx under a
private launcher opt-in. Without all three validated environment values below
there is no request or pipe operation. Single window and D3D11 only. The
fork-local BGFX platform API places one callback/texture/first-last converter
view range on the existing submit Frame. Frame::start clears it; normal frame
swap synchronizes it to the render thread. The D3D11 backend executes after
submitted views, before post-command texture destruction. It requires each
converter view to have actually submitted its six-vertex nonindexed quad
(one or two views); direct ARGB candidate has no converter view prerequisite
(upload is in pre-commands). The candidate refuses later writes to its screen
target. Renderer shutdown calls the registered callback with null to drop its
device reference/slot and close pipe. No arbitrary native pointer access on
the MAME API thread; no added BGFX pass or CPU readback/second upload.
No claim of measured GPU time or actual native compilation yet.

### Launcher contract (version 2 PUSH, distinct from R36 version 1 PULL)

Use only a trusted parent that creates and connects a single private named
pipe *itself*. No child name lookup. Parent uses a unique random pipe name
and a restrictive same-owner DACL, CreateNamedPipeW with
PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT |
PIPE_REJECT_REMOTE_CLIENTS, max instances 1, in/out buffers at least 4096,
inheritable server handle via SECURITY_ATTRIBUTES. Parent opens its exact
client endpoint with GENERIC_READ | FILE_WRITE_ATTRIBUTES (noninheritable; this permits SetNamedPipeHandleState but not outbound command writes), and calls ConnectNamedPipe;
ERROR_PIPE_CONNECTED is success if client already connected. Set client's
read mode PIPE_READMODE_MESSAGE. No inbound messages or command protocol.
Duplex server access is needed for mode queries; child only writes.
No arbitrary named pipe or process lookup by child.

Use STARTUPINFOEX with PROC_THREAD_ATTRIBUTE_HANDLE_LIST containing the
server handle and any explicitly required standard handles; bInheritHandles
TRUE. Exact child env additions, decimal ASCII no signs/whitespace/leading
zero:
* MAME_NATIVE_RASTER_PIPE = inherited server HANDLE numeric value
* MAME_NATIVE_RASTER_ADAPTER = expected same hardware adapter LUID packed
  low32 | high32<<32
* MAME_NATIVE_RASTER_GENERATION = initial unique nonzero epoch

Start one normal window with -video bgfx -bgfx_backend d3d11
-bgfx_screen_chains default and prescale 1, private ROM/config/state paths.
Do not request no-window/session-0 operation as proof of interactive play;
BGFX window creation may require an attended desktop. Parent closes its
server duplicate immediately after launch, retains exact child process handle
and only client reader. Child checks inherited flag/message-mode server and
buffer size, clears inheritance, sets/verifies PIPE_NOWAIT|PIPE_READMODE_MESSAGE.
If any check fails, disable rather than falling back to blocking I/O.
No reader thread in MAME and no blocking pipe waits. Message-mode nonblocking
write must deliver one entire packet; zero/partial/error => retire slot and close
pipe, fail closed; parent detects EOF or missing frame deadline and uses stock
fallback. This Windows pipe behavior and access rights still need actual native
negative/positive validation.

Packet = 8 little-endian uint64_t magic, version, kind, generation, sequence,
timestamp, status, value, exactly 64 bytes. Magic 0x4c41435254495043, version
**2** for this spontaneous push transport. Version 1 R36 fixture is unchanged;
not wire-compatible because acknowledgments are pushed and include counters.
Hello kind=1: generation current, sequence=adapter LUID, timestamp=width<<32|height,
status=child PID, value=unnamed NT shared resource handle numeric value. Parent
validates PID against owned child, adapter and dimensions, and duplicates using
DuplicateHandle on exact CreateProcess handle (PROCESS_DUP_HANDLE), never
OpenProcess or resource name lookup. Import D3D11SharedRaster in that epoch.
Ack kind=3: generation current, sequence monotonic per epoch (gaps allowed),
timestamp nonnegative monotonic host 100 ns ticks (not physical beam/source
timestamp), status cumulative producer GPU copies, value cumulative producer
busy drops. No raw audio or data in pipe. Consumer-side input-copy count is
a separate measurement using existing renderer, not the producer Ack counter.
Consumer AcquireSync(1,0), sample CRT, ReleaseSync(0). Producer AcquireSync(0,0),
one native-sized GPU CopyResource, Flush, ReleaseSync(1), send Ack. Busy means
drop that frame without overwriting; no Busy packet, next Ack includes drop
count. Any failed copy, pipe write, invalid format, abandoned mutex, device
failure closes producer instead of stalling. Parent must discard stale
generation/reject duplicate or nonmonotonic metadata and observe lease
lifetime. A geometry/device change resets slot, increments generation and
sends new Hello; parent discards old imported slot and duplicates new handle.
If parent cannot duplicate a superseded handle, fail closed and fallback.
On producer exit/EOF discard slot; never wait on orphaned mutex. A blocked
parent must not prevent normal emulator progress; use bounded read deadline.

Native tests needed: (1) compile MAME and new BGFX API, (2) dedicated Windows
parent creates restricted private message pipe as above, duplicates exact
producer handle, checks version-2 packets and consumes keyed mutex via
existing R35/R36 consumer, including stopped reader, invalid handle/adapter,
epoch change and shutdown; verify default run emits no packets, (3) real Metal
Slug and Pac-Man compare native converted pixels/geometry/alpha against a
separate reference, no source rescale or extra input copy, and measure producer
copy timing, (4) attended input/audio, readiness and physical presentation.
No claim that the modified Windows executable has compiled or run; no native
dispatch or CAP branch changes.

### Compile and qualification staging (review-only)

Version-2 Ack invariant: copies + busy == sequence per epoch. Every attempt
increments sequence, successful publication increments copies, mutex timeout
increments busy; invalid/lost/error closes without Ack. A missing or duplicate
host stamp is skipped before the sequence advances. Hello increments generation
exactly once on geometry/device change, resets all counters; consumer discards
old epoch. The producer's last failed write can follow a GPU copy that was not
Acked; report only acknowledged copy count.

Phase A, **small native helper**: stage exact four files native_raster_protocol.h,
native_raster_d3d11.h, native_raster_ipc.h, native_raster_ipc_smoke.cpp
from this reviewed draft (plus protocol_smoke.cpp for portable gate). Build
with installed MSVC from existing AiWorker IdealCRT route, isolated source
and result directory, no MAME compile/dependency install. CMake target is
a standalone executable: C++17, /W4 /permissive- /EHsc, WIN32_LEAN_AND_MEAN,
NOMINMAX, link d3d11 dxgi advapi32 ole32; use Visual Studio 17 2022 x64,
SDK 10.0.26100.0, toolset 14.44.35207, Release, /nodeReuse:false.
Run protocol compile/executable smoke, then IPC --optout and --hardware
as fresh processes, private generated pixels only. Same-process two-device
hardware helper test, not actual cross-process MAME. It exercises restrictive
private message pipe, nowait full-pipe failure with no reader, key 0/1,
one Ack per native copy, busy no-reader holds, exact BGRA comparisons, resize
generation+1, disconnected peer closure. Expected fixed terminal lines:
MAME_NATIVE_RASTER_OPTOUT passed=1
MAME_NATIVE_RASTER_HELPER hardware=1 compared=64 acked_producer_copies=3 busy=8 resize=1 disconnected=1 nowait_full=1 optout=separate
Time gates: configure 90s, build 180s, optout 10s, hardware 30s and qualified
shared supervisor lease/clean tree after every step. No native job from this
document; use exact independent reviewed route, sanitized child environment.
Helper compile failures should be fixed before proceeding to BGFX.

Phase B, **focused actual MAME/BGFX compile**: Kings #444 / #445 and
https://github.com/castles999/Kings/issues/444#issuecomment-7730908603
prove the older CAP60 incremental lane used an authenticated 1,480-object
cache and UCRT64 GCC/make; sound-only build+archive+link 20.547 s. Its
MAME base fc155ce284857fa03dd3715a04a0c3a4b385d2c7 and CAP overlay are NOT
this fork's MAME 0.289 base f34f02505e32c1993c6a782b6814232cbfc74e36.
Do not reuse/modify the CAP build tree, executable, claims or cache.
Historical pins (reverify current):
C:/msys64/ucrt64/bin/gcc.exe f96a3bdb1d3a3967b309d75c7413399391e857b5be4cb17162572ed66f6772a0
C:/msys64/ucrt64/bin/g++.exe 798a6eb495b30cf771dc759b5508d269ecb0dddac739719e8b30fe0ac0744b69
C:/msys64/usr/bin/make.exe 91b7e155590d59db22e5eb0a3ffeec6350149f70f9ed2c242d133e584eb72fee
C:/msys64/usr/bin/bash.exe 41b09f0a9c1c68fd65253a7e8087b3775f0af245b729ade74ca4425d14392c2d
Existing route uses MSYSTEM=UCRT64, MINGW_PREFIX=/ucrt64, strict PATH
(C:/msys64/ucrt64/bin;C:/msys64/usr/bin;C:/Windows/System32;C:/Windows),
scratch HOME/TEMP/TMP, bash --noprofile --norc -c fixed literal command.
No network tool/dependency install or new tool permissions.

First require read-only preflight: confirm exact non-CAP local Git objects
or immutable archive for MAME base+reviewed bridge head (b4cecaf4), current
source inventory, tool executable/dependency closure and hashes, measured free
disk, absence of capture processes/unknown claims, exclusive shared lease.
If exact local objects/source unavailable, hold rather than clone huge
repository/download. Stage exact reviewed source archive in fresh isolated
C:/AiWorker/workspaces/MAME-LivingArcade-native-<request>, no reparse points,
verify Git blob closure and exact delta. Reuse a pre-generated object cache
only if it belongs to this same independent workspace, baseline identity,
SOURCES, tool hashes, generated headers and flags; no cross-CAP copy.
Use at least historical 50,000,000,000 bytes free after staging plus verified
estimated build growth and preserve required free headroom for other projects;
hold if estimate unavailable or gate insufficient.

Generate isolated build plan with fixed known source list
SOURCES=src/mame/snk/neogeo.cpp,src/mame/pacman/pacman.cpp, independent
BUILDDIR=build-lanative, SUBTARGET=lanative, IGNORE_GIT=1, -j4 (never >6).
Pin exact MAME generation dependencies (Python, bundled GENie, make/gcc,
headers, libraries) from generated receipt. Inspect native dry-run make
plan before compile; actual generated output basename and command arguments
must be verified from this exact revision, not assumed. For first native
compile, target only exact generated objects for changed BGFX/API and renderer
sources bgfx.cpp, renderer_d3d11.cpp, drawbgfx.cpp, chain.cpp,
chainentry.cpp, chainmanager.cpp with required generated headers/compile
defines. Use emitted object targets / fixed dry-run compilation flags,
read-only dependency inventory; do not run arbitrary extracted shell.
Fail if plan attempts full driver compile/link, unknown paths, external
commands or references CAP workspaces. Focused build <=15min with step
receipts and active_after=0. Existing generated project may support directed
submake target; determine exact spelling from actual generation, not
a speculative command. This is proposed, no exact current source cache or
BGFX native compiler command has been verified yet.

Phase C, **real two-driver isolated build**, only after A/B pass and the
parent's independent version-2 consumer is ready: same exact workspace,
bounded make -j4 approved plan above, one compile attempt <=2h, disk gate
rechecked and periodic bounded status/lease. Preserve incremental objects
and full source/build inventory for future iterations, no automatic retry/cold
fallback, source/old executable immutable. Exact built executable fingerprint,
tool/dependency closure, link confirmation and clean lease/receipt required.
Run -listxml/-listsource for mslug and pacman in private sandbox to prove
driver inclusion. Real gameplay in separate approved job/attended desktop;
stock fallback and input/audio are independently tested. No CAP source or
build changes; no launch/capture while compilation lane owns the worker.
