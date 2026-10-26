#include "platform_dispatcher.h"

#include <utility>

namespace openvpn_flutter_windows {

namespace {

constexpr wchar_t kWindowClassName[] = L"OpenvpnFlutterWindowsDispatcher";
constexpr UINT kRunTasksMessage = WM_APP + 0x0F1;

// The plugin DLL, which registers the window class.
HINSTANCE PluginModule() {
  HMODULE module = nullptr;
  ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&PluginModule), &module);
  return module;
}

}  // namespace

PlatformDispatcher::PlatformDispatcher() {
  HINSTANCE instance = PluginModule();
  WNDCLASSEXW window_class{};
  window_class.cbSize = sizeof(window_class);
  window_class.lpfnWndProc = &PlatformDispatcher::WindowProc;
  window_class.hInstance = instance;
  window_class.lpszClassName = kWindowClassName;
  // Fails harmlessly with ERROR_CLASS_ALREADY_EXISTS on a hot restart.
  ::RegisterClassExW(&window_class);

  window_ = ::CreateWindowExW(0, kWindowClassName, L"", 0, 0, 0, 0, 0,
                              HWND_MESSAGE, nullptr, instance, nullptr);
  if (window_ != nullptr) {
    ::SetWindowLongPtrW(window_, GWLP_USERDATA,
                        reinterpret_cast<LONG_PTR>(this));
  }
}

PlatformDispatcher::~PlatformDispatcher() {
  std::lock_guard<std::mutex> lock(mutex_);
  tasks_.clear();
  if (window_ != nullptr) {
    ::SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
    ::DestroyWindow(window_);
    window_ = nullptr;
  }
}

bool PlatformDispatcher::Post(std::function<void()> task) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (window_ == nullptr) {
    return false;
  }
  const bool wake = tasks_.empty();
  tasks_.push_back(std::move(task));
  // One pending message drains the whole queue.
  if (wake && !::PostMessageW(window_, kRunTasksMessage, 0, 0)) {
    tasks_.pop_back();
    return false;
  }
  return true;
}

void PlatformDispatcher::RunPendingTasks() {
  std::deque<std::function<void()>> tasks;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    tasks.swap(tasks_);
  }
  for (auto& task : tasks) {
    task();
  }
}

LRESULT CALLBACK PlatformDispatcher::WindowProc(HWND window, UINT message,
                                                WPARAM wparam, LPARAM lparam) {
  if (message == kRunTasksMessage) {
    auto* self = reinterpret_cast<PlatformDispatcher*>(
        ::GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self != nullptr) {
      self->RunPendingTasks();
    }
    return 0;
  }
  return ::DefWindowProcW(window, message, wparam, lparam);
}

}  // namespace openvpn_flutter_windows
