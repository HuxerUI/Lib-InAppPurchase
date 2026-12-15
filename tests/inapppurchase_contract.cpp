#include <huxerui/inapppurchase.h>
#include <huxerui/inapppurchase_provider.h>

#include "inapppurchase_test_runtime.h"

#include <chrono>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace huxerui;
using namespace huxerui::inapppurchase;
using huxerui::inapppurchase::testing::Check;
using huxerui::inapppurchase::testing::TestRuntime;

View DummyApp() { return Text("InAppPurchaseTests"); }

std::shared_ptr<MockStoreProvider> MakePopulatedMock(std::string id = "mock.store") {
  auto mock = std::make_shared<MockStoreProvider>(std::move(id), "Mock Store");
  mock->UpsertProduct({
      .id = "coins_100",
      .kind = ProductKind::Consumable,
      .title = "100 Coins",
      .description = "Consumable coin pack",
      .price = {.amount_micros = 990000, .currency_code = "USD", .formatted = "$0.99"},
  });
  mock->UpsertProduct({
      .id = "remove_ads",
      .kind = ProductKind::NonConsumable,
      .title = "Remove Ads",
      .description = "Permanent ad removal",
      .price = {.amount_micros = 4990000, .currency_code = "USD", .formatted = "$4.99"},
  });
  mock->UpsertProduct({
      .id = "pro_monthly",
      .kind = ProductKind::AutoRenewableSubscription,
      .title = "Pro Monthly",
      .description = "Monthly subscription",
      .price = {.amount_micros = 9990000, .currency_code = "USD", .formatted = "$9.99"},
      .subscription = SubscriptionInfo{
          .group_id = "pro_group",
          .default_period = SubscriptionPeriod{.unit = PeriodUnit::Month, .value = 1},
          .offers = {
              SubscriptionOffer{
                  .offer_token = "offer_pro_trial",
                  .base_plan_id = "monthly-base",
                  .offer_id = "free-7d",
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

class DelayedPurchaseProvider final : public StoreProvider {
public:
  std::string ProviderId() const override { return "delayed.mock"; }

  ProviderCancelHandle QueryCapabilities(ProviderCallback<StoreCapabilities> completion) override {
    StoreCapabilities caps;
    caps.availability = StoreAvailability::Available;
    caps.provider_id = "delayed.mock";
    caps.supports_consumables = true;
    completion(StoreResult<StoreCapabilities>::Success(std::move(caps)));
    return {};
  }

  ProviderCancelHandle QueryStorefront(ProviderCallback<StorefrontInfo> completion) override {
    completion(StoreResult<StorefrontInfo>::Failure(StoreError{.code = StoreErrorCode::Unsupported}));
    return {};
  }

  ProviderCancelHandle QueryProducts(ProductQuery, ProviderCallback<ProductQueryResult> completion) override {
    completion(StoreResult<ProductQueryResult>::Success({}));
    return {};
  }

  ProviderCancelHandle Purchase(PurchaseRequest, ProviderCallback<PurchaseOutcome> completion) override {
    pending_completion_ = std::move(completion);
    return [this] { pending_completion_ = {}; };
  }

  StoreResult<ProviderCancelHandle> StartObservingTransactions(ProviderTransactionSink) override {
    return StoreResult<ProviderCancelHandle>::Success([] {});
  }

  ProviderCancelHandle QueryUnfinishedTransactions(
      ProviderCallback<std::vector<Transaction>> completion) override {
    completion(StoreResult<std::vector<Transaction>>::Success({}));
    return {};
  }

  ProviderCancelHandle FinishTransaction(Transaction, FinishMode, ProviderCallback<void> completion) override {
    completion(StoreResult<void>::Success());
    return {};
  }

  ProviderCancelHandle QueryEntitlements(ProviderCallback<std::vector<Entitlement>> completion) override {
    completion(StoreResult<std::vector<Entitlement>>::Success({}));
    return {};
  }

  ProviderCancelHandle RestorePurchases(ProviderCallback<std::vector<Entitlement>> completion) override {
    completion(StoreResult<std::vector<Entitlement>>::Success({}));
    return {};
  }

  ProviderCancelHandle ShowManageSubscriptions(
      std::optional<WindowHandle>, ProviderCallback<void> completion) override {
    completion(StoreResult<void>::Success());
    return {};
  }

  ProviderCancelHandle PresentOfferCodeRedemption(
      std::optional<WindowHandle>, ProviderCallback<void> completion) override {
    completion(StoreResult<void>::Success());
    return {};
  }

  void CompletePurchaseCanceled() {
    if (auto cb = std::exchange(pending_completion_, {})) {
      cb(StoreResult<PurchaseOutcome>::Failure(StoreError{
          .code = StoreErrorCode::UserCanceled,
          .message = "Canceled by user",
          .provider_id = "delayed.mock",
      }));
    }
  }

private:
  ProviderCallback<PurchaseOutcome> pending_completion_;
};

void TestInstallValidationAndSelection() {
  {
    bool threw = false;
    try {
      const Application app{
          DummyApp,
          {.application_hooks = {MakeInstallHook({
               .enable_builtin_providers = false,
               .custom_providers = {{.provider_id = "", .priority = 1, .factory = [](Runtime&) { return nullptr; }}},
           })}},
      };
      TestRuntime runtime(app);
    } catch (const std::invalid_argument&) {
      threw = true;
    }
    Check(threw, "InstallWithOptions must reject empty provider_id.");
  }

  {
    bool threw = false;
    try {
      const Application app{
          DummyApp,
          {.application_hooks = {MakeInstallHook({
               .enable_builtin_providers = false,
               .provider_config = {{"", "value"}},
           })}},
      };
      TestRuntime runtime(app);
    } catch (const std::invalid_argument&) {
      threw = true;
    }
    Check(threw, "InstallWithOptions must reject empty provider_config keys.");
  }

  auto low = MakePopulatedMock("provider.low");
  auto high = MakePopulatedMock("provider.high");
  {
    const Application app{
        DummyApp,
        {.application_hooks = {MakeInstallHook({
             .enable_builtin_providers = false,
             .custom_providers = {low->MakeRegistration(10), high->MakeRegistration(50)},
         })}},
    };
    TestRuntime runtime(app);
    auto by_service = UseService<Store>();
    auto by_helper = UseStore();
    Check(by_service == by_helper, "UseService<Store>() and UseStore() must return the same instance.");

    auto caps = runtime.RunTask(by_helper->QueryCapabilitiesAsync());
    Check(caps.Succeeded(), "QueryCapabilitiesAsync must succeed.");
    Check(caps->provider_id == "provider.high", "Highest-priority provider must be selected by default.");
  }

  {
    const Application app{
        DummyApp,
        {.application_hooks = {MakeInstallHook({
             .preferred_provider_id = std::string("provider.low"),
             .enable_builtin_providers = false,
             .custom_providers = {low->MakeRegistration(10), high->MakeRegistration(50)},
         })}},
    };
    TestRuntime runtime(app);
    auto caps = runtime.RunTask(UseStore()->QueryCapabilitiesAsync());
    Check(caps.Succeeded() && caps->provider_id == "provider.low",
          "Explicit preferred_provider_id must override priority.");
  }

  {
    const Application app{
        DummyApp,
        {.application_hooks = {MakeInstallHook({
             .preferred_provider_id = std::string("missing.provider"),
             .enable_builtin_providers = false,
             .custom_providers = {low->MakeRegistration(10)},
         })}},
    };
    TestRuntime runtime(app);
    auto caps = runtime.RunTask(UseStore()->QueryCapabilitiesAsync());
    Check(caps.Succeeded() && caps->availability == StoreAvailability::NoProviderRegistered,
          "Missing preferred provider must report NoProviderRegistered.");
    auto products = runtime.RunTask(UseStore()->QueryProductsAsync(
        {.products = {{.id = "coins_100", .kind = ProductKind::Consumable}}}));
    Check(!products.Succeeded() && products.Error().code == StoreErrorCode::NoProvider,
          "Operations against a missing preferred provider must fail with NoProvider.");
  }
}

void TestProductQueryAndValidation() {
  auto mock = MakePopulatedMock();
  const Application app{
      DummyApp,
      {.application_hooks = {MakeInstallHook({
           .enable_builtin_providers = false,
           .custom_providers = {mock->MakeRegistration()},
       })}},
  };
  TestRuntime runtime(app);
  auto store = UseStore();

  auto empty_res = runtime.RunTask(store->QueryProductsAsync({}));
  Check(!empty_res.Succeeded() && empty_res.Error().code == StoreErrorCode::InvalidArgument,
        "Empty product query must fail with InvalidArgument.");

  auto dup_res = runtime.RunTask(store->QueryProductsAsync({
      .products = {
          {.id = "coins_100", .kind = ProductKind::Consumable},
          {.id = "coins_100", .kind = ProductKind::Consumable},
      },
  }));
  Check(!dup_res.Succeeded() && dup_res.Error().code == StoreErrorCode::InvalidArgument,
        "Duplicate product IDs must fail with InvalidArgument.");

  auto partial = runtime.RunTask(store->QueryProductsAsync({
      .products = {
          {.id = "coins_100", .kind = ProductKind::Consumable},
          {.id = "pro_monthly", .kind = ProductKind::AutoRenewableSubscription},
          {.id = "unknown_sku", .kind = ProductKind::NonConsumable},
      },
  }));
  Check(partial.Succeeded(), "Partial product query must succeed.");
  Check(partial->products.size() == 2, "Two valid products must be resolved.");
  Check(partial->invalid_product_ids.size() == 1 && partial->invalid_product_ids[0] == "unknown_sku",
        "Unknown SKU must appear in invalid_product_ids.");
  Check(partial->products[1].subscription.has_value() &&
            partial->products[1].subscription->offers.size() == 1,
        "Subscription offers must be preserved.");

  auto storefront = runtime.RunTask(store->QueryStorefrontAsync());
  Check(storefront.Succeeded() && storefront->country_code == "USA",
        "Storefront query must return mock storefront metadata.");
}

void TestAntiLossPurchaseAndFinishContract() {
  auto mock = MakePopulatedMock();
  Transaction seeded;
  seeded.provider_id = "mock.store";
  seeded.transaction_id = "crash_tx_1";
  seeded.original_transaction_id = "crash_tx_1";
  seeded.product_id = "coins_100";
  seeded.product_kind = ProductKind::Consumable;
  seeded.status = TransactionStatus::Purchased;
  seeded.requires_finish = true;
  seeded.verification.token = "tok_crash_tx_1";
  mock->SeedUnfinishedTransaction(seeded);

  const Application app{
      DummyApp,
      {.application_hooks = {MakeInstallHook({
           .enable_builtin_providers = false,
           .custom_providers = {mock->MakeRegistration()},
       })}},
  };
  TestRuntime runtime(app);
  auto store = UseStore();

  auto bad_obs = store->ObserveTransactions({});
  Check(!bad_obs.Succeeded() && bad_obs.Error().code == StoreErrorCode::InvalidArgument,
        "Empty observer callback must fail with InvalidArgument.");

  std::vector<Transaction> observed;
  auto sub_res = store->ObserveTransactions([&observed](StoreResult<TransactionUpdate> update) {
    if (update.Succeeded()) {
      observed.push_back(update->transaction);
    }
  });
  Check(sub_res.Succeeded(), "ObserveTransactions must succeed.");
  TransactionSubscription sub = std::move(sub_res).Value();
  runtime.Pump();

  Check(observed.size() == 1 && observed[0].transaction_id == "crash_tx_1",
        "Startup observer must replay seeded unfinished transactions.");

  mock->SetNextFinishError(StoreError{
      .code = StoreErrorCode::NetworkError,
      .message = "Temporary network error",
      .is_retryable = true,
  });
  auto failed_finish = runtime.RunTask(store->FinishTransactionAsync(observed[0]));
  Check(!failed_finish.Succeeded() && failed_finish.Error().code == StoreErrorCode::NetworkError &&
            failed_finish.Error().is_retryable,
        "Transient FinishTransaction error must propagate.");

  auto still_unfinished = runtime.RunTask(store->QueryUnfinishedTransactionsAsync());
  Check(still_unfinished.Succeeded() && still_unfinished->size() == 1,
        "Failed FinishTransaction must keep the transaction in the unfinished queue.");

  auto ok_finish = runtime.RunTask(store->FinishTransactionAsync(observed[0]));
  Check(ok_finish.Succeeded(), "Retried FinishTransactionAsync must succeed.");
  Check(mock->FinishCount(FinishMode::Consume) == 1,
        "FinishMode::Auto for Consumable must invoke Consume.");

  auto idempotent_finish = runtime.RunTask(store->FinishTransactionAsync(observed[0]));
  Check(idempotent_finish.Succeeded(), "Duplicate FinishTransactionAsync must succeed idempotently.");

  auto non_consumable = runtime.RunTask(store->PurchaseAsync({
      .product_id = "remove_ads",
      .product_kind = ProductKind::NonConsumable,
      .account_token = "550e8400-e29b-41d4-a716-446655440000",
  }));
  Check(non_consumable.Succeeded() && non_consumable->status == PurchaseStatus::Purchased &&
            non_consumable->transaction.requires_finish,
        "Non-consumable purchase must return Purchased with requires_finish == true.");
  Check(non_consumable->transaction.account_token == "550e8400-e29b-41d4-a716-446655440000",
        "account_token must round-trip in Transaction.");

  auto ack_res = runtime.RunTask(store->FinishTransactionAsync(non_consumable->transaction));
  Check(ack_res.Succeeded(), "Finishing non-consumable must succeed.");
  Check(mock->FinishCount(FinishMode::Acknowledge) == 1,
        "FinishMode::Auto for NonConsumable must invoke Acknowledge.");

  auto ents = runtime.RunTask(store->QueryEntitlementsAsync());
  Check(ents.Succeeded() && ents->size() == 1 && ents->at(0).product_id == "remove_ads",
        "Acknowledged non-consumable must appear in entitlements.");

  auto dup_buy = runtime.RunTask(store->PurchaseAsync({
      .product_id = "remove_ads",
      .product_kind = ProductKind::NonConsumable,
  }));
  Check(!dup_buy.Succeeded() && dup_buy.Error().code == StoreErrorCode::AlreadyOwned,
        "Repurchasing an owned non-consumable must report AlreadyOwned.");

  auto restored = runtime.RunTask(store->RestorePurchasesAsync());
  Check(restored.Succeeded() && restored->size() == 1 && mock->RestoreCount() == 1,
        "RestorePurchasesAsync must return active entitlements.");

  sub.Stop();
}

void TestPendingSettlementRevocationAndBusyGuard() {
  {
    auto mock = MakePopulatedMock();
    mock->SetPurchasePendingMode(true);

    const Application app{
        DummyApp,
        {.application_hooks = {MakeInstallHook({
             .enable_builtin_providers = false,
             .custom_providers = {mock->MakeRegistration()},
         })}},
    };
    TestRuntime runtime(app);
    auto store = UseStore();

    std::vector<Transaction> events;
    auto sub_res = store->ObserveTransactions([&events](StoreResult<TransactionUpdate> update) {
      if (update.Succeeded()) {
        events.push_back(update->transaction);
      }
    });
    Check(sub_res.Succeeded(), "ObserveTransactions must succeed.");
    TransactionSubscription sub = std::move(sub_res).Value();

    auto pending = runtime.RunTask(store->PurchaseAsync({
        .product_id = "pro_monthly",
        .product_kind = ProductKind::AutoRenewableSubscription,
        .offer_token = "offer_pro_trial",
    }));
    Check(pending.Succeeded() && pending->status == PurchaseStatus::Pending &&
              !pending->transaction.requires_finish,
          "Pending purchase must report PurchaseStatus::Pending.");

    auto bad_finish = runtime.RunTask(store->FinishTransactionAsync(pending->transaction));
    Check(!bad_finish.Succeeded() && bad_finish.Error().code == StoreErrorCode::InvalidArgument,
          "Finishing a Pending transaction must fail with InvalidArgument.");

    Check(mock->SettlePendingTransaction(pending->transaction.transaction_id),
          "SettlePendingTransaction must locate the pending order.");
    runtime.Pump();
    Check(!events.empty() && events.back().status == TransactionStatus::Purchased,
          "Settled pending transaction must be pushed to ObserveTransactions.");

    auto ack_sub = runtime.RunTask(store->FinishTransactionAsync(events.back()));
    Check(ack_sub.Succeeded(), "Finishing settled subscription must succeed.");

    Transaction revoked = events.back();
    revoked.status = TransactionStatus::Revoked;
    revoked.requires_finish = false;
    revoked.revocation_time = std::chrono::system_clock::now();
    mock->EmitExternalTransaction(revoked);
    runtime.Pump();
    Check(events.back().status == TransactionStatus::Revoked, "Revoked transaction must be delivered.");

    auto finish_revoked = runtime.RunTask(store->FinishTransactionAsync(revoked));
    Check(!finish_revoked.Succeeded() && finish_revoked.Error().code == StoreErrorCode::InvalidArgument,
          "Finishing a Revoked transaction must fail with InvalidArgument.");

    auto ents_after_revoke = runtime.RunTask(store->QueryEntitlementsAsync());
    Check(ents_after_revoke.Succeeded() && ents_after_revoke->empty(),
          "Revocation must remove the entitlement.");

    auto manage_res = runtime.RunTask(store->ShowManageSubscriptionsAsync());
    auto redeem_res = runtime.RunTask(store->PresentOfferCodeRedemptionAsync());
    Check(manage_res.Succeeded() && redeem_res.Succeeded(),
          "Auxiliary store UI helpers must succeed when supported.");

    sub.Stop();
  }

  auto delayed = std::make_shared<DelayedPurchaseProvider>();
  const Application busy_app{
      DummyApp,
      {.application_hooks = {MakeInstallHook({
           .enable_builtin_providers = false,
           .custom_providers = {{
               .provider_id = "delayed.mock",
               .priority = 100,
               .factory = [delayed](Runtime&) -> std::shared_ptr<StoreProvider> { return delayed; },
           }},
       })}},
  };
  TestRuntime busy_runtime(busy_app);
  auto busy_store = UseStore();
  auto scope = UseApplicationTaskScope();
  std::optional<StoreResult<PurchaseOutcome>> first_outcome;
  scope.Launch([busy_store, &first_outcome]() -> Task<void> {
    first_outcome.emplace(co_await busy_store->PurchaseAsync({
        .product_id = "coins_100",
        .product_kind = ProductKind::Consumable,
    }));
  });
  busy_runtime.Pump();

  auto second_outcome = busy_runtime.RunTask(busy_store->PurchaseAsync({
      .product_id = "coins_100",
      .product_kind = ProductKind::Consumable,
  }));
  Check(!second_outcome.Succeeded() && second_outcome.Error().code == StoreErrorCode::Busy,
        "Overlapping interactive PurchaseAsync must fail with Busy.");

  delayed->CompletePurchaseCanceled();
  busy_runtime.Pump();
  Check(first_outcome.has_value() && !first_outcome->Succeeded() &&
            first_outcome->Error().code == StoreErrorCode::UserCanceled,
        "First purchase must resolve with UserCanceled.");
}

void TestRuntimeShutdownReturnsClosed() {
  auto mock = MakePopulatedMock();
  const Application app{
      DummyApp,
      {.application_hooks = {MakeInstallHook({
           .enable_builtin_providers = false,
           .custom_providers = {mock->MakeRegistration()},
       })}},
  };
  TestRuntime runtime(app);
  auto store = UseStore();
  runtime.Shutdown();

  auto sub = store->ObserveTransactions([](StoreResult<TransactionUpdate>) {});
  Check(!sub.Succeeded() && sub.Error().code == StoreErrorCode::Closed,
        "ObserveTransactions after runtime shutdown must fail with Closed.");
}

} // namespace

int main() {
  try {
    TestInstallValidationAndSelection();
    TestProductQueryAndValidation();
    TestAntiLossPurchaseAndFinishContract();
    TestPendingSettlementRevocationAndBusyGuard();
    TestRuntimeShutdownReturnsClosed();
    std::cout << "inapppurchase_contract_tests passed.\n";
    return 0;
  } catch (const std::exception& ex) {
    std::cerr << "inapppurchase_contract_tests failed: " << ex.what() << "\n";
    return 1;
  }
}
