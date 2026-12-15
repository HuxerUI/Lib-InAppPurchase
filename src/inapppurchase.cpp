#include "inapppurchase_internal.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <huxerui/platform_registry.h>

namespace huxerui::inapppurchase::detail {

namespace {

constexpr char kProviderModuleName[] = "inapppurchase/Provider";

bool ContainsNullByte(std::string_view value) noexcept {
  return value.find('\0') != std::string_view::npos;
}

std::optional<StoreError> ValidateProductKind(ProductKind kind) {
  switch (kind) {
    case ProductKind::Consumable:
    case ProductKind::NonConsumable:
    case ProductKind::AutoRenewableSubscription:
    case ProductKind::NonRenewableSubscription:
      return std::nullopt;
  }
  return MakeError(StoreErrorCode::InvalidArgument, "HuxerUI InAppPurchase product kind is invalid");
}

std::optional<StoreError> ValidateFinishMode(FinishMode mode) {
  switch (mode) {
    case FinishMode::Auto:
    case FinishMode::Consume:
    case FinishMode::Acknowledge:
      return std::nullopt;
  }
  return MakeError(StoreErrorCode::InvalidArgument, "HuxerUI InAppPurchase finish mode is invalid");
}

std::optional<StoreError> ValidateProductQuery(const ProductQuery& query) {
  if (query.products.empty()) {
    return MakeError(StoreErrorCode::InvalidArgument, "HuxerUI InAppPurchase product query must not be empty");
  }
  std::set<std::string> seen;
  for (const auto& descriptor : query.products) {
    if (descriptor.id.empty() || ContainsNullByte(descriptor.id)) {
      return MakeError(StoreErrorCode::InvalidArgument, "HuxerUI InAppPurchase product identifier is invalid");
    }
    if (auto err = ValidateProductKind(descriptor.kind)) {
      return err;
    }
    if (!seen.insert(descriptor.id).second) {
      return MakeError(
          StoreErrorCode::InvalidArgument,
          "HuxerUI InAppPurchase product query contains duplicate identifier: " + descriptor.id);
    }
  }
  return std::nullopt;
}

std::optional<StoreError> ValidatePurchaseRequest(const PurchaseRequest& request) {
  if (request.product_id.empty() || ContainsNullByte(request.product_id)) {
    return MakeError(StoreErrorCode::InvalidArgument, "HuxerUI InAppPurchase purchase product_id is invalid");
  }
  if (auto err = ValidateProductKind(request.product_kind)) {
    return err;
  }
  if (request.quantity == 0) {
    return MakeError(StoreErrorCode::InvalidArgument, "HuxerUI InAppPurchase purchase quantity must be positive");
  }
  if (request.offer_token.has_value() &&
      (request.offer_token->empty() || ContainsNullByte(*request.offer_token))) {
    return MakeError(StoreErrorCode::InvalidArgument, "HuxerUI InAppPurchase offer_token is invalid");
  }
  if (request.account_token.has_value() && ContainsNullByte(*request.account_token)) {
    return MakeError(StoreErrorCode::InvalidArgument, "HuxerUI InAppPurchase account_token must not contain nulls");
  }
  if (request.profile_token.has_value() && ContainsNullByte(*request.profile_token)) {
    return MakeError(StoreErrorCode::InvalidArgument, "HuxerUI InAppPurchase profile_token must not contain nulls");
  }
  if (request.subscription_change.has_value()) {
    const auto& change = *request.subscription_change;
    if (change.old_purchase_token.empty() || ContainsNullByte(change.old_purchase_token)) {
      return MakeError(
          StoreErrorCode::InvalidArgument, "HuxerUI InAppPurchase subscription_change old_purchase_token is invalid");
    }
  }
  if (request.promotional_offer.has_value()) {
    const auto& promo = *request.promotional_offer;
    if (promo.offer_id.empty() || promo.key_id.empty() || promo.nonce.empty() || promo.signature.empty() ||
        promo.timestamp_ms <= 0 || ContainsNullByte(promo.offer_id) || ContainsNullByte(promo.key_id) ||
        ContainsNullByte(promo.nonce) || ContainsNullByte(promo.signature)) {
      return MakeError(StoreErrorCode::InvalidArgument, "HuxerUI InAppPurchase promotional_offer signature is invalid");
    }
  }
  for (const auto& [key, value] : request.provider_extras) {
    if (key.empty() || ContainsNullByte(key) || ContainsNullByte(value)) {
      return MakeError(StoreErrorCode::InvalidArgument, "HuxerUI InAppPurchase provider_extras entry is invalid");
    }
  }
  return std::nullopt;
}

std::optional<StoreError> ValidateTransactionForFinish(const Transaction& transaction, FinishMode mode) {
  if (auto err = ValidateFinishMode(mode)) {
    return err;
  }
  if (auto err = ValidateProductKind(transaction.product_kind)) {
    return err;
  }
  if (transaction.transaction_id.empty() && transaction.verification.token.empty()) {
    return MakeError(
        StoreErrorCode::InvalidArgument,
        "HuxerUI InAppPurchase transaction must contain a transaction_id or verification token");
  }
  if (transaction.product_id.empty() || ContainsNullByte(transaction.product_id)) {
    return MakeError(StoreErrorCode::InvalidArgument, "HuxerUI InAppPurchase transaction product_id is invalid");
  }
  if (transaction.status == TransactionStatus::Pending) {
    return MakeError(
        StoreErrorCode::InvalidArgument,
        "HuxerUI InAppPurchase cannot finish a Pending transaction before settlement");
  }
  if (transaction.status == TransactionStatus::Revoked) {
    return MakeError(
        StoreErrorCode::InvalidArgument, "HuxerUI InAppPurchase cannot finish a Revoked transaction");
  }
  return std::nullopt;
}

class UnsupportedStoreProvider final : public StoreProvider {
public:
  UnsupportedStoreProvider(
      StoreAvailability availability,
      StoreErrorCode error_code,
      std::string provider_id,
      std::string display_name,
      std::string reason)
      : availability_(availability),
        error_code_(error_code),
        provider_id_(std::move(provider_id)),
        display_name_(std::move(display_name)),
        reason_(std::move(reason)) {}

