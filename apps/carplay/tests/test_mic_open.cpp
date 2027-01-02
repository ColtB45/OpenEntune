/* Host test: PlatformClient's microphone requests against a scripted daemon on
 * a real socket.  Like openentuned it handles one message after the other, and
 * answers MsgMicOpen with the request's seq once the microphone is on.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

#include "openentune/IpcProtocol.hpp"
#include "openentune/PlatformClient.hpp"

using namespace openentune::ipc;
using openentune::PlatformClient;

namespace {

int g_failures;

void check(bool ok, const char *what) {
  if (!ok) ++g_failures;
  printf("  %s %s\n", ok ? "ok   " : "FAIL ", what);
}

void sleepMs(int ms) {
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

struct Open {
  int ms;      /* how long the microphone takes to start */
  int status;  /* 0 on, 1 failed, -1 the daemon dies instead */
};

class Daemon {
 public:
  explicit Daemon(std::deque<Open> script) : script_(std::move(script)) {
    path_ = "/tmp/oe-mic-" + std::to_string(getpid()) + ".sock";
    unlink(path_.c_str());
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    snprintf(a.sun_path, sizeof(a.sun_path), "%s", path_.c_str());
    listen_ = socket(AF_UNIX, SOCK_STREAM, 0);
    if (bind(listen_, (sockaddr *)&a, sizeof(a)) != 0 ||
        listen(listen_, 1) != 0) {
      perror("socket");
      exit(1);
    }
    setenv("OPENENTUNE_SOCKET", path_.c_str(), 1);
    thread_ = std::thread([this]() { serve(); });
  }
  ~Daemon() {
    thread_.join();
    close(listen_);
    unlink(path_.c_str());
  }

  std::atomic<bool> micOn{false};
  std::atomic<int> opens{0};
  std::atomic<int> closes{0};
  std::atomic<bool> badFrame{false};

 private:
  void send(int c, uint16_t type, uint32_t seq, const void *p, uint32_t n) {
    Header h{kMagic, type, 0, n, seq};
    std::string out((const char *)&h, sizeof(h));
    out.append((const char *)p, n);
    (void)!::send(c, out.data(), out.size(), MSG_NOSIGNAL);
  }

  void serve() {
    const int c = accept(listen_, nullptr, nullptr);
    Header h;
    while (recv(c, &h, sizeof(h), MSG_WAITALL) == (ssize_t)sizeof(h)) {
      std::string body(h.length, 0);
      if (h.length && recv(c, &body[0], h.length, MSG_WAITALL) <= 0) break;
      if (h.type == MsgHello) send(c, MsgHelloAck, h.seq, "", 0);
      if (h.type == MsgMicOpen) {
        if (h.length != 0 || h.magic != kMagic) badFrame = true;
        Open o{0, 0};
        if (!script_.empty()) {
          o = script_.front();
          script_.pop_front();
        }
        ++opens;
        micOn = false; /* MicCapture::start() stops first */
        sleepMs(o.ms);
        if (o.status < 0) break;
        micOn = o.status == 0;
        MicOpenResponse resp{o.status};
        send(c, MsgMicOpenResponse, h.seq, &resp, sizeof(resp));
        if (micOn) send(c, MsgMicData, 0, "pcm!", 4);
      }
      if (h.type == MsgMicClose) {
        if (h.length != 0) badFrame = true;
        ++closes;
        micOn = false;
      }
    }
    micOn = false;
    close(c);
  }

  std::string path_;
  int listen_ = -1;
  std::deque<Open> script_;
  std::thread thread_;
};

struct Rig {
  explicit Rig(std::deque<Open> script) : daemon(std::move(script)) {
    client.setMicCallback([this](const uint8_t *, size_t) { ++pcm; });
    if (!client.connect("mic-test", 2000)) check(false, "connects");
  }
  ~Rig() { client.close(); }
  std::atomic<int> pcm{0};
  Daemon daemon;
  PlatformClient client;
};

}  // namespace

int main() {
  setvbuf(stdout, nullptr, _IOLBF, 0);
  puts("normal open and close");
  {
    Rig r({{20, 0}});
    check(r.client.micOpen(1000) == 0, "opens");
    sleepMs(50);
    check(r.daemon.micOn && r.pcm == 1, "microphone on, sound arrives");
    r.client.micClose();
    sleepMs(50);
    check(!r.daemon.micOn && r.daemon.closes == 1, "off after one close");
    check(!r.daemon.badFrame, "request frames unchanged");
  }
  puts("refused open");
  {
    Rig r({{20, 1}, {20, 0}});
    check(r.client.micOpen(1000) == 1, "reports the daemon's status");
    check(r.client.micOpen(1000) == 0, "the next one opens");
  }
  puts("late failure, then an open that works");
  {
    Rig r({{400, 1}, {200, 0}});
    check(r.client.micOpen(150) == -1, "first times out");
    check(r.client.micOpen(2000) == 0, "second gets its own answer");
    check(r.daemon.micOn, "microphone on");
  }
  puts("late success, then an open that fails");
  {
    Rig r({{400, 0}, {200, 1}});
    check(r.client.micOpen(150) == -1, "first times out");
    check(r.client.micOpen(2000) == 1, "second gets its own answer");
    check(!r.daemon.micOn, "microphone off");
  }
  puts("close while the open is under way");
  {
    Rig r({{300, 0}});
    int status = -2;
    std::thread t([&]() { status = r.client.micOpen(2000); });
    sleepMs(100);
    r.client.micClose();
    t.join();
    sleepMs(100);
    check(status == 0 && !r.daemon.micOn, "off in the end");
  }
  puts("daemon gone during an open");
  {
    Rig r({{200, -1}});
    const auto t0 = std::chrono::steady_clock::now();
    check(r.client.micOpen(3000) == -1, "fails");
    check(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(2),
          "without waiting for the timeout");
    check(r.client.micOpen(3000) == -1, "the next one fails too");
  }
  printf("%s\n", g_failures ? "FAILED" : "microphone open: all passed");
  return g_failures != 0;
}
