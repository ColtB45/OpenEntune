#include "openentune/PlatformClient.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <signal.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace openentune {

using namespace ipc;

namespace {

bool writeAll(int fd, const uint8_t *data, size_t len) {
  size_t off = 0;
  while (off < len) {
    ssize_t n = ::send(fd, data + off, len - off, 0);
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      return false;
    }
    if (n == 0) {
      return false;
    }
    off += (size_t)n;
  }
  return true;
}

bool readAll(int fd, uint8_t *data, size_t len) {
  size_t off = 0;
  while (off < len) {
    ssize_t n = ::recv(fd, data + off, len - off, 0);
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      return false;
    }
    if (n == 0) {
      return false;
    }
    off += (size_t)n;
  }
  return true;
}

template <typename T>
std::vector<uint8_t> podBytes(const T &v) {
  std::vector<uint8_t> out(sizeof(T));
  memcpy(out.data(), &v, sizeof(T));
  return out;
}

}  // namespace

PlatformClient::PlatformClient() = default;
PlatformClient::~PlatformClient() { close(); }

bool PlatformClient::connect(const char *appId, int timeoutMs) {
  close();
  signal(SIGPIPE, SIG_IGN);

  const char *env = getenv("OPENENTUNE_SOCKET");
  const char *path = (env != nullptr && *env != '\0')
                         ? env
                         : "/tmp/openentune-platform.sock";

  auto deadline = std::chrono::steady_clock::now() +
                  std::chrono::milliseconds(timeoutMs);
  int fd = -1;
  for (;;) {
    fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
      return false;
    }
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);
    if (::connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0) {
      break;
    }
    ::close(fd);
    fd = -1;
    if (std::chrono::steady_clock::now() >= deadline) {
      fprintf(stderr, "[%s] platform: cannot connect to %s\n",
              appId != nullptr && *appId != '\0' ? appId : "openentune", path);
      return false;
    }
    usleep(100000);
  }

  fd_ = fd;
  connected_.store(true);
  quit_.store(false);
  helloAcked_ = false;
  parkedMode_.store(false);
  {
    std::lock_guard<std::mutex> lock(waitMutex_);
    ackSeqs_.clear();
    ctrlSeqs_.clear();
    micReplies_.clear();
  }
  {
    std::lock_guard<std::mutex> lock(outMutex_);
    outQueue_.clear();
    outBytes_ = 0;
  }

  writer_ = std::thread([this]() { writerLoop(); });
  reader_ = std::thread([this]() { readerLoop(); });

  Hello hello;
  memset(&hello, 0, sizeof(hello));
  hello.version = kVersion;
  hello.pid = (uint32_t)getpid();
  if (appId != nullptr) {
    snprintf(hello.app, sizeof(hello.app), "%s", appId);
  }
  uint32_t seq = nextSeq_.fetch_add(1);
  enqueue(MsgHello, seq, podBytes(hello));

  std::unique_lock<std::mutex> lock(waitMutex_);
  waitCv_.wait_for(lock, std::chrono::milliseconds(1500),
                   [this]() { return helloAcked_ || !connected_.load(); });
  if (!helloAcked_ || !connected_.load()) {
    lock.unlock();
    close();
    return false;
  }
  return true;
}

void PlatformClient::close() {
  bool wasConnected = connected_.exchange(false);
  if (fd_ >= 0) {
    ::shutdown(fd_, SHUT_RDWR);
    ::close(fd_);
    fd_ = -1;
  }
  quit_.store(true);
  outCv_.notify_all();
  waitCv_.notify_all();
  if (writer_.joinable()) {
    writer_.join();
  }
  if (reader_.joinable()) {
    reader_.join();
  }
  if (wasConnected) {
    std::lock_guard<std::mutex> lock(outMutex_);
    outQueue_.clear();
    outBytes_ = 0;
  }
}

void PlatformClient::markDisconnected() {
  bool was = connected_.exchange(false);
  quit_.store(true);
  if (fd_ >= 0) {
    int fd = fd_;
    fd_ = -1;
    ::shutdown(fd, SHUT_RDWR);
    ::close(fd);
  }
  outCv_.notify_all();
  waitCv_.notify_all();
  if (was) {
    DisconnectCallback cb;
    {
      std::lock_guard<std::mutex> lock(cbMutex_);
      cb = disconnectCb_;
    }
    if (cb) {
      cb();
    }
  }
}

