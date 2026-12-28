// OpenEntune platform service contracts.
//
// These interfaces describe the shared target services that apps use instead
// of talking to Entune/QNX facilities directly.  The Entune 2.0 implementation
// lives under targets/entune-2.0/ and is currently exercised by the Android
// Auto app; new apps should program against this header.
#pragma once

#include <cstddef>
#include <cstdint>

namespace openentune {

struct PlatformInfo {
    const char* target_id;      // e.g. "entune-2.0"
    const char* os;             // e.g. "QNX Neutrino 6.5.0 SP1"
    const char* cpu;            // e.g. "TI DRA74x (2x Cortex-A15 + NEON)"
    int display_width;          // 800 on Entune 2.0
    int display_height;         // 480 on Entune 2.0
    int audio_card;             // default playback card (1 on Entune 2.0)
    int audio_device;           // default playback device (1 on Entune 2.0)
};

enum class LogLevel {
    Error,
    Warn,
    Info,
    Debug,
};

class Logger {
public:
    virtual ~Logger() = default;
    virtual void log(LogLevel level, const char* tag, const char* message) = 0;
};

class VideoOutput {
public:
    virtual ~VideoOutput() = default;

    // Open a fullscreen overlay on the target display.  Implementations are
    // expected to be lazy: failure to open the display must not prevent an
    // app's protocol/control side from running.
    virtual bool open(int width, int height, int zorder) = 0;
    virtual void close() = 0;
    virtual bool postFrame(const std::uint8_t* pixels, int width, int height,
                           int stride) = 0;
    virtual void setVisible(bool visible) = 0;
};

// Interleaved signed 16-bit little-endian PCM.
class AudioOutput {
public:
    virtual ~AudioOutput() = default;
    virtual bool open(int card, int device, unsigned sample_rate,
                      unsigned channels) = 0;
    virtual void close() = 0;
    virtual std::size_t write(const std::int16_t* samples,
                              std::size_t frame_count) = 0;
};

// Capture path for microphones/voice input.  Implementations must keep
// full-band media (48 kHz stereo) off HFP/VoiceTransfer-style 8 kHz paths.
class AudioInput {
public:
    virtual ~AudioInput() = default;
    virtual bool open(unsigned sample_rate, unsigned channels) = 0;
    virtual void close() = 0;
    virtual std::size_t read(std::int16_t* samples,
                             std::size_t max_frames) = 0;
};

enum class TouchAction {
    Down = 0,
    Up = 1,
    Move = 2,
};

struct TouchEvent {
    int x;
    int y;
    TouchAction action;
};

enum class KeyCode {
    SeekUp,
    Phone,
    Audio,
    Eject,
    PowerPress,
    TrackDown,
    TunePress,
    Home,
    Apps,
};

enum class KeyAction {
    Down,
    Up,
};

class InputSource {
public:
    virtual ~InputSource() = default;
    virtual bool start() = 0;
    virtual void stop() = 0;
    virtual void setTouchHandler(
        void (*handler)(void* context, const TouchEvent& event),
        void* context) = 0;
    virtual void setKeyHandler(
        void (*handler)(void* context, KeyCode key, KeyAction action),
        void* context) = 0;
};

class FileSystem {
public:
    virtual ~FileSystem() = default;
    virtual bool exists(const char* path) = 0;
    virtual const char* persistent_payload_dir() const = 0;  // /fs/sd0/p6/openentune
    virtual const char* staging_dir() const = 0;             // /map
};

class Network {
public:
    virtual ~Network() = default;
    virtual bool start_ssh_bridge() = 0;  // optional diagnostics transport
};

class Platform {
public:
    virtual ~Platform() = default;
    virtual PlatformInfo info() const = 0;
    virtual Logger& logger() = 0;
    virtual VideoOutput* video() = 0;
    virtual AudioOutput* audio_output() = 0;
    virtual AudioInput* audio_input() = 0;
    virtual InputSource* input() = 0;
    virtual FileSystem* filesystem() = 0;
    virtual Network* network() = 0;
};

}  // namespace openentune