  std::string ProviderId() const override { return provider_id_; }

  ProviderCancelHandle QueryCapabilities(ProviderCallback<StoreCapabilities> completion) override {
    StoreCapabilities caps;
    caps.availability = availability_;
    caps.provider_id = provider_id_;
    caps.provider_display_name = display_name_;
    completion(StoreResult<StoreCapabilities>::Success(std::move(caps)));
    return {};
  }

  ProviderCancelHandle QueryStorefront(ProviderCallback<StorefrontInfo> completion) override {
    completion(StoreResult<StorefrontInfo>::Failure(FailureError()));
    return {};
  }

  ProviderCancelHandle QueryProducts(ProductQuery, ProviderCallback<ProductQueryResult> completion) override {
    completion(StoreResult<ProductQueryResult>::Failure(FailureError()));
    return {};
  }

  ProviderCancelHandle Purchase(PurchaseRequest, ProviderCallback<PurchaseOutcome> completion) override {
    completion(StoreResult<PurchaseOutcome>::Failure(FailureError()));
    return {};
  }

  StoreResult<ProviderCancelHandle> StartObservingTransactions(ProviderTransactionSink) override {
    return StoreResult<ProviderCancelHandle>::Failure(FailureError());
  }

  ProviderCancelHandle QueryUnfinishedTransactions(
      ProviderCallback<std::vector<Transaction>> completion) override {
    completion(StoreResult<std::vector<Transaction>>::Failure(FailureError()));
    return {};
  }

