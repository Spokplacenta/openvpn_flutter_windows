#ifndef FLUTTER_PLUGIN_OPENVPN_FLUTTER_WINDOWS_PLATFORM_DISPATCHER_H_
#define FLUTTER_PLUGIN_OPENVPN_FLUTTER_WINDOWS_PLATFORM_DISPATCHER_H_

#include <windows.h>

#include <deque>
#include <functional>
#include <mutex>

namespace openvpn_flutter_windows {

// Runs tasks on the platform thread, where Flutter channels must be used.
//
// It owns a message-only window created on the constructing (platform)
// thread; Post() queues the task and wakes that window with PostMessage, so
// the runner's message loop runs it. Unlike a top-level window delegate it
// does not need a Flutter view, and keeps working while the app is minimized.
class PlatformDispatcher {
 public:
  // Must be constructed on the platform thread.
  PlatformDispatcher();
  ~PlatformDispatcher();

  PlatformDispatcher(const PlatformDispatcher&) = delete;
  PlatformDispatcher& operator=(const PlatformDispatcher&) = delete;

  // Queues |task| for the platform thread. Safe from any thread. Returns false
  // (and drops the task) when the window could not be created or is gone.
  bool Post(std::function<void()> task);

 private:
  static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wparam,
                                     LPARAM lparam);
  void RunPendingTasks();

  HWND window_ = nullptr;
  std::mutex mutex_;
  std::deque<std::function<void()>> tasks_;
};

}  // namespace openvpn_flutter_windows

#endif  // FLUTTER_PLUGIN_OPENVPN_FLUTTER_WINDOWS_PLATFORM_DISPATCHER_H_