void PlatformClient::setTouchCallback(TouchCallback cb) {
  std::lock_guard<std::mutex> lock(cbMutex_);
  touchCb_ = std::move(cb);
}
void PlatformClient::setFocusCallback(FocusCallback cb) {
  std::lock_guard<std::mutex> lock(cbMutex_);
  focusCb_ = std::move(cb);
}
void PlatformClient::setVideoDoneCallback(VideoDoneCallback cb) {
  std::lock_guard<std::mutex> lock(cbMutex_);
  videoDoneCb_ = std::move(cb);
}
void PlatformClient::setMicCallback(MicDataCallback cb) {
  std::lock_guard<std::mutex> lock(cbMutex_);
  micCb_ = std::move(cb);
}
void PlatformClient::setParkedModeCallback(ParkedModeCallback cb) {
  std::lock_guard<std::mutex> lock(cbMutex_);
  parkedModeCb_ = std::move(cb);
}
void PlatformClient::setDisconnectCallback(DisconnectCallback cb) {
  std::lock_guard<std::mutex> lock(cbMutex_);
  disconnectCb_ = std::move(cb);
}

void PlatformClient::enqueue(uint16_t type, uint32_t seq,
                             std::vector<uint8_t> payload, bool droppable) {
  if (!connected_.load() || quit_.load()) {
    return;
  }
  std::lock_guard<std::mutex> lock(outMutex_);
  // Resets take priority over bulk frames. An older queued packet for
  // this stream would otherwise reopen the PCM output after the reset.
  if (type == MsgAudioReset && payload.size() == sizeof(AudioReset)) {
    AudioReset reset;
    memcpy(&reset, payload.data(), sizeof(reset));
    auto stale = [this, reset](const OutFrame &queued) {
      if (queued.type != MsgAudioData || queued.payload.size() < sizeof(AudioData))
        return false;
      AudioData audio;
      memcpy(&audio, queued.payload.data(), sizeof(audio));
      if (audio.stream != reset.stream) return false;
      outBytes_ -= queued.payload.size();
      return true;
    };
    outQueue_.erase(std::remove_if(outQueue_.begin(), outQueue_.end(), stale),
                    outQueue_.end());
  }
  if (droppable && outBytes_ + payload.size() > kMaxAudioQueueBytes) {
    return;
  }
  outBytes_ += payload.size();
  OutFrame frame{type, seq, std::move(payload), droppable};
  const bool bulk = (type == MsgVideoPacket || type == MsgAudioData);
  if (bulk) {
    outQueue_.push_back(std::move(frame));
  } else {
    /* Keep touch/focus/control traffic ahead of queued media so single HOME
     * and projector-mode transitions are not delayed by video packets. */
    auto it = outQueue_.begin();
    while (it != outQueue_.end() && it->type != MsgVideoPacket &&
           it->type != MsgAudioData) {
      ++it;
    }
    outQueue_.insert(it, std::move(frame));
  }
  outCv_.notify_one();
}

bool PlatformClient::sendRaw(uint16_t type, uint32_t seq, const void *data,
                             size_t length, bool droppable) {
  std::vector<uint8_t> payload;
  if (length > 0) {
    payload.resize(length);
    if (data != nullptr) {
      memcpy(payload.data(), data, length);
    }
  }
  if (!connected_.load() || quit_.load()) {
    return false;
  }
  enqueue(type, seq, std::move(payload), droppable);
  return true;
}

void PlatformClient::writerLoop() {
  for (;;) {
    OutFrame frame;
    {
      std::unique_lock<std::mutex> lock(outMutex_);
      outCv_.wait(lock, [this]() { return quit_.load() || !outQueue_.empty(); });
      if (quit_.load()) {
        break;
      }
      frame = std::move(outQueue_.front());
      outQueue_.pop_front();
      outBytes_ -= frame.payload.size();
    }
    if (!connected_.load()) {
      continue;
    }
    Header h;
    h.magic = kMagic;
    h.type = frame.type;
    h.flags = 0;
    h.length = (uint32_t)frame.payload.size();
    h.seq = frame.seq;
    int fd = fd_;
    if (fd < 0 || !writeAll(fd, (const uint8_t *)&h, sizeof(h)) ||
        (!frame.payload.empty() &&
         !writeAll(fd, frame.payload.data(), frame.payload.size()))) {
      markDisconnected();
      break;
    }
  }
}

