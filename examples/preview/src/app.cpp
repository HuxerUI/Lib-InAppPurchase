#include <huxerui/huxerui.h>
#include <huxerui/inapppurchase.h>
#include <huxerui/inapppurchase_provider.h>

#include <memory>
#include <string>
#include <vector>

using namespace huxerui;
using namespace huxerui::inapppurchase;

namespace {

std::shared_ptr<MockStoreProvider> CreatePreviewMockProvider() {
  auto mock = std::make_shared<MockStoreProvider>("preview.mock", "Preview Mock Store");
  mock->UpsertProduct({
      .id = "coins_100",
      .kind = ProductKind::Consumable,
      .title = "100 Coins",
      .description = "Consumable currency pack (auto-consumed on FinishTransaction)",
      .price = {.amount_micros = 990000, .currency_code = "USD", .formatted = "$0.99"},
  });
  mock->UpsertProduct({
      .id = "remove_ads",
      .kind = ProductKind::NonConsumable,
      .title = "Remove Ads",
      .description = "Permanent ad-free unlock (acknowledged & restorable)",
      .price = {.amount_micros = 4990000, .currency_code = "USD", .formatted = "$4.99"},
  });
  mock->UpsertProduct({
      .id = "pro_monthly",
      .kind = ProductKind::AutoRenewableSubscription,
      .title = "Pro Monthly",
      .description = "Auto-renewable subscription with 7-day introductory trial",
      .price = {.amount_micros = 9990000, .currency_code = "USD", .formatted = "$9.99"},
      .subscription = SubscriptionInfo{
          .group_id = "pro_membership",
          .default_period = SubscriptionPeriod{.unit = PeriodUnit::Month, .value = 1},
          .offers = {
              SubscriptionOffer{
                  .offer_token = "offer_pro_monthly_trial",
                  .base_plan_id = "monthly-standard",
                  .offer_id = "trial-7d",
                  .kind = OfferKind::Introductory,
                  .pricing_phases = {
                      PricingPhase{
                          .price = {.amount_micros = 0, .currency_code = "USD", .formatted = "$0.00"},
                          .billing_period = {.unit = PeriodUnit::Day, .value = 7},
                          .billing_cycle_count = 1,
                          .recurrence = PricingRecurrence::NonRecurring,
                      },
                      PricingPhase{
                          .price = {.amount_micros = 9990000, .currency_code = "USD", .formatted = "$9.99"},
                          .billing_period = {.unit = PeriodUnit::Month, .value = 1},
                          .billing_cycle_count = 0,
                          .recurrence = PricingRecurrence::InfiniteRecurring,
                      },
                  },
              },
          },
      },
  });
  return mock;
}

std::string AvailabilityText(StoreAvailability availability) {
  switch (availability) {
    case StoreAvailability::Available: return "Available";
    case StoreAvailability::BillingUnavailable: return "BillingUnavailable";
    case StoreAvailability::NotConfigured: return "NotConfigured";
    case StoreAvailability::NoProviderRegistered: return "NoProviderRegistered";
    case StoreAvailability::UnsupportedPlatform: return "UnsupportedPlatform";
  }
  return "Unknown";
}

[[huxerui::composable]]
View StorePreviewPage() {
  auto store = UseStore();
  auto tasks = UseTaskScope();
  auto window = UseWindow();

  auto provider_summary = UseState(std::string{"Querying capabilities..."});
  auto status_log = UseState(std::string{"Ready. Click 'Query Products' or buy a SKU."});
  auto products = UseState(std::vector<Product>{});
  auto unfinished = UseState(std::vector<Transaction>{});
  auto entitlements = UseState(std::vector<Entitlement>{});

  Lifecycle([store, tasks, provider_summary, status_log, unfinished] {
    auto holder = std::make_shared<TransactionSubscription>();
    auto obs = store->ObserveTransactions([status_log, unfinished](StoreResult<TransactionUpdate> update) {
      if (!update.Succeeded()) {
        status_log = "Observer error: " + update.Error().message;
        return;
      }
      const auto& tx = update->transaction;
      status_log = "Transaction update: " + tx.product_id + " (" + tx.transaction_id + ")";
      if (tx.requires_finish) {
        std::vector<Transaction> next = unfinished;
        next.push_back(tx);
        unfinished = std::move(next);
      }
    });
    if (obs.Succeeded()) {
      *holder = std::move(obs).Value();
    }

    tasks.Launch([store, provider_summary]() -> Task<void> {
      const auto caps = co_await store->QueryCapabilitiesAsync();
      if (caps.Succeeded()) {
        provider_summary = caps->provider_display_name + " [" + caps->provider_id + "] — " +
                           AvailabilityText(caps->availability);
      } else {
        provider_summary = "Capability error: " + caps.Error().message;
      }
    });

    return [holder] { holder->Stop(); };
  });

  std::vector<View> product_rows;
  const std::vector<Product> current_products = products;
  for (const auto& product : current_products) {
    const Product captured = product;
    product_rows.push_back(
        Row {
          Column {
            Text(captured.title),
            Text(captured.description + " (" + captured.price.formatted + ")"),
          }.With(Grow(1.0F)),
          Button("Buy").OnClick([store, tasks, window, captured, status_log] {
            tasks.Launch([store, window, captured, status_log]() -> Task<void> {
              PurchaseRequest req{
                  .owner = window,
                  .product_id = captured.id,
                  .product_kind = captured.kind,
              };
              if (captured.subscription.has_value() && !captured.subscription->offers.empty()) {
                req.offer_token = captured.subscription->offers[0].offer_token;
              }
              const auto result = co_await store->PurchaseAsync(std::move(req));
              if (!result.Succeeded()) {
                status_log = "Purchase failed: " + result.Error().message;
                co_return;
              }
              status_log = result->status == PurchaseStatus::Purchased
                               ? "Purchased " + result->transaction.product_id +
                                     " (verify on server, then FinishTransaction)"
                               : "Pending approval: " + result->transaction.product_id;
            });
          }),
        }
            .With(Spacing(12.0F))
            .Key("product_" + captured.id)
    );
  }

  std::vector<View> unfinished_rows;
  const std::vector<Transaction> current_unfinished = unfinished;
  for (const auto& tx : current_unfinished) {
    const Transaction captured = tx;
    unfinished_rows.push_back(
        Row {
          Text(captured.product_id + " · tx=" + captured.transaction_id).With(Grow(1.0F)),
          Button("Verify & Finish").OnClick([store, tasks, captured, status_log, unfinished, entitlements] {
            tasks.Launch([store, captured, status_log, unfinished, entitlements]() -> Task<void> {
              const auto finished = co_await store->FinishTransactionAsync(captured);
              if (!finished.Succeeded()) {
                status_log = "Finish failed: " + finished.Error().message;
                co_return;
              }
              status_log = "Finished transaction: " + captured.transaction_id;
              const auto rem = co_await store->QueryUnfinishedTransactionsAsync();
              if (rem.Succeeded()) {
                unfinished = rem.Value();
              }
              const auto ents = co_await store->QueryEntitlementsAsync();
              if (ents.Succeeded()) {
                entitlements = ents.Value();
              }
            });
          }),
        }
            .With(Spacing(12.0F))
            .Key("tx_" + captured.transaction_id)
    );
  }

  std::vector<View> entitlement_rows;
  const std::vector<Entitlement> current_entitlements = entitlements;
  for (const auto& ent : current_entitlements) {
    entitlement_rows.push_back(
        Text("Active: " + ent.product_id + " (tx=" + ent.transaction_id + ")").Key("ent_" + ent.product_id)
    );
  }

  return ScrollView {
    Column {
      Text("Lib-InAppPurchase Preview"),
      Text(provider_summary),
      Text(status_log),
      Row {
        Button("Query Products").OnClick([store, tasks, products, status_log] {
          tasks.Launch([store, products, status_log]() -> Task<void> {
            const auto res = co_await store->QueryProductsAsync({
                .products = {
                    {.id = "coins_100", .kind = ProductKind::Consumable},
                    {.id = "remove_ads", .kind = ProductKind::NonConsumable},
                    {.id = "pro_monthly", .kind = ProductKind::AutoRenewableSubscription},
                },
            });
            if (!res.Succeeded()) {
              status_log = "QueryProducts failed: " + res.Error().message;
              co_return;
            }
            products = res->products;
            status_log = "Loaded " + std::to_string(res->products.size()) + " products.";
          });
        }),
        Button("Restore Purchases").OnClick([store, tasks, entitlements, status_log] {
          tasks.Launch([store, entitlements, status_log]() -> Task<void> {
            const auto res = co_await store->RestorePurchasesAsync();
            if (!res.Succeeded()) {
              status_log = "Restore failed: " + res.Error().message;
              co_return;
            }
            entitlements = res.Value();
            status_log = "Restored " + std::to_string(res->size()) + " entitlements.";
          });
        }),
      }.With(Spacing(8.0F)),
      Text("Catalog"),
      Column {std::move(product_rows)}.With(Spacing(6.0F)),
      Text("Unfinished Transactions (Anti-Loss Queue)"),
      Column {std::move(unfinished_rows)}.With(Spacing(6.0F)),
      Text("Active Entitlements"),
      Column {std::move(entitlement_rows)}.With(Spacing(6.0F)),
    }.With(
        Padding(16.0F),
        Spacing(12.0F),
        CrossAlign(CrossAxisAlignment::Stretch)
    ),
  };
}

ApplicationHook MakePreviewInstallHook() {
#if defined(_WIN32) || defined(__EMSCRIPTEN__) || (defined(__linux__) && !defined(__ANDROID__))
  auto mock = CreatePreviewMockProvider();
  return MakeInstallHook({
      .custom_providers = {mock->MakeRegistration(10)},
  });
#else
  return Install;
#endif
}

} // namespace

View App() {
  return MaterialTheme {StorePreviewPage()};
}

const Application application{
    App,
    {
        .window = {.title = "Lib-InAppPurchase Preview", .initial_size = {900.0F, 680.0F}},
        .application_hooks = {MakePreviewInstallHook()},
    },
};
