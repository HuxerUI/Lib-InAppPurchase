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

View DummyApp() { return Text("AndroidInAppPurchaseTest"); }

void TestAndroidCustomProviderSelection() {
  auto domestic = std::make_shared<MockStoreProvider>("huawei.hms", "Huawei HMS IAP Mock");
  domestic->UpsertProduct({
      .id = "vip_monthly",
      .kind = ProductKind::AutoRenewableSubscription,
      .title = "VIP Monthly",
      .description = "Domestic channel subscription",
      .price = {.amount_micros = 18000000, .currency_code = "CNY", .formatted = "¥18.00"},
  });

  const Application app{
      DummyApp,
      {.application_hooks = {MakeInstallHook({
           .preferred_provider_id = std::string("huawei.hms"),
           .custom_providers = {domestic->MakeRegistration(100)},
       })}},
  };
  TestRuntime runtime(app);
  auto store = UseStore();

  auto caps = runtime.RunTask(store->QueryCapabilitiesAsync());
  Check(caps.Succeeded() && caps->provider_id == "huawei.hms",
        "Custom C++ provider on Android must take precedence when preferred.");

  auto products = runtime.RunTask(store->QueryProductsAsync({
      .products = {{.id = "vip_monthly", .kind = ProductKind::AutoRenewableSubscription}},
  }));
  Check(products.Succeeded() && products->products.size() == 1 &&
            products->products[0].price.currency_code == "CNY",
        "Android custom provider query must return localized CNY product metadata.");
}

} // namespace

int main() {
  try {
    TestAndroidCustomProviderSelection();
    std::cout << "inapppurchase_android_tests passed.\n";
    return 0;
  } catch (const std::exception& ex) {
    std::cerr << "inapppurchase_android_tests failed: " << ex.what() << "\n";
    return 1;
  }
}
