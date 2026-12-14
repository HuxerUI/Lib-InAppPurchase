#pragma once

#include <huxerui/app.h>
#include <huxerui/task.h>

#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <utility>

namespace huxerui::inapppurchase::testing {

inline void Check(bool condition, const char* message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

class TestRuntime final : public huxerui::Runtime {
public:
  explicit TestRuntime(const huxerui::Application& application)
      : Runtime([this](std::function<void()> callback) {
          std::lock_guard lock(mutex_);
          pending_.push_back(std::move(callback));
        }) {
    InitializeApplication(application, huxerui::LaunchActivation{}, huxerui::ApplicationLifecycleState::Active);
  }

  ~TestRuntime() override { Retire(); }

  void Shutdown() { Retire(); }

  std::size_t Pending() const {
    std::lock_guard lock(mutex_);
    return pending_.size();
  }

  void Pump() {
    std::size_t iterations = 0;
    while (Pending()) {
      Check(++iterations < 400, "The application callback queue did not settle.");
      std::function<void()> callback;
      {
        std::lock_guard lock(mutex_);
        callback = std::move(pending_.front());
        pending_.pop_front();
      }
      callback();
    }
  }

  template <class T> T RunTask(huxerui::Task<T> task) {
    std::optional<T> outcome;
    std::exception_ptr error;
    auto scope = huxerui::UseApplicationTaskScope();
    scope.Launch([task = std::move(task), &outcome, &error]() mutable -> huxerui::Task<void> {
      try {
        outcome.emplace(co_await std::move(task));
      } catch (...) {
        error = std::current_exception();
      }
    });
    Pump();
    if (error) {
      std::rethrow_exception(error);
    }
    Check(outcome.has_value(), "Task did not complete after pumping the runtime.");
    return std::move(*outcome);
  }

private:
  void OnRuntimeStopped() override {}

  mutable std::mutex mutex_;
  std::deque<std::function<void()>> pending_;
};

} // namespace huxerui::inapppurchase::testing
