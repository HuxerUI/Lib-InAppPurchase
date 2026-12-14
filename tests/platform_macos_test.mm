#import <Foundation/Foundation.h>

#include <huxerui/inapppurchase.h>
#include <huxerui/inapppurchase_provider.h>

#include "inapppurchase_test_runtime.h"

#include <chrono>
#include <iostream>
#include <memory>
#include <optional>
#include <thread>

namespace {

using namespace huxerui;
using namespace huxerui::inapppurchase;
using huxerui::inapppurchase::testing::Check;
using huxerui::inapppurchase::testing::TestRuntime;

View DummyApp() { return Text("MacOSInAppPurchaseTest"); }

template <class T> T RunAsyncOnRunLoop(TestRuntime& runtime, Task<T> task) {
  std::optional<T> outcome;
  std::exception_ptr error;
  auto scope = UseApplicationTaskScope();
  scope.Launch([task = std::move(task), &outcome, &error]() mutable -> Task<void> {
    try {
      outcome.emplace(co_await std::move(task));
    } catch (...) {
      error = std::current_exception();
    }
  });
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (!outcome.has_value() && !error && std::chrono::steady_clock::now() < deadline) {
    runtime.Pump();
    [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode
                             beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
  }
  if (error) {
    std::rethrow_exception(error);
  }
  Check(outcome.has_value(), "macOS StoreKit 2 task timed out.");
  return std::move(*outcome);
}

void TestMacOsStoreKit2Registration() {
  const Application app{
      DummyApp,
      {.application_hooks = {huxerui::inapppurchase::Install}},
  };
  TestRuntime runtime(app);
  auto store = UseStore();

  auto caps = RunAsyncOnRunLoop(runtime, store->QueryCapabilitiesAsync());
  Check(caps.Succeeded(), "macOS QueryCapabilitiesAsync must succeed.");
  Check(caps->provider_id == kProviderAppleStoreKit2,
        "macOS default provider must be apple.storekit2.");
  Check(!caps->supports_offer_code_redemption_ui,
        "macOS must report supports_offer_code_redemption_ui == false.");

  auto redeem = RunAsyncOnRunLoop(runtime, store->PresentOfferCodeRedemptionAsync());
  Check(!redeem.Succeeded() &&
            (redeem.Error().code == StoreErrorCode::Unsupported ||
             redeem.Error().code == StoreErrorCode::NotConfigured),
        "PresentOfferCodeRedemptionAsync must fail cleanly on macOS.");
}

void TestMacOsCustomProviderOverride() {
  auto custom = std::make_shared<MockStoreProvider>("macos.mock", "macOS Mock Store");
  const Application app{
      DummyApp,
      {.application_hooks = {MakeInstallHook({
           .preferred_provider_id = std::string("macos.mock"),
           .custom_providers = {custom->MakeRegistration(200)},
       })}},
  };
  TestRuntime runtime(app);
  auto caps = runtime.RunTask(UseStore()->QueryCapabilitiesAsync());
  Check(caps.Succeeded() && caps->provider_id == "macos.mock",
        "Custom provider override must work on macOS.");
}

} // namespace

int main() {
  @autoreleasepool {
    try {
      TestMacOsStoreKit2Registration();
      TestMacOsCustomProviderOverride();
      std::cout << "inapppurchase_macos_tests passed.\n";
      return 0;
    } catch (const std::exception& ex) {
      std::cerr << "inapppurchase_macos_tests failed: " << ex.what() << "\n";
      return 1;
    }
  }
}