void PlatformClient::readerLoop() {
  for (;;) {
    if (quit_.load()) {
      break;
    }
    int fd = fd_;
    if (fd < 0) {
      break;
    }
    Header h;
    if (!readAll(fd, (uint8_t *)&h, sizeof(h))) {
      markDisconnected();
      break;
    }
    if (h.magic != kMagic || h.length > kMaxPayload) {
      markDisconnected();
      break;
    }
    std::vector<uint8_t> payload(h.length);
    if (h.length > 0 && !readAll(fd, payload.data(), h.length)) {
      markDisconnected();
      break;
    }
    handleFrame(h.type, h.seq, payload.data(), h.length);
  }
}

void PlatformClient::handleFrame(uint16_t type, uint32_t seq,
                                 const uint8_t *data, uint32_t length) {
  switch (type) {
    case MsgHelloAck: {
      std::lock_guard<std::mutex> lock(waitMutex_);
      helloAcked_ = true;
      waitCv_.notify_all();
      break;
    }
    case MsgTouchEvent: {
      if (length < sizeof(TouchEvent)) break;
      TouchEvent ev;
      memcpy(&ev, data, sizeof(ev));
      TouchCallback cb;
      {
        std::lock_guard<std::mutex> lock(cbMutex_);
        cb = touchCb_;
      }
      if (cb) cb(ev.x, ev.y, ev.action);
      break;
    }
    case MsgFocusNative:
    case MsgFocusProjected: {
      FocusCallback cb;
      {
        std::lock_guard<std::mutex> lock(cbMutex_);
        cb = focusCb_;
      }
      if (cb) cb(type == MsgFocusProjected);
      break;
    }
    case MsgVideoDone: {
      if (length < sizeof(VideoDone)) break;
      VideoDone done;
      memcpy(&done, data, sizeof(done));
      VideoDoneCallback cb;
      {
        std::lock_guard<std::mutex> lock(cbMutex_);
        cb = videoDoneCb_;
      }
      if (cb) cb(done.id);
      break;
    }
    case MsgVideoCtrlDone: {
      if (length < sizeof(VideoDone)) break;
      VideoDone done;
      memcpy(&done, data, sizeof(done));
      std::lock_guard<std::mutex> lock(waitMutex_);
      ctrlSeqs_.insert(done.id);
      waitCv_.notify_all();
      break;
    }
    case MsgTouchAck: {
      if (length < sizeof(TouchAck)) break;
      TouchAck ack;
      memcpy(&ack, data, sizeof(ack));
      std::lock_guard<std::mutex> lock(waitMutex_);
      ackSeqs_.insert(ack.seq);
      waitCv_.notify_all();
      break;
    }
    case MsgMicOpenResponse: {
      if (length < sizeof(MicOpenResponse)) break;
      MicOpenResponse resp;
      memcpy(&resp, data, sizeof(resp));
      std::lock_guard<std::mutex> lock(waitMutex_);
      auto pending = micReplies_.find(seq);
      if (pending == micReplies_.end() || pending->second.ready) break;
      pending->second.status = resp.status;
      pending->second.ready = true;
      waitCv_.notify_all();
      break;
    }
    case MsgMicData: {
      MicDataCallback cb;
      {
        std::lock_guard<std::mutex> lock(cbMutex_);
        cb = micCb_;
      }
      if (cb && length > 0) cb(data, length);
      break;
    }
    case MsgParkedMode: {
      if (length < sizeof(ParkedMode)) break;
      ParkedMode setting;
      memcpy(&setting, data, sizeof(setting));
      const bool enabled = setting.enabled != 0;
      parkedMode_.store(enabled);
      ParkedModeCallback cb;
      {
        std::lock_guard<std::mutex> lock(cbMutex_);
        cb = parkedModeCb_;
      }
      if (cb) cb(enabled);
      break;
    }
    case MsgServerShutdown: {
      markDisconnected();
      break;
    }
    default:
      (void)seq;
      break;
  }
}

bool PlatformClient::waitAck(uint32_t seq, int timeoutMs) {
  std::unique_lock<std::mutex> lock(waitMutex_);
  bool ok = waitCv_.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                             [this, seq]() {
                               return ackSeqs_.count(seq) != 0 ||
                                      !connected_.load();
                             });
  ackSeqs_.erase(seq);
  return ok && connected_.load();
}

