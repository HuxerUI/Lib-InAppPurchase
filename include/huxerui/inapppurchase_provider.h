#pragma once

/// @file
/// @brief Pluggable C++ StoreProvider Service Provider Interface (SPI) and test mock provider for Lib-InAppPurchase.
///
/// Include <huxerui/inapppurchase_provider.h> when implementing a custom C++ store backend (such as a desktop store
/// adapter, third-party channel bridge, or deterministic test double) and register it through
/// InstallOptions::custom_providers.

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <huxerui/inapppurchase.h>

namespace huxerui::inapppurchase {

/// @brief Cancellation callback returned by asynchronous StoreProvider operations.
///
/// Invoked at most once on the application thread if the awaiting huxerui::Task is canceled before completion.
/// May be empty when the underlying store API does not support cancellation. Must not throw.
using ProviderCancelHandle = std::function<void()>;

/// @brief Completion callback invoked by a StoreProvider once an asynchronous request settles.
///
/// May be invoked from any thread; the core Store service marshals delivery back onto the owning application thread.
/// @tparam T Owned success value type, or void.
template <class T> using ProviderCallback = std::function<void(StoreResult<T>)>;

/// @brief Host callback passed to StoreProvider::StartObservingTransactions() to push asynchronous updates.
///
/// May be invoked from any thread; the core Store service dispatches updates sequentially on the application thread.
using ProviderTransactionSink = std::function<void(StoreResult<TransactionUpdate>)>;

/// @brief Abstract Service Provider Interface implemented by built-in and custom store backends.
///
/// All request entry points are called on the application thread. Providers may execute store I/O on background queues
/// and invoke completion callbacks or the transaction sink from any thread. Providers must never automatically call
/// native finish/consume/acknowledge APIs on behalf of the application; finalization occurs strictly in
/// FinishTransaction().
class StoreProvider {
public:
  virtual ~StoreProvider() = default;

  /// @brief Returns the stable UTF-8 identifier of this provider (for example, kProviderAppleStoreKit2).
  /// @return Non-empty provider identifier matching its registration.
  virtual std::string ProviderId() const = 0;

  /// @brief Queries current runtime availability and feature support without presenting store UI.
  /// @param completion Callback invoked once with StoreCapabilities or a StoreError.
  /// @return Optional cancellation callback.
  virtual ProviderCancelHandle QueryCapabilities(ProviderCallback<StoreCapabilities> completion) = 0;

  /// @brief Queries storefront country and currency metadata for the active store account.
  /// @param completion Callback invoked once with StorefrontInfo or a StoreError.
  /// @return Optional cancellation callback.
  virtual ProviderCancelHandle QueryStorefront(ProviderCallback<StorefrontInfo> completion) = 0;

  /// @brief Queries localized product metadata, prices, and subscription offers for validated product descriptors.
  /// @param query Validated non-empty ProductQuery with unique SKU identifiers.
  /// @param completion Callback invoked once with ProductQueryResult or a StoreError.
  /// @return Optional cancellation callback.
  virtual ProviderCancelHandle QueryProducts(ProductQuery query, ProviderCallback<ProductQueryResult> completion) = 0;

  /// @brief Initiates a native purchase flow for the validated request.
  /// @param request Validated purchase request.
  /// @param completion Callback invoked once with PurchaseOutcome or a StoreError (including UserCanceled).
  /// @return Optional cancellation callback.
  virtual ProviderCancelHandle Purchase(PurchaseRequest request, ProviderCallback<PurchaseOutcome> completion) = 0;

  /// @brief Activates the provider's continuous transaction observer and replays unfinished transactions.
  ///
  /// Called once when the first application observer attaches, and stopped via the returned handle when the last
  /// observer detaches or the Runtime shuts down.
  /// @param sink Callback receiving transaction updates or asynchronous provider errors from any thread.
  /// @return Cancellation handle that stops native observation, or a synchronous admission StoreError.
  virtual StoreResult<ProviderCancelHandle> StartObservingTransactions(ProviderTransactionSink sink) = 0;

  /// @brief Queries all transactions still awaiting explicit FinishTransaction().
  /// @param completion Callback invoked once with unfinished Transaction entries or a StoreError.
  /// @return Optional cancellation callback.
  virtual ProviderCancelHandle QueryUnfinishedTransactions(
      ProviderCallback<std::vector<Transaction>> completion) = 0;

