#pragma once

#include <string>

#include "openentune/Platform.hpp"

namespace openentune {

// Foreground application contract.  An app owns its protocol/session state
// while platform video, audio, input, filesystem, and network services stay
// shared with other apps.
class App {
public:
    virtual ~App() = default;
    virtual const char* id() const = 0;        // e.g. "android-auto"
    virtual const char* display_name() const = 0;
    virtual bool start(Platform& platform) = 0;
    virtual void stop() = 0;
    virtual bool isRunning() const = 0;
};

}  // namespace openentune
