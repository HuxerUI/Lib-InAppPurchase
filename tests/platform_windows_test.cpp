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

View DummyApp() { return Text("WindowsInAppPurchaseTest"); }

void TestWindowsUnsupportedDefaults() {
  const Application app{
      DummyApp,
      {.application_hooks = {huxerui::inapppurchase::Install}},
  };
  TestRuntime runtime(app);
  auto store = UseStore();

  auto caps = runtime.RunTask(store->QueryCapabilitiesAsync());
  Check(caps.Succeeded(), "QueryCapabilitiesAsync must succeed on Windows.");
  Check(caps->availability == StoreAvailability::UnsupportedPlatform,
        "Windows default availability must be UnsupportedPlatform.");
  Check(caps->provider_id == kProviderUnsupported, "Windows default provider_id must be unsupported.");
  Check(!caps->supports_consumables && !caps->supports_non_consumables &&
            !caps->supports_auto_renewable_subscriptions && !caps->supports_restore_purchases,
        "All capability flags must be false on unsupported desktop builds.");

  auto products = runtime.RunTask(store->QueryProductsAsync({
      .products = {{.id = "coins_100", .kind = ProductKind::Consumable}},
  }));
  Check(!products.Succeeded() && products.Error().code == StoreErrorCode::Unsupported,
        "QueryProductsAsync must return Unsupported on Windows.");

  auto purchase = runtime.RunTask(store->PurchaseAsync({
      .product_id = "coins_100",
      .product_kind = ProductKind::Consumable,
  }));
  Check(!purchase.Succeeded() && purchase.Error().code == StoreErrorCode::Unsupported,
        "PurchaseAsync must return Unsupported on Windows.");

  auto observer = store->ObserveTransactions([](StoreResult<TransactionUpdate>) {});
  Check(!observer.Succeeded() && observer.Error().code == StoreErrorCode::Unsupported,
        "ObserveTransactions must return Unsupported on Windows.");

  auto restore = runtime.RunTask(store->RestorePurchasesAsync());
  Check(!restore.Succeeded() && restore.Error().code == StoreErrorCode::Unsupported,
        "RestorePurchasesAsync must return Unsupported on Windows.");
}

void TestWindowsCustomProviderOverride() {
  auto custom = std::make_shared<MockStoreProvider>("windows.custom", "Custom Desktop Store");
  const Application app{
      DummyApp,
      {.application_hooks = {MakeInstallHook({
           .custom_providers = {custom->MakeRegistration(10)},
       })}},
  };
  TestRuntime runtime(app);
  auto caps = runtime.RunTask(UseStore()->QueryCapabilitiesAsync());
  Check(caps.Succeeded() && caps->availability == StoreAvailability::Available &&
            caps->provider_id == "windows.custom",
        "Custom C++ StoreProvider must take precedence over Windows unsupported fallback.");
}

} // namespace

int main() {
  try {
    TestWindowsUnsupportedDefaults();
    TestWindowsCustomProviderOverride();
    std::cout << "inapppurchase_windows_tests passed.\n";
    return 0;
  } catch (const std::exception& ex) {
    std::cerr << "inapppurchase_windows_tests failed: " << ex.what() << "\n";
    return 1;
  }
}