  /// @brief Explicitly finishes, consumes, or acknowledges a verified transaction.
  ///
  /// Must behave idempotently if the transaction has already been finished.
  /// @param transaction Verified Purchased or Restored transaction snapshot.
  /// @param resolved_mode Resolved FinishMode (never FinishMode::Auto; always Consume or Acknowledge).
  /// @param completion Callback invoked once with void success or a StoreError.
  /// @return Optional cancellation callback.
  virtual ProviderCancelHandle FinishTransaction(
      Transaction transaction, FinishMode resolved_mode, ProviderCallback<void> completion) = 0;

  /// @brief Queries currently active non-consumable and subscription entitlements.
  /// @param completion Callback invoked once with active Entitlement entries or a StoreError.
  /// @return Optional cancellation callback.
  virtual ProviderCancelHandle QueryEntitlements(ProviderCallback<std::vector<Entitlement>> completion) = 0;

  /// @brief Synchronizes historical purchases across devices and returns active entitlements.
  /// @param completion Callback invoked once with restored active Entitlement entries or a StoreError.
  /// @return Optional cancellation callback.
  virtual ProviderCancelHandle RestorePurchases(ProviderCallback<std::vector<Entitlement>> completion) = 0;

  /// @brief Presents the native subscription management UI when supported.
  /// @param owner Optional originating HuxerUI window anchor.
  /// @param completion Callback invoked once with void success or StoreErrorCode::Unsupported / another StoreError.
  /// @return Optional cancellation callback.
  virtual ProviderCancelHandle ShowManageSubscriptions(
      std::optional<WindowHandle> owner, ProviderCallback<void> completion) = 0;

  /// @brief Presents the native offer code redemption sheet when supported.
  /// @param owner Optional originating HuxerUI window anchor.
  /// @param completion Callback invoked once with void success or StoreErrorCode::Unsupported / another StoreError.
  /// @return Optional cancellation callback.
  virtual ProviderCancelHandle PresentOfferCodeRedemption(
      std::optional<WindowHandle> owner, ProviderCallback<void> completion) = 0;

  /// @brief Retires native listeners and cancels in-flight work during Runtime shutdown.
  virtual void Shutdown() noexcept {}
};

/// @brief Deterministic in-memory StoreProvider for contract tests, CI verification, and local preview simulations.
///
/// Simulates product catalogs, immediate and pending purchases, unfinished transaction replay across observer
/// attachments, explicit consumption and acknowledgement, renewals, revocations, purchase restoration, and scripted
/// error injection without touching a live app store.
///
/// @code{.cpp}
/// using namespace huxerui::inapppurchase;
///
/// auto mock = std::make_shared<MockStoreProvider>();
/// mock->UpsertProduct({
///     .id = "coins_100",
///     .kind = ProductKind::Consumable,
///     .title = "100 Coins",
///     .description = "In-game currency pack",
///     .price = {.amount_micros = 990000, .currency_code = "USD", .formatted = "$0.99"},
/// });
///
/// InstallOptions options{
///     .enable_builtin_providers = false,
///     .custom_providers = {mock->MakeRegistration()},
/// };
/// @endcode
class MockStoreProvider final : public StoreProvider, public std::enable_shared_from_this<MockStoreProvider> {
public:
  /// @brief Constructs a mock provider with full capabilities enabled in StoreEnvironment::LocalTest.
  /// @param provider_id Provider identifier reported in capabilities, transactions, and errors.
  /// @param display_name Human-readable provider label reported in StoreCapabilities::provider_display_name.
  explicit MockStoreProvider(
      std::string provider_id = "mock.store", std::string display_name = "Mock Store");

  /// @brief Builds a ProviderRegistration referencing this mock instance for InstallOptions::custom_providers.
  /// @param priority Selection priority relative to other registered providers.
  /// @return Registration entry that returns this shared mock provider instance.
  /// @pre This MockStoreProvider must be managed by std::shared_ptr.
  ProviderRegistration MakeRegistration(std::int32_t priority = 100);

  /// @brief Replaces the capability snapshot returned by QueryCapabilities().
  /// @param capabilities Capability flags to advertise.
  void SetCapabilities(StoreCapabilities capabilities);

  /// @brief Configures storefront metadata returned by QueryStorefront().
  /// @param storefront Storefront country and currency snapshot.
  void SetStorefront(StorefrontInfo storefront);

