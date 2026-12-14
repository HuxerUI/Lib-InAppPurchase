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

View DummyApp() { return Text("WebInAppPurchaseTest"); }

void TestWebUnsupportedDefaults() {
  const Application app{
      DummyApp,
      {.application_hooks = {huxerui::inapppurchase::Install}},
  };
  TestRuntime runtime(app);
  auto store = UseStore();

  auto caps = runtime.RunTask(store->QueryCapabilitiesAsync());
  Check(caps.Succeeded() && caps->availability == StoreAvailability::UnsupportedPlatform,
        "Web default availability must be UnsupportedPlatform.");
  Check(caps->provider_id == kProviderUnsupported, "Web default provider_id must be unsupported.");

  auto products = runtime.RunTask(store->QueryProductsAsync({
      .products = {{.id = "pro_monthly", .kind = ProductKind::AutoRenewableSubscription}},
  }));
  Check(!products.Succeeded() && products.Error().code == StoreErrorCode::Unsupported,
        "QueryProductsAsync must return Unsupported on Web.");

  auto purchase = runtime.RunTask(store->PurchaseAsync({
      .product_id = "pro_monthly",
      .product_kind = ProductKind::AutoRenewableSubscription,
  }));
  Check(!purchase.Succeeded() && purchase.Error().code == StoreErrorCode::Unsupported,
        "PurchaseAsync must return Unsupported on Web.");
}

void TestWebCustomProviderOverride() {
  auto custom = std::make_shared<MockStoreProvider>("web.digitalgoods", "Custom Web Store");
  const Application app{
      DummyApp,
      {.application_hooks = {MakeInstallHook({
           .custom_providers = {custom->MakeRegistration(10)},
       })}},
  };
  TestRuntime runtime(app);
  auto caps = runtime.RunTask(UseStore()->QueryCapabilitiesAsync());
  Check(caps.Succeeded() && caps->availability == StoreAvailability::Available &&
            caps->provider_id == "web.digitalgoods",
        "Custom C++ StoreProvider must override Web unsupported fallback.");
}

} // namespace

int main() {
  try {
    TestWebUnsupportedDefaults();
    TestWebCustomProviderOverride();
    std::cout << "inapppurchase_web_tests passed.\n";
    return 0;
  } catch (const std::exception& ex) {
    std::cerr << "inapppurchase_web_tests failed: " << ex.what() << "\n";
    return 1;
  }
}
