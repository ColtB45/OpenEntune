#pragma once

#include <string>
#include <vector>

#include "openentune/Platform.hpp"

namespace openentune {

// A long-lived platform or app service.  Services are started once after the
// platform is initialized and stopped in reverse order during shutdown.
class Service {
public:
    virtual ~Service() = default;
    virtual const char* name() const = 0;
    virtual bool start(Platform& platform) {
        (void)platform;
        return true;
    }
    virtual void stop() {}
};

}  // namespace openentune
