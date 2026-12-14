#include "inapppurchase_internal.h"

#include <chrono>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace huxerui::inapppurchase {

MockStoreProvider::MockStoreProvider(std::string provider_id, std::string display_name)
    : provider_id_(std::move(provider_id)) {
  capabilities_.availability = StoreAvailability::Available;
  capabilities_.provider_id = provider_id_;
  capabilities_.provider_display_name = std::move(display_name);
  capabilities_.supports_consumables = true;
  capabilities_.supports_non_consumables = true;
  capabilities_.supports_auto_renewable_subscriptions = true;
  capabilities_.supports_non_renewable_subscriptions = true;
  capabilities_.supports_subscription_offers = true;
  capabilities_.supports_subscription_change = true;
  capabilities_.supports_restore_purchases = true;
  capabilities_.supports_pending_transactions = true;
  capabilities_.supports_quantity = true;
  capabilities_.supports_account_token = true;
  capabilities_.supports_manage_subscriptions_ui = true;
  capabilities_.supports_offer_code_redemption_ui = true;
  capabilities_.supports_storefront_query = true;

  storefront_.country_code = "USA";
  storefront_.currency_code = "USD";
}

ProviderRegistration MockStoreProvider::MakeRegistration(std::int32_t priority) {
  auto self = shared_from_this();
  return ProviderRegistration{
      .provider_id = provider_id_,
      .priority = priority,
      .factory = [self](Runtime&) -> std::shared_ptr<StoreProvider> { return self; },
  };
}

void MockStoreProvider::SetCapabilities(StoreCapabilities capabilities) {
  std::lock_guard lock(mutex_);
  capabilities_ = std::move(capabilities);
}

void MockStoreProvider::SetStorefront(StorefrontInfo storefront) {
  std::lock_guard lock(mutex_);
  storefront_ = std::move(storefront);
}

void MockStoreProvider::UpsertProduct(Product product) {
  std::lock_guard lock(mutex_);
  catalog_[product.id] = std::move(product);
}

void MockStoreProvider::SetNextPurchaseError(std::optional<StoreError> error) {
  std::lock_guard lock(mutex_);
  next_purchase_error_ = std::move(error);
}

void MockStoreProvider::SetPurchasePendingMode(bool pending) {
  std::lock_guard lock(mutex_);
  purchase_pending_mode_ = pending;
}

void MockStoreProvider::SetNextFinishError(std::optional<StoreError> error) {
  std::lock_guard lock(mutex_);
  next_finish_error_ = std::move(error);
}

void MockStoreProvider::SeedUnfinishedTransaction(Transaction transaction) {
  std::lock_guard lock(mutex_);
  transaction.requires_finish = true;
  unfinished_[transaction.transaction_id] = std::move(transaction);
}

bool MockStoreProvider::SettlePendingTransaction(const std::string& transaction_id) {
  ProviderTransactionSink sink;
  Transaction settled;
  {
    std::lock_guard lock(mutex_);
    const auto it = pending_.find(transaction_id);
    if (it == pending_.end()) {
      return false;
    }
    settled = std::move(it->second);
    pending_.erase(it);
    settled.status = TransactionStatus::Purchased;
    settled.requires_finish = true;
    settled.purchase_time = std::chrono::system_clock::now();
    unfinished_[settled.transaction_id] = settled;
    sink = observer_sink_;
  }
  if (sink) {
    sink(StoreResult<TransactionUpdate>::Success(TransactionUpdate{.transaction = std::move(settled)}));
  }
  return true;
}

void MockStoreProvider::EmitExternalTransaction(Transaction transaction) {
  ProviderTransactionSink sink;
  {
    std::lock_guard lock(mutex_);
    if (transaction.status == TransactionStatus::Purchased && transaction.requires_finish) {
      unfinished_[transaction.transaction_id] = transaction;
    } else if (transaction.status == TransactionStatus::Revoked) {
      unfinished_.erase(transaction.transaction_id);
      entitlements_.erase(transaction.product_id);
    }
    sink = observer_sink_;
  }
  if (sink) {
    sink(StoreResult<TransactionUpdate>::Success(TransactionUpdate{.transaction = std::move(transaction)}));
  }
}