  ProviderCancelHandle FinishTransaction(
      Transaction, FinishMode, ProviderCallback<void> completion) override {
    completion(StoreResult<void>::Failure(FailureError()));
    return {};
  }

  ProviderCancelHandle QueryEntitlements(ProviderCallback<std::vector<Entitlement>> completion) override {
    completion(StoreResult<std::vector<Entitlement>>::Failure(FailureError()));
    return {};
  }

  ProviderCancelHandle RestorePurchases(ProviderCallback<std::vector<Entitlement>> completion) override {
    completion(StoreResult<std::vector<Entitlement>>::Failure(FailureError()));
    return {};
  }

  ProviderCancelHandle ShowManageSubscriptions(
      std::optional<WindowHandle>, ProviderCallback<void> completion) override {
    completion(StoreResult<void>::Failure(FailureError()));
    return {};
  }

  ProviderCancelHandle PresentOfferCodeRedemption(
      std::optional<WindowHandle>, ProviderCallback<void> completion) override {
    completion(StoreResult<void>::Failure(FailureError()));
    return {};
  }

private:
  StoreError FailureError() const { return MakeError(error_code_, reason_, provider_id_); }

  StoreAvailability availability_;
  StoreErrorCode error_code_;
  std::string provider_id_;
  std::string display_name_;
  std::string reason_;
};

std::shared_ptr<StoreProvider> ResolveProvider(Runtime& runtime, const InstallOptions& options) {
  std::vector<ProviderRegistration> candidates = options.custom_providers;
  if (options.enable_builtin_providers) {
    auto builtins = BuiltinProviderRegistrations(options);
    candidates.insert(candidates.end(), std::make_move_iterator(builtins.begin()),
                      std::make_move_iterator(builtins.end()));
  }

  if (options.preferred_provider_id.has_value() && !options.preferred_provider_id->empty()) {
    const std::string& preferred = *options.preferred_provider_id;
    for (const auto& reg : candidates) {
      if (reg.provider_id == preferred && reg.factory) {
        if (auto provider = reg.factory(runtime)) {
          return provider;
        }
      }
    }
    return CreateUnsupportedProvider(
        StoreAvailability::NoProviderRegistered,
        StoreErrorCode::NoProvider,
        preferred,
        "Unavailable Provider",
        "HuxerUI InAppPurchase preferred provider '" + preferred + "' is not registered or unavailable");
  }

  std::stable_sort(candidates.begin(), candidates.end(), [](const ProviderRegistration& a, const ProviderRegistration& b) {
    return a.priority > b.priority;
  });

  for (const auto& reg : candidates) {
    if (reg.factory) {
      if (auto provider = reg.factory(runtime)) {
        return provider;
      }
    }
  }

  return CreateUnsupportedProvider(
      StoreAvailability::NoProviderRegistered,
      StoreErrorCode::NoProvider,
      std::string(kProviderUnsupported),
      "No Store Provider",
      "HuxerUI InAppPurchase has no registered store provider");
}

} // namespace

StoreError MakeError(
    StoreErrorCode code,
    std::string message,
    std::string provider_id,
    std::optional<std::int64_t> provider_code,
    bool is_retryable) {
  return StoreError{
      .code = code,
      .message = std::move(message),
      .provider_id = std::move(provider_id),
      .provider_code = provider_code,
      .is_retryable = is_retryable,
  };
}

std::shared_ptr<StoreProvider> CreateUnsupportedProvider(
    StoreAvailability availability,
    StoreErrorCode error_code,
    std::string provider_id,
    std::string display_name,
    std::string reason) {
  return std::make_shared<UnsupportedStoreProvider>(
      availability, error_code, std::move(provider_id), std::move(display_name), std::move(reason));
}

FinishMode ResolveFinishMode(ProductKind kind, FinishMode requested) noexcept {
  if (requested != FinishMode::Auto) {
    return requested;
  }
  return kind == ProductKind::Consumable ? FinishMode::Consume : FinishMode::Acknowledge;
}

class StoreServiceImpl final : public std::enable_shared_from_this<StoreServiceImpl> {
public:
  explicit StoreServiceImpl(TaskScope tasks) : tasks_(std::move(tasks)) {}

