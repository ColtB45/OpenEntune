// SPDX-License-Identifier: GPL-3.0-only
// Host regression for a slow IPC writer during audio stream teardown.
#include "openentune/PlatformClient.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

using namespace openentune::ipc;
using openentune::PlatformClient;

static void check(bool ok, const char *what) {
  if (!ok) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    std::exit(1);
  }
}

// Hold one video frame after dequeue so subsequent enqueues cannot race the
// writer. All bytes still travel over the real client socket.
static std::promise<void> paused, resume;
static std::atomic<bool> hold{false};
extern "C" ssize_t __real_send(int, const void *, size_t, int);
extern "C" ssize_t __wrap_send(int fd, const void *data, size_t n, int flags) {
  if (hold.exchange(false)) {
    paused.set_value();
    resume.get_future().wait();
  }
  return __real_send(fd, data, n, flags);
}

static Header readFrame(int fd, std::vector<uint8_t> &data) {
  Header h{};
  check(recv(fd, &h, sizeof(h), MSG_WAITALL) == sizeof(h), "read header");
  check(h.magic == kMagic && h.length <= kMaxPayload, "valid header");
  data.resize(h.length);
  if (h.length)
    check(recv(fd, data.data(), h.length, MSG_WAITALL) == (ssize_t)h.length,
          "read payload");
  return h;
}

static bool trial(uint32_t stream, bool restart) {
  paused = std::promise<void>();
  resume = std::promise<void>();
  const uint32_t other = stream == AudioStreamMedia ? AudioStreamGuidance
                                                    : AudioStreamMedia;
  char dir[] = "/tmp/oe-reset-XXXXXX";
  check(mkdtemp(dir) != nullptr, "temporary directory");
  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/ipc", dir);
  int listener = socket(AF_UNIX, SOCK_STREAM, 0);
  check(listener >= 0 && bind(listener, (sockaddr *)&addr, sizeof(addr)) == 0 &&
        listen(listener, 1) == 0, "listen");
  setenv("OPENENTUNE_SOCKET", addr.sun_path, 1);
  PlatformClient client;
  auto connecting = std::async(std::launch::async, [&] {
    return client.connect("audio-reset-test", 1000);
  });
  int fd = accept(listener, nullptr, nullptr);
  check(fd >= 0, "accept");
  close(listener);
  unlink(addr.sun_path);
  rmdir(dir);
  std::vector<uint8_t> data;
  auto hello = readFrame(fd, data);
  check(hello.type == MsgHello, "hello");
  Header ack{kMagic, MsgHelloAck, 0, 0, hello.seq};
  check(send(fd, &ack, sizeof(ack), 0) == sizeof(ack) && connecting.get(), "connect");

  auto audio = [&](uint32_t stream, uint8_t marker, size_t bytes) {
    std::vector<uint8_t> pcm(bytes, marker);
    client.sendAudio(stream, 48000, 2, pcm.data(), pcm.size());
  };
  hold.store(true);
  client.sendVideoPacket(VideoFrame, 1, nullptr, 0);
  paused.get_future().wait();
  audio(stream, 1, 240 * 1024);
  audio(other, 2, 4);
  client.sendVideoPacket(VideoFrame, 2, nullptr, 0);
  audio(stream, 3, 240 * 1024);
  client.resetAudio(stream);
  // Would exceed the audio queue budget if the discarded bytes still counted.
  if (restart) audio(stream, 4, 64 * 1024);
  client.sendVideoPacket(VideoFrame, 3, nullptr, 0);
  resume.set_value();

  std::string events;
  for (;;) {
    auto h = readFrame(fd, data);
    if (h.type == MsgVideoPacket) {
      VideoPacket v{};
      check(data.size() == sizeof(v), "video length");
      memcpy(&v, data.data(), sizeof(v));
      events += "video" + std::to_string(v.timestamp) + " ";
      if (v.timestamp == 3) break;
    } else if (h.type == MsgAudioReset) {
      AudioReset reset{};
      check(data.size() == sizeof(reset), "reset length");
      memcpy(&reset, data.data(), sizeof(reset));
      check(reset.stream == stream, "reset stream");
      events += "reset ";
    } else {
      check(h.type == MsgAudioData && data.size() > sizeof(AudioData), "PCM");
      AudioData hdr{};
      memcpy(&hdr, data.data(), sizeof(hdr));
      const int marker = data[sizeof(hdr)];
      check(hdr.stream == (marker == 2 ? other : stream), "audio stream");
      events += "pcm" + std::to_string(marker) + " ";
    }
  }
  client.close();
  close(fd);
  const std::string expected = restart
      ? "video1 reset pcm2 video2 pcm4 video3 "
      : "video1 reset pcm2 video2 video3 ";
  std::printf("%s reset, restart=%d: %s%s\n",
              stream == AudioStreamMedia ? "media" : "guidance", restart,
              events.c_str(), events == expected ? "OK" : "FAIL");
  return events == expected;
}

int main() {
  alarm(10);
  bool ok = true;
  for (auto stream : {AudioStreamMedia, AudioStreamGuidance}) {
    ok &= trial(stream, false);
    ok &= trial(stream, true);
  }
  return ok ? 0 : 1;
}