void MockStoreProvider::EmitObserverError(StoreError error) {
  ProviderTransactionSink sink;
  {
    std::lock_guard lock(mutex_);
    sink = observer_sink_;
  }
  if (sink) {
    sink(StoreResult<TransactionUpdate>::Failure(std::move(error)));
  }
}

std::uint64_t MockStoreProvider::FinishCount(FinishMode mode) const {
  std::lock_guard lock(mutex_);
  return mode == FinishMode::Consume ? consume_count_ : acknowledge_count_;
}

std::uint64_t MockStoreProvider::RestoreCount() const {
  std::lock_guard lock(mutex_);
  return restore_count_;
}

std::string MockStoreProvider::ProviderId() const { return provider_id_; }

ProviderCancelHandle MockStoreProvider::QueryCapabilities(ProviderCallback<StoreCapabilities> completion) {
  StoreCapabilities snapshot;
  {
    std::lock_guard lock(mutex_);
    snapshot = capabilities_;
  }
  completion(StoreResult<StoreCapabilities>::Success(std::move(snapshot)));
  return {};
}

ProviderCancelHandle MockStoreProvider::QueryStorefront(ProviderCallback<StorefrontInfo> completion) {
  StorefrontInfo snapshot;
  bool supported = false;
  {
    std::lock_guard lock(mutex_);
    snapshot = storefront_;
    supported = capabilities_.supports_storefront_query;
  }
  if (!supported) {
    completion(StoreResult<StorefrontInfo>::Failure(
        detail::MakeError(StoreErrorCode::Unsupported, "Storefront query is unsupported", provider_id_)));
    return {};
  }
  completion(StoreResult<StorefrontInfo>::Success(std::move(snapshot)));
  return {};
}

ProviderCancelHandle MockStoreProvider::QueryProducts(
    ProductQuery query, ProviderCallback<ProductQueryResult> completion) {
  ProductQueryResult result;
  {
    std::lock_guard lock(mutex_);
    for (const auto& descriptor : query.products) {
      const auto it = catalog_.find(descriptor.id);
      if (it == catalog_.end()) {
        result.invalid_product_ids.push_back(descriptor.id);
      } else {
        result.products.push_back(it->second);
      }
    }
  }
  completion(StoreResult<ProductQueryResult>::Success(std::move(result)));
  return {};
}

