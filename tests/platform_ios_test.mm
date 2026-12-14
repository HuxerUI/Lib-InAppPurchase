#import <Foundation/Foundation.h>

#include <huxerui/inapppurchase.h>
#include <huxerui/inapppurchase_provider.h>

#include "inapppurchase_test_runtime.h"

#include <chrono>
#include <iostream>
#include <memory>
#include <optional>

namespace {

using namespace huxerui;
using namespace huxerui::inapppurchase;
using huxerui::inapppurchase::testing::Check;
using huxerui::inapppurchase::testing::TestRuntime;

View DummyApp() { return Text("IOSInAppPurchaseTest"); }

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
  Check(outcome.has_value(), "iOS StoreKit 2 task timed out.");
  return std::move(*outcome);
}

void TestIosStoreKit2Registration() {
  const Application app{
      DummyApp,
      {.application_hooks = {huxerui::inapppurchase::Install}},
  };
  TestRuntime runtime(app);
  auto store = UseStore();

  auto caps = RunAsyncOnRunLoop(runtime, store->QueryCapabilitiesAsync());
  Check(caps.Succeeded(), "iOS QueryCapabilitiesAsync must succeed.");
  Check(caps->provider_id == kProviderAppleStoreKit2,
        "iOS default provider must be apple.storekit2.");
  if (caps->availability == StoreAvailability::Available ||
      caps->availability == StoreAvailability::BillingUnavailable) {
    Check(caps->supports_offer_code_redemption_ui,
          "iOS StoreKit 2 bridge must advertise offer code redemption support.");
    auto observer = store->ObserveTransactions([](StoreResult<TransactionUpdate>) {});
    Check(observer.Succeeded(), "ObserveTransactions must admit an observer when StoreKit 2 bridge is linked.");
    observer.Value().Stop();
  }
}

void TestIosCustomProviderOverride() {
  auto custom = std::make_shared<MockStoreProvider>("ios.mock", "iOS Mock Store");
  const Application app{
      DummyApp,
      {.application_hooks = {MakeInstallHook({
           .preferred_provider_id = std::string("ios.mock"),
           .custom_providers = {custom->MakeRegistration(200)},
       })}},
  };
  TestRuntime runtime(app);
  auto caps = runtime.RunTask(UseStore()->QueryCapabilitiesAsync());
  Check(caps.Succeeded() && caps->provider_id == "ios.mock",
        "Custom provider override must work on iOS.");
}

} // namespace

int main() {
  @autoreleasepool {
    try {
      TestIosStoreKit2Registration();
      TestIosCustomProviderOverride();
      std::cout << "inapppurchase_ios_tests passed.\n";
      return 0;
    } catch (const std::exception& ex) {
      std::cerr << "inapppurchase_ios_tests failed: " << ex.what() << "\n";
      return 1;
    }
  }
}