uint32_t PlatformClient::sendVideoPacket(uint32_t kind, uint64_t timestamp,
                                         const uint8_t *data, size_t size) {
  if (!connected_.load()) {
    return 0;
  }
  uint32_t id = nextVideoId_.fetch_add(1);
  VideoPacket pkt;
  pkt.id = id;
  pkt.kind = kind;
  pkt.timestamp = timestamp;
  std::vector<uint8_t> payload(sizeof(pkt) + size);
  memcpy(payload.data(), &pkt, sizeof(pkt));
  if (size > 0 && data != nullptr) {
    memcpy(payload.data() + sizeof(pkt), data, size);
  }
  enqueue(MsgVideoPacket, 0, std::move(payload), false);
  return id;
}

uint32_t PlatformClient::videoControl(uint32_t kind) {
  uint32_t seq = nextSeq_.fetch_add(1);
  VideoCtrl ctrl;
  ctrl.kind = kind;
  if (!sendRaw(MsgVideoCtrl, seq, &ctrl, sizeof(ctrl))) {
    return 0;
  }
  return seq;
}

bool PlatformClient::waitVideoControl(uint32_t seq, int timeoutMs) {
  if (seq == 0) return false;
  std::unique_lock<std::mutex> lock(waitMutex_);
  bool ok = waitCv_.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                             [this, seq]() {
                               return ctrlSeqs_.count(seq) != 0 ||
                                      !connected_.load();
                             });
  ctrlSeqs_.erase(seq);
  return ok && connected_.load();
}

void PlatformClient::sendProjectionState(bool active) {
  ProjectionState st;
  st.active = active ? 1 : 0;
  sendRaw(MsgProjectionState, 0, &st, sizeof(st));
}

uint32_t PlatformClient::touchAttach(bool wait, int timeoutMs) {
  uint32_t seq = wait ? nextSeq_.fetch_add(1) : 0;
  if (!sendRaw(MsgTouchAttach, seq, nullptr, 0)) {
    return 0;
  }
  if (wait) {
    waitAck(seq, timeoutMs);
  }
  return seq;
}

bool PlatformClient::touchDetach(int timeoutMs) {
  uint32_t seq = nextSeq_.fetch_add(1);
  if (!sendRaw(MsgTouchDetach, seq, nullptr, 0)) {
    return false;
  }
  return waitAck(seq, timeoutMs);
}

void PlatformClient::resetAudio(uint32_t stream) {
  AudioReset hdr{stream};
  sendRaw(MsgAudioReset, 0, &hdr, sizeof(hdr));
}

void PlatformClient::sendAudio(uint32_t stream, uint32_t rate,
                               uint32_t channels, const uint8_t *data,
                               size_t size) {
  if (data == nullptr || size == 0) {
    return;
  }
  AudioData hdr;
  hdr.stream = stream;
  hdr.rate = rate;
  hdr.channels = channels;
  std::vector<uint8_t> payload(sizeof(hdr) + size);
  memcpy(payload.data(), &hdr, sizeof(hdr));
  memcpy(payload.data() + sizeof(hdr), data, size);
  enqueue(MsgAudioData, 0, std::move(payload), true);
}

int PlatformClient::micOpen(int timeoutMs) {
  uint32_t seq = nextSeq_.fetch_add(1);
  // Register before sending. A response can arrive before sendRaw returns.
  {
    std::lock_guard<std::mutex> lock(waitMutex_);
    if (!micReplies_.emplace(seq, MicReply{}).second) return -1;
  }
  bool sent = sendRaw(MsgMicOpen, seq, nullptr, 0);
  std::unique_lock<std::mutex> lock(waitMutex_);
  if (sent) {
    waitCv_.wait_for(lock, std::chrono::milliseconds(timeoutMs), [this, seq]() {
      auto it = micReplies_.find(seq);
      return it == micReplies_.end() || it->second.ready || !connected_.load();
    });
  }
  auto it = micReplies_.find(seq);
  if (it == micReplies_.end()) return -1;
  int status = sent && connected_.load() && it->second.ready ? it->second.status : -1;
  micReplies_.erase(it);
  return status;
}

void PlatformClient::micClose() { sendRaw(MsgMicClose, 0, nullptr, 0); }

}  // namespace openentune