ProviderCancelHandle MockStoreProvider::Purchase(
    PurchaseRequest request, ProviderCallback<PurchaseOutcome> completion) {
  ProviderTransactionSink sink;
  StoreResult<PurchaseOutcome> result = StoreResult<PurchaseOutcome>::Failure(
      detail::MakeError(StoreErrorCode::PlatformFailure, "Uninitialized mock purchase", provider_id_));
  std::optional<Transaction> notify_tx;

  {
    std::lock_guard lock(mutex_);
    if (next_purchase_error_.has_value()) {
      auto err = std::move(*next_purchase_error_);
      next_purchase_error_.reset();
      if (err.provider_id.empty()) {
        err.provider_id = provider_id_;
      }
      result = StoreResult<PurchaseOutcome>::Failure(std::move(err));
    } else if (catalog_.find(request.product_id) == catalog_.end()) {
      result = StoreResult<PurchaseOutcome>::Failure(detail::MakeError(
          StoreErrorCode::ProductNotFound,
          "Product not found in mock catalog: " + request.product_id,
          provider_id_));
    } else if (request.product_kind != ProductKind::Consumable &&
               entitlements_.find(request.product_id) != entitlements_.end()) {
      result = StoreResult<PurchaseOutcome>::Failure(detail::MakeError(
          StoreErrorCode::AlreadyOwned,
          "Product is already owned: " + request.product_id,
          provider_id_));
    } else {
      const auto& product = catalog_.at(request.product_id);
      const std::string tx_id = "mock_tx_" + std::to_string(sequence_++);
      Transaction tx;
      tx.provider_id = provider_id_;
      tx.transaction_id = tx_id;
      tx.original_transaction_id = tx_id;
      tx.product_id = product.id;
      tx.product_kind = product.kind;
      tx.quantity = request.quantity;
      tx.environment = StoreEnvironment::LocalTest;
      tx.ownership = OwnershipKind::Purchased;
      tx.account_token = request.account_token;
      tx.verification.format = VerificationFormat::OpaqueProviderPayload;
      tx.verification.token = "tok_" + tx_id;
      tx.verification.signed_data = "{\"transactionId\":\"" + tx_id + "\",\"productId\":\"" + product.id + "\"}";
      tx.verification.signature = "sig_" + tx_id;
      tx.verification.signature_algorithm = "MOCK-HMAC-SHA256";
      tx.verification.local_verification = LocalVerificationStatus::VerifiedByStoreSdk;

      if (purchase_pending_mode_) {
        tx.status = TransactionStatus::Pending;
        tx.requires_finish = false;
        pending_[tx.transaction_id] = tx;
        notify_tx = tx;
        result = StoreResult<PurchaseOutcome>::Success(PurchaseOutcome{
            .status = PurchaseStatus::Pending,
            .transaction = std::move(tx),
        });
      } else {
        tx.status = TransactionStatus::Purchased;
        tx.purchase_time = std::chrono::system_clock::now();
        if (product.kind == ProductKind::AutoRenewableSubscription ||
            product.kind == ProductKind::NonRenewableSubscription) {
          tx.expiration_time = *tx.purchase_time + std::chrono::hours(24 * 30);
        }
        tx.requires_finish = true;
        unfinished_[tx.transaction_id] = tx;
        notify_tx = tx;
        result = StoreResult<PurchaseOutcome>::Success(PurchaseOutcome{
            .status = PurchaseStatus::Purchased,
            .transaction = std::move(tx),
        });
      }
      sink = observer_sink_;
    }
  }

  completion(std::move(result));
  if (sink && notify_tx.has_value()) {
    sink(StoreResult<TransactionUpdate>::Success(TransactionUpdate{.transaction = std::move(*notify_tx)}));
  }
  return {};
}

StoreResult<ProviderCancelHandle> MockStoreProvider::StartObservingTransactions(ProviderTransactionSink sink) {
  std::vector<Transaction> replay;
  {
    std::lock_guard lock(mutex_);
    observer_sink_ = sink;
    replay.reserve(unfinished_.size());
    for (const auto& [id, tx] : unfinished_) {
      replay.push_back(tx);
    }
  }
  for (auto& tx : replay) {
    sink(StoreResult<TransactionUpdate>::Success(TransactionUpdate{.transaction = std::move(tx)}));
  }
  return StoreResult<ProviderCancelHandle>::Success([weak = weak_from_this()] {
    if (auto self = weak.lock()) {
      std::lock_guard lock(self->mutex_);
      self->observer_sink_ = {};
    }
  });
}

ProviderCancelHandle MockStoreProvider::QueryUnfinishedTransactions(
    ProviderCallback<std::vector<Transaction>> completion) {
  std::vector<Transaction> items;
  {
    std::lock_guard lock(mutex_);
    items.reserve(unfinished_.size());
    for (const auto& [id, tx] : unfinished_) {
      items.push_back(tx);
    }
  }
  completion(StoreResult<std::vector<Transaction>>::Success(std::move(items)));
  return {};
}