  /// @brief Inserts or updates one product in the simulated store catalog.
  /// @param product Product metadata, localized price, and optional subscription offers.
  void UpsertProduct(Product product);

  /// @brief Injects a one-shot error for the next Purchase() call.
  /// @param error Error returned by the next purchase, or std::nullopt to clear.
  void SetNextPurchaseError(std::optional<StoreError> error);

  /// @brief Controls whether subsequent Purchase() calls settle immediately or return PurchaseStatus::Pending.
  /// @param pending When true, Purchase() yields PurchaseStatus::Pending until SettlePendingTransaction() is called.
  void SetPurchasePendingMode(bool pending);

  /// @brief Injects a one-shot error for the next FinishTransaction() call.
  /// @param error Error returned by the next finish call, or std::nullopt to clear.
  void SetNextFinishError(std::optional<StoreError> error);

  /// @brief Seeds an unfinished transaction prior to subscription to test crash recovery and startup replay.
  /// @param transaction Unfinished transaction to retain in the store queue.
  void SeedUnfinishedTransaction(Transaction transaction);

  /// @brief Transitions a previously Pending transaction to Purchased and pushes an update to active observers.
  /// @param transaction_id Identifier of the pending transaction to settle.
  /// @return True if a matching pending transaction was found and settled; false otherwise.
  bool SettlePendingTransaction(const std::string& transaction_id);

  /// @brief Emits an external transaction update (such as a subscription renewal or revocation) to active observers.
  /// @param transaction Transaction snapshot to store and broadcast.
  void EmitExternalTransaction(Transaction transaction);

  /// @brief Emits an asynchronous error to active ObserveTransactions() callbacks.
  /// @param error Error to deliver to observers.
  void EmitObserverError(StoreError error);

  /// @brief Returns the total number of times FinishTransaction() succeeded for a given mode.
  /// @param mode FinishMode::Consume or FinishMode::Acknowledge.
  /// @return Cumulative count of completed finish operations for `mode`.
  std::uint64_t FinishCount(FinishMode mode) const;

  /// @brief Returns how many times RestorePurchases() was invoked.
  /// @return Cumulative restore invocation count.
  std::uint64_t RestoreCount() const;

  std::string ProviderId() const override;
  ProviderCancelHandle QueryCapabilities(ProviderCallback<StoreCapabilities> completion) override;
  ProviderCancelHandle QueryStorefront(ProviderCallback<StorefrontInfo> completion) override;
  ProviderCancelHandle QueryProducts(
      ProductQuery query, ProviderCallback<ProductQueryResult> completion) override;
  ProviderCancelHandle Purchase(PurchaseRequest request, ProviderCallback<PurchaseOutcome> completion) override;
  StoreResult<ProviderCancelHandle> StartObservingTransactions(ProviderTransactionSink sink) override;
  ProviderCancelHandle QueryUnfinishedTransactions(
      ProviderCallback<std::vector<Transaction>> completion) override;
  ProviderCancelHandle FinishTransaction(
      Transaction transaction, FinishMode resolved_mode, ProviderCallback<void> completion) override;
  ProviderCancelHandle QueryEntitlements(ProviderCallback<std::vector<Entitlement>> completion) override;
  ProviderCancelHandle RestorePurchases(ProviderCallback<std::vector<Entitlement>> completion) override;
  ProviderCancelHandle ShowManageSubscriptions(
      std::optional<WindowHandle> owner, ProviderCallback<void> completion) override;
  ProviderCancelHandle PresentOfferCodeRedemption(
      std::optional<WindowHandle> owner, ProviderCallback<void> completion) override;
  void Shutdown() noexcept override;

private:
  struct MockRecord;

  mutable std::mutex mutex_;
  std::string provider_id_;
  StoreCapabilities capabilities_;
  StorefrontInfo storefront_;
  std::map<std::string, Product> catalog_;
  std::map<std::string, Transaction> unfinished_;
  std::map<std::string, Transaction> pending_;
  std::map<std::string, Entitlement> entitlements_;
  std::optional<StoreError> next_purchase_error_;
  std::optional<StoreError> next_finish_error_;
  bool purchase_pending_mode_ = false;
  std::uint64_t sequence_ = 1;
  std::uint64_t consume_count_ = 0;
  std::uint64_t acknowledge_count_ = 0;
  std::uint64_t restore_count_ = 0;
  ProviderTransactionSink observer_sink_;
};

} // namespace huxerui::inapppurchase
