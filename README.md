# Lib-InAppPurchase

Lib-InAppPurchase is a cross-platform C++20 in-app purchase and subscription library for [HuxerUI](https://github.com/HuxerUI/HuxerUI). Applications link `HuxerUI::InAppPurchase`, use the `huxerui::inapppurchase` namespace, and interact with store-managed digital goods through a unified anti-loss transaction contract and pluggable provider SPIs.

This library intentionally focuses on store-managed digital goods and subscriptions (consumables, non-consumables, auto-renewable subscriptions, pending approvals, purchase restoration, and server-verifiable proofs). Third-party checkout SDKs such as WeChat Pay, Alipay, or Stripe are outside its scope.

## Integration

Use CMake 3.20 or later and load the HuxerUI SDK with `find_package(HuxerUI CONFIG REQUIRED)`. Add **one** of the following calls after creating your application's CMake target.

### CMake

#### Git tag

Set `LIB_INAPPPURCHASE_TAG` to an existing [Lib-InAppPurchase Git tag](https://github.com/HuxerUI/Lib-InAppPurchase/tags), such as a release tag. Pass the plain tag name without the `refs/tags/` prefix.

```cmake
huxerui_use_library(my_app
    TARGET HuxerUI::InAppPurchase
    URL "https://github.com/HuxerUI/Lib-InAppPurchase.git"
    TAG "${LIB_INAPPPURCHASE_TAG}"
)
```

#### Git commit

Use the full 40-character SHA to pin a specific revision.

```cmake
huxerui_use_library(my_app
    TARGET HuxerUI::InAppPurchase
    URL "https://github.com/HuxerUI/Lib-InAppPurchase.git"
    COMMIT "${LIB_INAPPPURCHASE_COMMIT}"
)
```

Include `<huxerui/inapppurchase.h>` in CMake consumers (and `<huxerui/inapppurchase_provider.h>` when authoring a custom C++ `StoreProvider`).

### mcpp

Add the repository dependency to the application's `mcpp.toml` and import the module in C++23 sources.

```toml
[dependencies]
Lib-InAppPurchase = { git = "https://github.com/HuxerUI/Lib-InAppPurchase.git", tag = "v0.1.0" }
```

```cpp
import huxerui;
import InAppPurchase;
```

### Android distribution channels (Google Play and domestic stores)

The base Android module (`org.huxerui.lib.inapppurchase`) contains only the Java SPI (`InAppPurchaseProvider`), registry (`InAppPurchaseProviderRegistry`), and HuxerUI bridge module (`InAppPurchaseModule`) with **zero third-party billing SDK dependencies**. This ensures domestic Android channel builds never accidentally bundle Google Play Billing or closed-source vendor AARs.

- **Google Play builds**: add the optional `provider-googleplay` Gradle subproject (`org.huxerui.lib.inapppurchase.googleplay`) to your overseas product flavor. It registers `GooglePlayInAppPurchaseProvider` automatically via `META-INF/services`.
- **Domestic Android channels (Huawei HMS IAP, Xiaomi, OPPO, vivo, Honor, etc.)**: implement `org.huxerui.lib.inapppurchase.InAppPurchaseProvider` in your channel flavor or adapter module—no JNI or C++ code is required—and expose it through `META-INF/services/org.huxerui.lib.inapppurchase.InAppPurchaseProvider` or `InAppPurchaseProviderRegistry.register(...)`.

### Apple platform configuration

- **iOS 15+**: enable the **In-App Purchase** capability in Xcode signing settings and link the bundled iOS Swift Package (`platform/ios/InAppPurchase`).
- **macOS 12+**: enable the **In-App Purchase** capability in signing settings; the standalone macOS StoreKit 2 Swift bridge (`platform/macos/src/inapppurchase_macos_storekit2.swift`) is compiled directly into the library target. No legacy StoreKit 1 APIs are used.

## Quick start

Register `huxerui::inapppurchase::Install` (or `MakeInstallHook(...)`) once in `AppOptions::application_hooks`. Acquire `Store` via `UseStore()` or `UseService<Store>()`. Register `ObserveTransactions()` early in application startup, validate `Transaction::verification` on your backend, grant goods idempotently, and only then call `FinishTransactionAsync()`.

```cpp
#include <huxerui/huxerui.h>
#include <huxerui/inapppurchase.h>

#include <string>

using namespace huxerui;
using namespace huxerui::inapppurchase;

[[huxerui::composable]]
View UpgradeAction() {
  auto store = UseStore();
  auto window = UseWindow();
  auto tasks = UseTaskScope();
  auto status = UseState(std::string{"Ready"});

  return Column {
    Button("Buy 100 Coins").OnClick([store, window, tasks, status] {
      tasks.Launch([store, window, status]() -> Task<void> {
        const auto purchase = co_await store->PurchaseAsync({
            .owner = window,
            .product_id = "coins_100",
            .product_kind = ProductKind::Consumable,
        });
        if (!purchase.Succeeded()) {
          status = purchase.Error().message;
          co_return;
        }
        if (purchase->status == PurchaseStatus::Pending) {
          status = "Awaiting external approval.";
          co_return;
        }
        // Validate purchase->transaction.verification on your server and grant goods first.
        const auto finished = co_await store->FinishTransactionAsync(purchase->transaction);
        status = finished.Succeeded() ? "Purchase fulfilled." : finished.Error().message;
      });
    }),
    Text(status),
  }.With(Spacing(8.0F));
}

View App() {
  return MaterialTheme {UpgradeAction()};
}

const Application application{
    App,
    {.application_hooks = {huxerui::inapppurchase::Install}},
};
```

## Anti-loss transaction contract

Lib-InAppPurchase never automatically calls `finish()`, `consumeAsync()`, or `acknowledgePurchase()`:

1. Call `Store::ObserveTransactions()` during startup and retain the returned `TransactionSubscription` for the application's lifetime.
2. When an observer attaches, the active provider immediately replays any unfinished transactions still held in the store queue (recovering purchases interrupted by crashes, network loss, or Ask to Buy approvals).
3. Send `Transaction::verification` (`AppleJws`, `GooglePlayPurchase`, or `OpaqueProviderPayload`) to your backend for authoritative cryptographic validation and idempotent fulfillment.
4. Only after durable backend fulfillment succeeds, call `Store::FinishTransactionAsync(transaction, FinishMode::Auto)`. `FinishMode::Auto` consumes `ProductKind::Consumable` and acknowledges non-consumables and subscriptions; repeated finish calls on already-completed transactions succeed idempotently.

## Capabilities

| Use case | Public API |
| --- | --- |
| Discover active provider readiness and feature flags | `Store::QueryCapabilitiesAsync()`, `StoreCapabilities`, `StoreAvailability`. [Header](include/huxerui/inapppurchase.h) |
| Query storefront region and currency metadata | `Store::QueryStorefrontAsync()`, `StorefrontInfo` |
| Fetch localized SKUs, micro-unit prices, and subscription offers | `Store::QueryProductsAsync()`, `ProductQuery`, `Product`, `SubscriptionOffer`, `PricingPhase` |
| Launch native purchase flows with account binding or plan changes | `Store::PurchaseAsync()`, `PurchaseRequest`, `PurchaseOutcome`, `SubscriptionChange`, `PromotionalOfferSignature` |
| Observe continuous updates and recover unfinished transactions | `Store::ObserveTransactions()`, `TransactionSubscription`, `Store::QueryUnfinishedTransactionsAsync()` |
| Explicitly consume or acknowledge verified transactions | `Store::FinishTransactionAsync()`, `FinishMode`, `VerificationPayload` |
| Query active entitlements and restore purchases across devices | `Store::QueryEntitlementsAsync()`, `Store::RestorePurchasesAsync()`, `Entitlement` |
| Open native subscription management or iOS offer code sheets | `Store::ShowManageSubscriptionsAsync()`, `Store::PresentOfferCodeRedemptionAsync()` |
| Inject custom C++ store backends or deterministic test doubles | `StoreProvider`, `MockStoreProvider`, `InstallOptions`, `MakeInstallHook()`. [Provider SPI](include/huxerui/inapppurchase_provider.h) |

## Platform support

| Platform | Default provider | Consumables & Non-Consumables | Subscriptions & Offers | Restore | Manage Subscriptions UI | Offer Code Sheet |
| --- | --- | --- | --- | --- | --- | --- |
| iOS 15+ | Apple StoreKit 2 (`apple.storekit2`) | Supported | Supported | Supported | Supported | iOS 16+ |
| macOS 12+ | Apple StoreKit 2 (`apple.storekit2`) | Supported | Supported | Supported | Supported | `Unsupported` |
| Android | Java SPI + optional `provider-googleplay` (`google.play`) | Supported (via provider) | Supported (via provider) | Supported (via provider) | Supported (via provider) | `Unsupported` |
| Windows | `UnsupportedPlatform` (extensible via C++ SPI) | `Unsupported` | `Unsupported` | `Unsupported` | `Unsupported` | `Unsupported` |
| Linux | `UnsupportedPlatform` (extensible via C++ SPI) | `Unsupported` | `Unsupported` | `Unsupported` | `Unsupported` | `Unsupported` |
| Web | `UnsupportedPlatform` (extensible via C++ SPI) | `Unsupported` | `Unsupported` | `Unsupported` | `Unsupported` | `Unsupported` |

On Windows, Linux, and Web, `QueryCapabilitiesAsync()` succeeds with `StoreAvailability::UnsupportedPlatform` and all feature flags set to `false`, while transactional operations fail closed with `StoreErrorCode::Unsupported`. Applications targeting desktop or custom storefronts can register a C++ `StoreProvider` through `MakeInstallHook()`.

## Preview

The [preview app](examples/preview) demonstrates capability inspection, catalog loading, purchase initiation, anti-loss unfinished transaction replay, explicit `FinishTransactionAsync()`, entitlement queries, and purchase restoration. On desktop and Web hosts without a built-in store, it attaches `MockStoreProvider` automatically for local interactive testing.

```sh
cd examples/preview
huxerui run windows --config debug
```

## Automated tests

Enable `HUXERUI_INAPPPURCHASE_BUILD_TESTS=ON` to build the cross-platform contract suite together with the active platform's native test target (Windows, Linux, macOS, iOS, Android, or Web):

```sh
cmake -S . -B build/tests -G Ninja \
    -DHUXERUI_HOME=/path/to/huxerui-sdk \
    -DHUXERUI_INAPPPURCHASE_BUILD_TESTS=ON \
    -DCMAKE_BUILD_TYPE=Debug
cmake --build build/tests
ctest --test-dir build/tests --output-on-failure
```

To run the Android SPI and optional Google Play Billing provider unit tests:

```sh
cd platform/android
./gradlew testDebugUnitTest
```

## License

Lib-InAppPurchase is distributed under the [MIT License](LICENSE).