  ~StoreServiceImpl() {
    StopProviderObserver();
    observers_.clear();
    if (provider_) {
      provider_->Shutdown();
      provider_.reset();
    }
  }

  std::shared_ptr<StoreProvider> EnsureProvider() {
    if (!provider_) {
      provider_ = OpenPlatformModule<std::shared_ptr<StoreProvider>>(kProviderModuleName);
      if (!provider_) {
        provider_ = CreateUnsupportedProvider();
      }
    }
    return provider_;
  }

  bool TryAcquirePurchaseSlot() noexcept {
    bool expected = false;
    return purchase_in_flight_.compare_exchange_strong(expected, true, std::memory_order_acq_rel);
  }

  void ReleasePurchaseSlot() noexcept { purchase_in_flight_.store(false, std::memory_order_release); }

  StoreResult<TransactionSubscription> AddObserver(TransactionCallback callback) {
    if (!callback) {
      return StoreResult<TransactionSubscription>::Failure(
          MakeError(StoreErrorCode::InvalidArgument, "HuxerUI InAppPurchase observer callback must not be empty"));
    }

    auto provider = EnsureProvider();
    const bool need_start = !observer_stop_;
    const std::uint64_t id = next_observer_id_++;
    observers_.emplace(id, std::move(callback));

    if (need_start) {
      auto started = provider->StartObservingTransactions([weak = weak_from_this()](StoreResult<TransactionUpdate> update) {
        if (auto self = weak.lock()) {
          self->EnqueueObserverDelivery(std::move(update));
        }
      });
      if (!started.Succeeded()) {
        observers_.erase(id);
        return StoreResult<TransactionSubscription>::Failure(std::move(started).Error());
      }
      observer_stop_ = std::move(started).Value();
    } else {
      ReplayUnfinishedToObserver(provider, id);
    }

    return StoreResult<TransactionSubscription>::Success(TransactionSubscription(weak_from_this(), id));
  }

  void RemoveObserver(std::uint64_t id) noexcept {
    observers_.erase(id);
    if (observers_.empty()) {
      StopProviderObserver();
    }
  }

private:
  void ReplayUnfinishedToObserver(const std::shared_ptr<StoreProvider>& provider, std::uint64_t observer_id) {
    provider->QueryUnfinishedTransactions(
        [weak = weak_from_this(), observer_id](StoreResult<std::vector<Transaction>> result) {
          if (!result.Succeeded()) {
            return;
          }
          auto self = weak.lock();
          if (!self) {
            return;
          }
          auto transactions = std::move(result).Value();
          if (transactions.empty()) {
            return;
          }
          self->tasks_.Post([weak, observer_id, transactions = std::move(transactions)]() mutable {
            auto service = weak.lock();
            if (!service) {
              return;
            }
            for (auto& tx : transactions) {
              const auto it = service->observers_.find(observer_id);
              if (it == service->observers_.end()) {
                return;
              }
              auto cb = it->second;
              cb(StoreResult<TransactionUpdate>::Success(TransactionUpdate{.transaction = std::move(tx)}));
            }
          });
        });
  }

  void EnqueueObserverDelivery(StoreResult<TransactionUpdate> update) {
    bool should_post = false;
    {
      std::lock_guard lock(queue_mutex_);
      pending_updates_.push_back(std::move(update));
      if (!drain_scheduled_) {
        drain_scheduled_ = true;
        should_post = true;
      }
    }
    if (should_post) {
      tasks_.Post([weak = weak_from_this()] {
        if (auto self = weak.lock()) {
          self->DrainObserverQueue();
        }
      });
    }
  }

