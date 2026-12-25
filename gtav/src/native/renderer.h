// gtav - native renderer front end (Plume, Vulkan first).
//
// --gtav_native=off|shadow. In shadow mode the D3D hooks keep calling through, so the emulated
// renderer still drives the game window; the native renderer replays each guest frame into a
// second window for side-by-side comparison. Guest threads only record into a frame packet;
// a dedicated render thread owns every Plume object.

#pragma once

#include <atomic>
#include <cstdint>

namespace gtav::native {

// Character portraits are shown with a clear background instead of the black one they are packed with (the crew wheel
// sets it while it is open; the game's own menus keep the packed picture).
inline std::atomic<bool> g_clear_portraits{false};

// True when the native renderer is enabled (any mode other than off).
bool Active();

// Widescreen (--gtav_widescreen): the aspect ratio the game was given at start (its 16:9 constant
// patched to the screen's), which the picture then fills; 16/9 when off.
float WidescreenAspect();
void SetWidescreenAspect(float aspect);

struct FramePacket;

// Hands a finished guest frame to the render thread (never blocks; drops frames when behind).
void Submit(FramePacket&& frame);
// Guest Swap of frame_index (before its PM4 swap packet is written): the command processor's
// matching swap waits until the renderer recorded that frame (--gtav_native=on).
void NoteGuestSwap(uint64_t frame_index);

// An emptied packet whose buffers kept their capacity (a fresh one when none was returned yet):
// the capture side reuses packets instead of regrowing a multi-MB arena every frame.
FramePacket TakeSpare();

// Writes the last frames kept by --gtav_native_replay to logs/replay (F8 or `; phones: a four-finger tap).
void RequestReplay();

// Capture bundle (a four-finger tap, ` on a keyboard): logs/capture/<frame>/
// with the frame as shown (the window's whole picture, also without MetalFX upscaling), the
// game's frame, info.txt (position, camera, sizes, settings), the replay of the frames before and
// a frame dump of the next one.
void RequestCapture();
// The player's position, heading (degrees) and input context, from the game thread (pc_controls):
// captures and logs/track.csv.
void SetPlayerPose(float x, float y, float z, float heading, int context);
// Debug (snapdump): a frame dump starting at this guest frame (gtav_native_dump_frames frames).
void DumpFromGuestFrame(uint64_t frame);
// Debug (dumpmix): a dump of the next frames in which the game packs a 16_16_16_16 picture into DXT1 blocks (skin mixes).
extern std::atomic<int> g_dump_mixes;
// Debug (shots): a screenshot of each of the next frames (into the shot folder).
void ShotBurst(int frames);

}  // namespace gtav::native
