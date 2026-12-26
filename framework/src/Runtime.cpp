#include "openentune/Runtime.hpp"

namespace openentune {

Runtime::~Runtime() {
    stop();
}

void Runtime::addService(std::unique_ptr<Service> service) {
    if (service) {
        services_.push_back(std::move(service));
    }
}

void Runtime::addApp(std::unique_ptr<App> app) {
    if (app) {
        apps_.push_back(std::move(app));
    }
}

bool Runtime::start(Platform& platform) {
    if (running_) {
        return true;
    }
    lastError_.clear();

    for (auto& service : services_) {
        if (!service->start(platform)) {
            lastError_ = std::string("service failed to start: ") +
                         service->name();
            for (auto it = services_.rbegin(); it != services_.rend(); ++it) {
                if (*it == service) {
                    break;
                }
                (*it)->stop();
            }
            return false;
        }
    }

    for (auto& app : apps_) {
        if (!app->start(platform)) {
            lastError_ = std::string("app failed to start: ") + app->id();
            stop();
            return false;
        }
    }

    running_ = true;
    return true;
}

void Runtime::stop() {
    if (!running_) {
        return;
    }
    for (auto it = apps_.rbegin(); it != apps_.rend(); ++it) {
        (*it)->stop();
    }
    for (auto it = services_.rbegin(); it != services_.rend(); ++it) {
        (*it)->stop();
    }
    running_ = false;
}

void Runtime::requestNativeFocus() {
    // Focus switching is currently implemented by the Android Auto app's
    // session (single HOME).  A future shared focus service will fan this
    // out to all focus-aware apps.
}

void Runtime::requestProjectedFocus() {
    // See requestNativeFocus().
}

}  // namespace openentune
