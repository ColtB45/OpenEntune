#pragma once

#include <functional>
#include <memory>
#include <mutex>

namespace openentune {

class AcuaInputService;

// Serializes libacua bootstrap/GOT repair across touch/key/mic threads.
extern std::mutex g_acuaBootstrapMutex;
// Apply the one-per-process libacua GOT repair (caller holds the bootstrap lock).
bool acuaGotfixApply(void *handle, unsigned base);

// Persistent ACUA touch + key service for the platform daemon.
// The touch listener owns the native touch takeover/restore lifecycle; the
// key listener is additive (physical HOME/APPS still reach the stock UI).
class AcuaInputService {
 public:
  using TouchCallback = std::function<void(int x, int y, int action)>;
  using KeyCallback = std::function<void(int bit)>;

  AcuaInputService();
  ~AcuaInputService();
  AcuaInputService(const AcuaInputService &) = delete;
  AcuaInputService &operator=(const AcuaInputService &) = delete;

  bool startKeys(KeyCallback callback);
  bool startTouch();
  void attachTouch(TouchCallback callback);
  void detachTouch();
  void stop();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace openentune