  void DrainObserverQueue() {
    while (true) {
      std::deque<StoreResult<TransactionUpdate>> batch;
      {
        std::lock_guard lock(queue_mutex_);
        if (pending_updates_.empty()) {
          drain_scheduled_ = false;
          return;
        }
        batch.swap(pending_updates_);
      }
      for (auto& update : batch) {
        if (observers_.empty()) {
          continue;
        }
        std::vector<std::uint64_t> ids;
        ids.reserve(observers_.size());
        for (const auto& [id, cb] : observers_) {
          ids.push_back(id);
        }
        for (std::uint64_t id : ids) {
          const auto it = observers_.find(id);
          if (it == observers_.end()) {
            continue;
          }
          auto cb = it->second;
          cb(update);
        }
      }
    }
  }

  void StopProviderObserver() noexcept {
    if (auto stop = std::exchange(observer_stop_, {})) {
      try {
        stop();
      } catch (...) {
      }
    }
    std::lock_guard lock(queue_mutex_);
    pending_updates_.clear();
    drain_scheduled_ = false;
  }

  TaskScope tasks_;
  std::shared_ptr<StoreProvider> provider_;
  ProviderCancelHandle observer_stop_;
  std::map<std::uint64_t, TransactionCallback> observers_;
  std::uint64_t next_observer_id_ = 1;
  std::atomic<bool> purchase_in_flight_{false};

  std::mutex queue_mutex_;
  std::deque<StoreResult<TransactionUpdate>> pending_updates_;
  bool drain_scheduled_ = false;
};

namespace {

template <class T, class StartFn>
Task<StoreResult<T>> RunProviderTask(std::weak_ptr<StoreServiceImpl> weak, StartFn start_fn) {
  co_return co_await AwaitCallback<StoreResult<T>>(
      [weak = std::move(weak), start_fn = std::move(start_fn)](CallbackCompletion<StoreResult<T>> done) mutable
      -> std::function<void()> {
        auto service = weak.lock();
        if (!service) {
          done.Complete(StoreResult<T>::Failure(
              MakeError(StoreErrorCode::Closed, "HuxerUI application runtime has retired")));
          return {};
        }
        return start_fn(*service, std::move(done));
      });
}

} // namespace

} // namespace huxerui::inapppurchase::detail

