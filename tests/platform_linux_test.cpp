#include <huxerui/inapppurchase.h>
#include <huxerui/inapppurchase_provider.h>

#include "inapppurchase_test_runtime.h"

#include <iostream>
#include <memory>

namespace {

using namespace huxerui;
using namespace huxerui::inapppurchase;
using huxerui::inapppurchase::testing::Check;
using huxerui::inapppurchase::testing::TestRuntime;

View DummyApp() { return Text("LinuxInAppPurchaseTest"); }

void TestLinuxUnsupportedDefaults() {
  const Application app{
      DummyApp,
      {.application_hooks = {huxerui::inapppurchase::Install}},
  };
  TestRuntime runtime(app);
  auto store = UseStore();

  auto caps = runtime.RunTask(store->QueryCapabilitiesAsync());
  Check(caps.Succeeded() && caps->availability == StoreAvailability::UnsupportedPlatform,
        "Linux default availability must be UnsupportedPlatform.");
  Check(caps->provider_id == kProviderUnsupported, "Linux default provider_id must be unsupported.");

  auto products = runtime.RunTask(store->QueryProductsAsync({
      .products = {{.id = "coins_100", .kind = ProductKind::Consumable}},
  }));
  Check(!products.Succeeded() && products.Error().code == StoreErrorCode::Unsupported,
        "QueryProductsAsync must return Unsupported on Linux.");

  auto observer = store->ObserveTransactions([](StoreResult<TransactionUpdate>) {});
  Check(!observer.Succeeded() && observer.Error().code == StoreErrorCode::Unsupported,
        "ObserveTransactions must return Unsupported on Linux.");
}

void TestLinuxCustomProviderOverride() {
  auto custom = std::make_shared<MockStoreProvider>("linux.custom", "Custom Linux Store");
  const Application app{
      DummyApp,
      {.application_hooks = {MakeInstallHook({
           .custom_providers = {custom->MakeRegistration(10)},
       })}},
  };
  TestRuntime runtime(app);
  auto caps = runtime.RunTask(UseStore()->QueryCapabilitiesAsync());
  Check(caps.Succeeded() && caps->availability == StoreAvailability::Available &&
            caps->provider_id == "linux.custom",
        "Custom C++ StoreProvider must override Linux unsupported fallback.");
}

} // namespace

int main() {
  try {
    TestLinuxUnsupportedDefaults();
    TestLinuxCustomProviderOverride();
    std::cout << "inapppurchase_linux_tests passed.\n";
    return 0;
  } catch (const std::exception& ex) {
    std::cerr << "inapppurchase_linux_tests failed: " << ex.what() << "\n";
    return 1;
  }
}
