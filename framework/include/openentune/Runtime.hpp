#pragma once

#include <memory>
#include <string>
#include <vector>

#include "openentune/App.hpp"
#include "openentune/Platform.hpp"
#include "openentune/Service.hpp"

namespace openentune {

// Minimal process runtime: owns registered services and apps and enforces a
// deterministic start/stop order.  Platform-specific launchers construct the
// concrete Platform implementation and register the desired apps.
class Runtime {
public:
    Runtime() = default;
    ~Runtime();

    void addService(std::unique_ptr<Service> service);
    void addApp(std::unique_ptr<App> app);

    bool start(Platform& platform);
    void stop();

    bool running() const { return running_; }
    const std::string& lastError() const { return lastError_; }

    // Ask the active app to yield/reclaim the display.  Apps that support
    // native/projected focus switching should override this via a future
    // focus-aware service extension; the runtime treats it as advisory.
    void requestNativeFocus();
    void requestProjectedFocus();

private:
    std::vector<std::unique_ptr<Service>> services_;
    std::vector<std::unique_ptr<App>> apps_;
    bool running_ = false;
    std::string lastError_;
};

}  // namespace openentune