namespace huxerui::inapppurchase {

TransactionSubscription::TransactionSubscription(std::weak_ptr<detail::StoreServiceImpl> service, std::uint64_t id)
    : service_(std::move(service)), id_(id) {}

TransactionSubscription::~TransactionSubscription() { Stop(); }

TransactionSubscription::TransactionSubscription(TransactionSubscription&& other) noexcept
    : service_(std::move(other.service_)), id_(std::exchange(other.id_, 0)) {}

TransactionSubscription& TransactionSubscription::operator=(TransactionSubscription&& other) noexcept {
  if (this != &other) {
    Stop();
    service_ = std::move(other.service_);
    id_ = std::exchange(other.id_, 0);
  }
  return *this;
}

void TransactionSubscription::Stop() noexcept {
  const std::uint64_t id = std::exchange(id_, 0);
  auto service = service_.lock();
  service_.reset();
  if (id != 0 && service) {
    service->RemoveObserver(id);
  }
}

Store::Store(std::weak_ptr<detail::StoreServiceImpl> impl) : impl_(std::move(impl)) {}

Store::~Store() = default;

Task<StoreResult<StoreCapabilities>> Store::QueryCapabilitiesAsync() const {
  return detail::RunProviderTask<StoreCapabilities>(
      impl_, [](detail::StoreServiceImpl& service, auto done) -> std::function<void()> {
        auto provider = service.EnsureProvider();
        return provider->QueryCapabilities([done](auto result) { done.Complete(std::move(result)); });
      });
}

Task<StoreResult<StorefrontInfo>> Store::QueryStorefrontAsync() const {
  return detail::RunProviderTask<StorefrontInfo>(
      impl_, [](detail::StoreServiceImpl& service, auto done) -> std::function<void()> {
        auto provider = service.EnsureProvider();
        return provider->QueryStorefront([done](auto result) { done.Complete(std::move(result)); });
      });
}

Task<StoreResult<ProductQueryResult>> Store::QueryProductsAsync(ProductQuery query) const {
  return detail::RunProviderTask<ProductQueryResult>(
      impl_, [query = std::move(query)](detail::StoreServiceImpl& service, auto done) mutable -> std::function<void()> {
        if (auto err = detail::ValidateProductQuery(query)) {
          done.Complete(StoreResult<ProductQueryResult>::Failure(std::move(*err)));
          return {};
        }
        auto provider = service.EnsureProvider();
        return provider->QueryProducts(
            std::move(query), [done](auto result) { done.Complete(std::move(result)); });
      });
}

Task<StoreResult<PurchaseOutcome>> Store::PurchaseAsync(PurchaseRequest request) const {
  return detail::RunProviderTask<PurchaseOutcome>(
      impl_,
      [weak = impl_, request = std::move(request)](detail::StoreServiceImpl& service, auto done) mutable
      -> std::function<void()> {
        if (auto err = detail::ValidatePurchaseRequest(request)) {
          done.Complete(StoreResult<PurchaseOutcome>::Failure(std::move(*err)));
          return {};
        }
        if (!service.TryAcquirePurchaseSlot()) {
          done.Complete(StoreResult<PurchaseOutcome>::Failure(detail::MakeError(
              StoreErrorCode::Busy, "HuxerUI InAppPurchase another interactive purchase is already in progress")));
          return {};
        }

        auto released = std::make_shared<std::atomic<bool>>(false);
        auto release_slot = [weak, released] {
          if (!released->exchange(true, std::memory_order_acq_rel)) {
            if (auto live = weak.lock()) {
              live->ReleasePurchaseSlot();
            }
          }
        };

        auto provider = service.EnsureProvider();
        auto cancel = provider->Purchase(std::move(request), [done, release_slot](auto result) {
          release_slot();
          done.Complete(std::move(result));
        });
        return [cancel = std::move(cancel), release_slot]() mutable {
          if (cancel) {
            cancel();
          }
          release_slot();
        };
      });
}

StoreResult<TransactionSubscription> Store::ObserveTransactions(TransactionCallback on_update) const {
  if (auto service = impl_.lock()) {
    return service->AddObserver(std::move(on_update));
  }
  return StoreResult<TransactionSubscription>::Failure(
      detail::MakeError(StoreErrorCode::Closed, "HuxerUI application runtime has retired"));
}

Task<StoreResult<std::vector<Transaction>>> Store::QueryUnfinishedTransactionsAsync() const {
  return detail::RunProviderTask<std::vector<Transaction>>(
      impl_, [](detail::StoreServiceImpl& service, auto done) -> std::function<void()> {
        auto provider = service.EnsureProvider();
        return provider->QueryUnfinishedTransactions([done](auto result) { done.Complete(std::move(result)); });
      });
}

Task<StoreResult<void>> Store::FinishTransactionAsync(const Transaction& transaction, FinishMode mode) const {
  return detail::RunProviderTask<void>(
      impl_,
      [transaction, mode](detail::StoreServiceImpl& service, auto done) mutable -> std::function<void()> {
        if (auto err = detail::ValidateTransactionForFinish(transaction, mode)) {
          done.Complete(StoreResult<void>::Failure(std::move(*err)));
          return {};
        }
        const FinishMode resolved = detail::ResolveFinishMode(transaction.product_kind, mode);
        auto provider = service.EnsureProvider();
        return provider->FinishTransaction(
            std::move(transaction), resolved, [done](auto result) { done.Complete(std::move(result)); });
      });
}

Task<StoreResult<std::vector<Entitlement>>> Store::QueryEntitlementsAsync() const {
  return detail::RunProviderTask<std::vector<Entitlement>>(
      impl_, [](detail::StoreServiceImpl& service, auto done) -> std::function<void()> {
        auto provider = service.EnsureProvider();
        return provider->QueryEntitlements([done](auto result) { done.Complete(std::move(result)); });
      });
}

Task<StoreResult<std::vector<Entitlement>>> Store::RestorePurchasesAsync() const {
  return detail::RunProviderTask<std::vector<Entitlement>>(
      impl_, [](detail::StoreServiceImpl& service, auto done) -> std::function<void()> {
        auto provider = service.EnsureProvider();
        return provider->RestorePurchases([done](auto result) { done.Complete(std::move(result)); });
      });
}

Task<StoreResult<void>> Store::ShowManageSubscriptionsAsync(std::optional<WindowHandle> owner) const {
  return detail::RunProviderTask<void>(
      impl_, [owner = std::move(owner)](detail::StoreServiceImpl& service, auto done) mutable -> std::function<void()> {
        auto provider = service.EnsureProvider();
        return provider->ShowManageSubscriptions(
            std::move(owner), [done](auto result) { done.Complete(std::move(result)); });
      });
}

Task<StoreResult<void>> Store::PresentOfferCodeRedemptionAsync(std::optional<WindowHandle> owner) const {
  return detail::RunProviderTask<void>(
      impl_, [owner = std::move(owner)](detail::StoreServiceImpl& service, auto done) mutable -> std::function<void()> {
        auto provider = service.EnsureProvider();
        return provider->PresentOfferCodeRedemption(
            std::move(owner), [done](auto result) { done.Complete(std::move(result)); });
      });
}

void Install(ApplicationContext& context) { InstallWithOptions(context, InstallOptions{}); }

void InstallWithOptions(ApplicationContext& context, InstallOptions options) {
  if (options.preferred_provider_id.has_value() && detail::ContainsNullByte(*options.preferred_provider_id)) {
    throw std::invalid_argument("HuxerUI InAppPurchase preferred_provider_id must not contain null bytes");
  }
  for (const auto& [key, value] : options.provider_config) {
    if (key.empty() || detail::ContainsNullByte(key) || detail::ContainsNullByte(value)) {
      throw std::invalid_argument("HuxerUI InAppPurchase provider_config entry is invalid");
    }
  }
  std::set<std::string> seen_ids;
  for (const auto& reg : options.custom_providers) {
    if (reg.provider_id.empty() || detail::ContainsNullByte(reg.provider_id)) {
      throw std::invalid_argument("HuxerUI InAppPurchase provider_id must be a non-empty valid UTF-8 string");
    }
    if (!reg.factory) {
      throw std::invalid_argument("HuxerUI InAppPurchase provider factory must not be empty");
    }
    if (!seen_ids.insert(reg.provider_id).second) {
      throw std::invalid_argument("HuxerUI InAppPurchase duplicate custom provider_id: " + reg.provider_id);
    }
  }

  if (options.enable_builtin_providers) {
    detail::RegisterPlatformHooks(context, options);
  }

  context.RegisterPlatformModule<std::shared_ptr<StoreProvider>>(
      detail::kProviderModuleName,
      [options = std::move(options)](Runtime& runtime) -> std::shared_ptr<StoreProvider> {
        return detail::ResolveProvider(runtime, options);
      });

  auto impl = std::make_shared<detail::StoreServiceImpl>(UseApplicationTaskScope());
  auto store = std::shared_ptr<Store>(new Store(impl));
  context.Provide(std::move(impl));
  context.Provide(std::move(store));
}

ApplicationHook MakeInstallHook(InstallOptions options) {
  auto shared_options = std::make_shared<InstallOptions>(std::move(options));
  return [shared_options](ApplicationContext& context) { InstallWithOptions(context, *shared_options); };
}

std::shared_ptr<Store> UseStore() { return UseService<Store>(); }

} // namespace huxerui::inapppurchase
