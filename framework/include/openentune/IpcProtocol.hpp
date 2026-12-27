// Wire protocol between the OpenEntune platform daemon and projection apps.
//
// One AF_UNIX SOCK_STREAM connection per app.  Every frame is a fixed
// 16-byte header followed by a message-specific payload.  The protocol is
// intentionally native-endian and POD-only: both processes run on the same
// Entune 2.0 ARMv7 target.
#pragma once

#include <cstdint>

namespace openentune {
namespace ipc {

constexpr uint32_t kMagic = 0x4e45504fu;  // "OPEN"
constexpr uint32_t kVersion = 1;
constexpr uint32_t kMaxPayload = 2u * 1024u * 1024u;

enum MsgType : uint16_t {
  MsgHello = 1,
  MsgHelloAck = 2,
  MsgProjectionState = 10,
  MsgTouchAttach = 11,
  MsgTouchDetach = 12,
  MsgTouchEvent = 13,
  MsgTouchAck = 14,
  MsgFocusNative = 20,
  MsgFocusProjected = 21,
  MsgServerShutdown = 22,
  MsgVideoPacket = 30,
  MsgVideoDone = 31,
  MsgVideoCtrl = 32,
  MsgVideoCtrlDone = 33,
  MsgAudioData = 40,
  MsgAudioReset = 41,
  MsgMicOpen = 50,
  MsgMicOpenResponse = 51,
  MsgMicClose = 52,
  MsgMicData = 53,
  MsgParkedMode = 60,
};

enum VideoKind : uint32_t {
  VideoConfig = 0,
  VideoFrame = 1,
};

enum VideoCtrlKind : uint32_t {
  VideoCtrlShow = 0,
  VideoCtrlHide = 1,
  VideoCtrlTeardown = 2,
};

enum AudioStream : uint32_t {
  AudioStreamMedia = 0,
  AudioStreamGuidance = 1,
};

struct Header {
  uint32_t magic;
  uint16_t type;
  uint16_t flags;
  uint32_t length;
  uint32_t seq;
};

struct Hello {
  uint32_t version;
  uint32_t pid;
  char app[32];
};

struct ProjectionState {
  uint32_t active;
};

struct TouchEvent {
  int32_t x;
  int32_t y;
  int32_t action;  // 0 down, 1 up, 2 move
};

struct TouchAck {
  uint32_t seq;
};

struct VideoPacket {
  uint32_t id;
  uint32_t kind;  // VideoKind
  uint64_t timestamp;
};

struct VideoCtrl {
  uint32_t kind;  // VideoCtrlKind
};

struct VideoDone {
  uint32_t id;
};

struct AudioData {
  uint32_t stream;
  uint32_t rate;
  uint32_t channels;
};

struct AudioReset {
  uint32_t stream;
};

struct MicOpenResponse {
  int32_t status;
};

struct ParkedMode {
  uint32_t enabled;
};

}  // namespace ipc
}  // namespace openentune