ProviderCancelHandle MockStoreProvider::FinishTransaction(
    Transaction transaction, FinishMode resolved_mode, ProviderCallback<void> completion) {
  StoreResult<void> result = StoreResult<void>::Success();
  {
    std::lock_guard lock(mutex_);
    if (next_finish_error_.has_value()) {
      auto err = std::move(*next_finish_error_);
      next_finish_error_.reset();
      if (err.provider_id.empty()) {
        err.provider_id = provider_id_;
      }
      result = StoreResult<void>::Failure(std::move(err));
    } else {
      const auto it = unfinished_.find(transaction.transaction_id);
      if (it != unfinished_.end()) {
        Transaction finished = std::move(it->second);
        unfinished_.erase(it);
        if (resolved_mode == FinishMode::Consume) {
          ++consume_count_;
        } else {
          ++acknowledge_count_;
          if (finished.product_kind != ProductKind::Consumable) {
            Entitlement entitlement;
            entitlement.provider_id = provider_id_;
            entitlement.product_id = finished.product_id;
            entitlement.product_kind = finished.product_kind;
            entitlement.transaction_id = finished.transaction_id;
            entitlement.original_transaction_id = finished.original_transaction_id;
            entitlement.ownership = finished.ownership;
            entitlement.environment = finished.environment;
            entitlement.purchase_time = finished.purchase_time;
            entitlement.expiration_time = finished.expiration_time;
            if (finished.product_kind == ProductKind::AutoRenewableSubscription) {
              entitlement.auto_renew_enabled = true;
            }
            entitlement.verification = finished.verification;
            entitlements_[entitlement.product_id] = std::move(entitlement);
          }
        }
      }
    }
  }
  completion(std::move(result));
  return {};
}

ProviderCancelHandle MockStoreProvider::QueryEntitlements(ProviderCallback<std::vector<Entitlement>> completion) {
  std::vector<Entitlement> items;
  {
    std::lock_guard lock(mutex_);
    items.reserve(entitlements_.size());
    for (const auto& [id, ent] : entitlements_) {
      items.push_back(ent);
    }
  }
  completion(StoreResult<std::vector<Entitlement>>::Success(std::move(items)));
  return {};
}

ProviderCancelHandle MockStoreProvider::RestorePurchases(ProviderCallback<std::vector<Entitlement>> completion) {
  std::vector<Entitlement> items;
  {
    std::lock_guard lock(mutex_);
    ++restore_count_;
    items.reserve(entitlements_.size());
    for (const auto& [id, ent] : entitlements_) {
      items.push_back(ent);
    }
  }
  completion(StoreResult<std::vector<Entitlement>>::Success(std::move(items)));
  return {};
}

ProviderCancelHandle MockStoreProvider::ShowManageSubscriptions(
    std::optional<WindowHandle>, ProviderCallback<void> completion) {
  bool supported = false;
  {
    std::lock_guard lock(mutex_);
    supported = capabilities_.supports_manage_subscriptions_ui;
  }
  if (!supported) {
    completion(StoreResult<void>::Failure(
        detail::MakeError(StoreErrorCode::Unsupported, "Manage subscriptions UI is unsupported", provider_id_)));
    return {};
  }
  completion(StoreResult<void>::Success());
  return {};
}

ProviderCancelHandle MockStoreProvider::PresentOfferCodeRedemption(
    std::optional<WindowHandle>, ProviderCallback<void> completion) {
  bool supported = false;
  {
    std::lock_guard lock(mutex_);
    supported = capabilities_.supports_offer_code_redemption_ui;
  }
  if (!supported) {
    completion(StoreResult<void>::Failure(
        detail::MakeError(StoreErrorCode::Unsupported, "Offer code redemption UI is unsupported", provider_id_)));
    return {};
  }
  completion(StoreResult<void>::Success());
  return {};
}

void MockStoreProvider::Shutdown() noexcept {
  std::lock_guard lock(mutex_);
  observer_sink_ = {};
}

} // namespace huxerui::inapppurchase
