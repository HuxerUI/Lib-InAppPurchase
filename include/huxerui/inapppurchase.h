#pragma once

/// @file
/// @brief Cross-platform store-managed in-app purchase and subscription API for HuxerUI.
///
/// Include <huxerui/inapppurchase.h> and link HuxerUI::InAppPurchase, or use `import InAppPurchase;` in an mcpp
/// project. Register Install() or MakeInstallHook() once in AppOptions::application_hooks, then acquire Store through
/// UseService<Store>() or UseStore().
///
/// This library targets store-managed digital goods and subscriptions (consumables, non-consumables, auto-renewable
/// subscriptions, pending approvals, purchase restoration, and server-verifiable proofs). Third-party checkout SDKs
/// such as WeChat Pay, Alipay, or Stripe are intentionally outside its scope.
///
/// All asynchronous operations return lazy huxerui::Task values that start when awaited on the application thread inside
/// a TaskScope. Transactions are never automatically finished, consumed, or acknowledged by the library: applications
/// must register ObserveTransactions() early in startup, validate Transaction::verification on their own server, grant
/// entitlements idempotently, and then call FinishTransactionAsync().

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <huxerui/app.h>
#include <huxerui/data.h>
#include <huxerui/task.h>
#include <huxerui/window.h>

namespace huxerui::inapppurchase {

/// Well-known provider identifier for the built-in Apple StoreKit 2 backend (iOS 15+ and macOS 12+).
inline constexpr std::string_view kProviderAppleStoreKit2 = "apple.storekit2";

/// Well-known provider identifier for the optional Google Play Billing backend on Android.
inline constexpr std::string_view kProviderGooglePlay = "google.play";

/// Well-known provider identifier reported on platforms without a store backend (Windows, Linux, Web).
inline constexpr std::string_view kProviderUnsupported = "unsupported";

class StoreProvider;

/// @brief Factory callback that creates one StoreProvider instance when the store service initializes.
///
/// Invoked lazily on the application thread upon the first store operation rather than inside Install().
/// @param runtime Live application Runtime associated with the store service.
/// @return Non-null StoreProvider instance, or null if this factory declines activation on the current device.
using ProviderFactory = std::function<std::shared_ptr<StoreProvider>(Runtime& runtime)>;

/// @brief Registration entry for a custom C++ StoreProvider supplied through InstallOptions.
///
/// Multiple providers may be registered simultaneously. When InstallOptions::preferred_provider_id is empty, the
/// highest-priority available provider is selected.
struct ProviderRegistration {
  /// Non-empty UTF-8 provider identifier, such as "huawei.hms" or "test.mock". Must be unique among registrations.
  std::string provider_id;
  /// Selection precedence when no explicit preferred_provider_id is configured. Larger values take precedence.
  std::int32_t priority = 0;
  /// Non-empty factory invoked lazily to construct the StoreProvider instance.
  ProviderFactory factory;
};

/// @brief Portable failure categories for store capability queries, purchases, verification, and transaction updates.
///
/// Use StoreError::code for programmatic control flow. Task cancellation suppresses result delivery rather than
/// producing a StoreErrorCode.
enum class StoreErrorCode {
  /// The active platform or provider does not support this operation (for example, desktop/Web or offer code UI).
  Unsupported,
  /// No store provider is registered or installed for this platform (for example, Android without a channel adapter).
  NoProvider,
  /// The store service is unavailable on this device, the user is signed out, or purchases are restricted by policy.
  BillingUnavailable,
  /// Required platform signing, entitlements, manifest declarations, or store product configuration is missing.
  NotConfigured,
  /// One or more request fields, identifiers, quantities, modes, or callbacks failed validation.
  InvalidArgument,
  /// The requested product identifier does not exist, is unpublished, or is unavailable in the current storefront.
  ProductNotFound,
  /// The user dismissed or canceled the native store purchase sheet.
  UserCanceled,
  /// The user already owns this non-consumable/subscription, or an unfinished purchase for this consumable exists.
  AlreadyOwned,
  /// The referenced purchase is not owned by the current account or cannot be consumed/acknowledged.
  NotOwned,
  /// Payment was declined by the payment method, store risk controls, or account standing.
  PaymentDeclined,
  /// Network connectivity failed or the store service timed out before completing the request.
  NetworkError,
  /// Store SDK local verification failed or the verification payload could not be decoded.
  VerificationFailed,
  /// Another interactive purchase or exclusive store sheet is already in progress.
  Busy,
  /// The owning HuxerUI Runtime has shut down.
  Closed,
  /// The underlying store SDK failed without a more specific portable category.
  PlatformFailure,
};

/// @brief Operational failure returned by store requests and transaction subscriptions.
struct StoreError {
  /// Portable failure category suitable for application branching and recovery logic.
  StoreErrorCode code = StoreErrorCode::PlatformFailure;
  /// Human-readable English diagnostic text for logs; do not parse as a stable machine code.
  std::string message;
  /// Identifier of the provider that produced the error, when known.
  std::string provider_id;
  /// Raw store-native numeric status or error code (for example, Play BillingResponseCode), when available.
  std::optional<std::int64_t> provider_code;
  /// True when the failure is likely transient (such as network loss or temporary service disconnect).
  bool is_retryable = false;

  bool operator==(const StoreError&) const = default;
};

/// @brief Owned result holding either a success payload or a StoreError.
///
/// Check Succeeded() before calling Value(), Error(), or operator->(). Accessing the inactive branch throws
/// std::logic_error. Use `std::move(result).Value()` to transfer ownership of move-only values such as
/// TransactionSubscription.
/// @tparam T Owned success value type, or void when success carries no payload.
template <class T> using StoreResult = huxerui::Result<T, StoreError>;

/// @brief High-level runtime readiness of the active store provider.
enum class StoreAvailability {
  /// A store provider is active and ready to query products and present purchases.
  Available,
  /// A provider is present, but the store service is currently unavailable, signed out, or restricted on this device.
  BillingUnavailable,
  /// Required host capabilities, entitlements, or provider setup are incomplete.
  NotConfigured,
  /// The platform supports pluggable providers (such as Android), but no provider adapter has been registered.
  NoProviderRegistered,
  /// The target platform ships without a built-in store backend (Windows, Linux, or Web).
  UnsupportedPlatform,
};

/// @brief Snapshot of store availability and feature support reported by the active provider.
///
/// Obtain through Store::QueryCapabilitiesAsync(). Modifying a returned copy does not alter provider behavior.
struct StoreCapabilities {
  /// Current runtime availability of the active store provider.
  StoreAvailability availability = StoreAvailability::UnsupportedPlatform;
  /// Active provider identifier (for example, kProviderAppleStoreKit2, kProviderGooglePlay, or a custom channel ID).
  std::string provider_id{kProviderUnsupported};
  /// Human-readable provider name suitable for diagnostics or support screens.
  std::string provider_display_name;

  /// Whether consumable one-time products can be purchased and consumed.
  bool supports_consumables = false;
  /// Whether non-consumable permanent products can be purchased and retained.
  bool supports_non_consumables = false;
  /// Whether auto-renewable subscriptions are supported.
  bool supports_auto_renewable_subscriptions = false;
  /// Whether non-renewable time-limited subscriptions are supported.
  bool supports_non_renewable_subscriptions = false;
  /// Whether structured subscription offers (base plans, introductory trials, promotional offers) are reported.
  bool supports_subscription_offers = false;
  /// Whether in-place subscription upgrades or downgrades via SubscriptionChange are supported.
  bool supports_subscription_change = false;
  /// Whether explicit purchase restoration via Store::RestorePurchasesAsync() is supported.
  bool supports_restore_purchases = false;
  /// Whether purchases may enter TransactionStatus::Pending before later settling through ObserveTransactions().
  bool supports_pending_transactions = false;
  /// Whether PurchaseRequest::quantity values greater than 1 are supported.
  bool supports_quantity = false;
  /// Whether PurchaseRequest::account_token is attached to store transactions for anti-fraud/account binding.
  bool supports_account_token = false;
  /// Whether Store::ShowManageSubscriptionsAsync() can open the system subscription management screen.
  bool supports_manage_subscriptions_ui = false;
  /// Whether Store::PresentOfferCodeRedemptionAsync() can present the native offer code redemption sheet.
  bool supports_offer_code_redemption_ui = false;
  /// Whether Store::QueryStorefrontAsync() can report storefront country or currency metadata.
  bool supports_storefront_query = false;

  bool operator==(const StoreCapabilities&) const = default;
};

/// @brief Storefront locale metadata for the currently signed-in store account.
struct StorefrontInfo {
  /// Store-reported country or region code (for example, "USA", "CHN", or "US").
  std::string country_code;
  /// ISO 4217 currency code when disclosed by the store; may be empty if unavailable.
  std::string currency_code;

  bool operator==(const StorefrontInfo&) const = default;
};

/// @brief Billing category of a store-managed digital product.
enum class ProductKind {
  /// Depletable item (such as virtual currency or extra credits) that must be consumed before repurchase.
  Consumable,
  /// Permanent one-time unlock owned once per store account and restorable across devices.
  NonConsumable,
  /// Recurring subscription renewed automatically by the store until canceled.
  AutoRenewableSubscription,
  /// Time-limited subscription that does not auto-renew and requires manual repurchase.
  NonRenewableSubscription,
};

/// @brief Identifies one store SKU together with its expected ProductKind.
///
/// Providing ProductKind allows providers such as Google Play Billing (INAPP vs. SUBS) and Huawei HMS IAP
/// (consumable / non-consumable / subscription) to query the exact store catalog bucket in a single call.
struct ProductDescriptor {
  /// Non-empty store SKU identifier configured in App Store Connect, Google Play Console, or a channel portal.
  std::string id;
  /// Expected product billing kind.
  ProductKind kind = ProductKind::Consumable;

  bool operator==(const ProductDescriptor&) const = default;
};

/// @brief Batch request for Store::QueryProductsAsync().
///
/// @code{.cpp}
/// using namespace huxerui::inapppurchase;
///
/// ProductQuery query{
///     .products = {
///         {.id = "coins_100", .kind = ProductKind::Consumable},
///         {.id = "pro_monthly", .kind = ProductKind::AutoRenewableSubscription},
///     },
/// };
/// @endcode
struct ProductQuery {
  /// Non-empty list of distinct product descriptors to query from the store.
  std::vector<ProductDescriptor> products;

  bool operator==(const ProductQuery&) const = default;
};

/// @brief Localized monetary price reported by the store without floating-point rounding drift.
struct Price {
  /// Price in micro-units where 1,000,000 equals one unit of currency (for example, 18000000 for 18.00 CNY).
  std::int64_t amount_micros = 0;
  /// ISO 4217 currency code (for example, "USD", "CNY", "JPY").
  std::string currency_code;
  /// Store-localized formatted price string (for example, "$2.99", "¥18.00"). Display this string directly in UI.
  std::string formatted;

  bool operator==(const Price&) const = default;
};

/// @brief Calendar unit for a subscription billing period or introductory offer duration.
enum class PeriodUnit {
  Day,
  Week,
  Month,
  Year,
};

/// @brief Duration of one subscription billing or promotional phase.
struct SubscriptionPeriod {
  /// Calendar unit for the duration.
  PeriodUnit unit = PeriodUnit::Month;
  /// Positive count of units (for example, 1 Month, 7 Days, or 1 Year).
  std::uint32_t value = 1;

  bool operator==(const SubscriptionPeriod&) const = default;
};

/// @brief Recurrence rule for one PricingPhase within a SubscriptionOffer.
enum class PricingRecurrence {
  /// Billed once for the full phase duration (for example, a prepaid plan or single-shot introductory phase).
  NonRecurring,
  /// Repeats for PricingPhase::billing_cycle_count cycles before advancing to the next phase.
  FiniteRecurring,
  /// Repeats indefinitely until the subscriber cancels or billing fails.
  InfiniteRecurring,
};

/// @brief One pricing stage within a SubscriptionOffer (for example, a 7-day free trial followed by monthly billing).
struct PricingPhase {
  /// Price charged per cycle during this phase (amount_micros == 0 for a free trial).
  Price price;
  /// Duration of each billing cycle in this phase.
  SubscriptionPeriod billing_period;
  /// Number of cycles in this phase, or 0 when recurrence is PricingRecurrence::InfiniteRecurring.
  std::uint32_t billing_cycle_count = 0;
  /// Whether this phase repeats finitely, infinitely, or occurs once.
  PricingRecurrence recurrence = PricingRecurrence::InfiniteRecurring;

  bool operator==(const PricingPhase&) const = default;
};

/// @brief Classification of a subscription pricing offer.
enum class OfferKind {
  /// Standard recurring base plan with no discount applied.
  BasePlan,
  /// Introductory trial or discounted first period for eligible new subscribers.
  Introductory,
  /// Promotional offer targeted at eligible existing or returning subscribers.
  Promotional,
  /// Win-back offer for churned subscribers (Apple StoreKit 2).
  WinBack,
  /// Provider-specific or developer-configured offer outside standard categories.
  DeveloperDetermined,
};

/// @brief Selectable subscription offer and its ordered pricing phases.
struct SubscriptionOffer {
  /// Opaque token passed back in PurchaseRequest::offer_token (required by Google Play Billing for subscriptions).
  std::string offer_token;
  /// Base plan identifier when the store separates base plans from offers (Google Play Billing).
  std::optional<std::string> base_plan_id;
  /// Store offer identifier when this entry represents a discount or trial.
  std::optional<std::string> offer_id;
  /// Offer category.
  OfferKind kind = OfferKind::BasePlan;
  /// Ordered pricing stages from initial charge through steady-state renewal.
  std::vector<PricingPhase> pricing_phases;
  /// Optional provider tags attached to this offer in the store console.
  std::vector<std::string> offer_tags;

  bool operator==(const SubscriptionOffer&) const = default;
};

/// @brief Subscription-specific metadata attached to a Product.
struct SubscriptionInfo {
  /// Subscription group identifier when supported by the store (Apple StoreKit 2).
  std::string group_id;
  /// Default renewal period for the subscription when a single primary period applies.
  std::optional<SubscriptionPeriod> default_period;
  /// Available base plans and promotional offers returned by the store.
  std::vector<SubscriptionOffer> offers;

  bool operator==(const SubscriptionInfo&) const = default;
};

/// @brief Store-managed digital product metadata and localized pricing.
struct Product {
  /// Store SKU identifier.
  std::string id;
  /// Product billing category.
  ProductKind kind = ProductKind::Consumable;
  /// Localized product title configured in the store console.
  std::string title;
  /// Localized product description configured in the store console.
  std::string description;
  /// One-time price or default display price for a subscription.
  Price price;
  /// Subscription details and offers; populated only for subscription products.
  std::optional<SubscriptionInfo> subscription;

  bool operator==(const Product&) const = default;
};

/// @brief Outcome of Store::QueryProductsAsync(), separating resolved products from unrecognized SKUs.
struct ProductQueryResult {
  /// Products successfully resolved by the active store provider.
  std::vector<Product> products;
  /// Requested product identifiers that the store did not recognize or marked unavailable.
  std::vector<std::string> invalid_product_ids;

  bool operator==(const ProductQueryResult&) const = default;
};

/// @brief Store billing environment in which a transaction or entitlement was issued.
enum class StoreEnvironment {
  /// The provider did not disclose the billing environment.
  Unknown,
  /// Live production store transaction.
  Production,
  /// Store sandbox or test-account environment (App Store Sandbox / Play License Testing).
  Sandbox,
  /// Local testing harness such as StoreKit Configuration files or MockStoreProvider.
  LocalTest,
};

/// @brief Lifecycle status of a store transaction.
enum class TransactionStatus {
  /// Awaiting external approval or offline payment settlement (Ask to Buy / delayed cash payment). Do not grant goods.
  Pending,
  /// Payment succeeded. Validate Transaction::verification on your server, grant goods, then call FinishTransactionAsync.
  Purchased,
  /// Previously completed purchase synchronized during restoration.
  Restored,
  /// Transaction was refunded or revoked by the store; revoke corresponding application entitlements.
  Revoked,
};

/// @brief How the current store account holds a transaction or entitlement.
enum class OwnershipKind {
  /// Purchased directly by the signed-in store account.
  Purchased,
  /// Granted via store family sharing (such as Apple Family Sharing).
  FamilyShared,
  /// Ownership origin was not disclosed by the provider.
  Unknown,
};

/// @brief Wire format of the store-signed verification proof carried in VerificationPayload.
enum class VerificationFormat {
  /// Apple StoreKit 2 compact JWS transaction string in VerificationPayload::signed_data.
  AppleJws,
  /// Google Play purchase token, original JSON payload, and cryptographic signature.
  GooglePlayPurchase,
  /// Channel-specific signed payload and signature (for example, Huawei HMS IAP or custom store adapters).
  OpaqueProviderPayload,
};

/// @brief Store SDK local verification hint. Never treat local verification alone as a substitute for server checks.
enum class LocalVerificationStatus {
  /// The provider SDK does not perform on-device cryptographic verification (for example, Google Play Billing).
  NotChecked,
  /// The provider SDK verified the payload locally (for example, StoreKit 2 VerificationResult.verified).
  VerifiedByStoreSdk,
  /// The provider SDK reported a local signature or chain verification failure.
  Failed,
};

/// @brief Raw store-issued verification proof forwarded to the application backend for independent validation.
struct VerificationPayload {
  /// Identifies which store format populates token, signed_data, and signature.
  VerificationFormat format = VerificationFormat::OpaqueProviderPayload;
  /// Primary opaque purchase token (Google Play purchaseToken or channel order token).
  std::string token;
  /// Signed payload text (Apple StoreKit 2 compact JWS, Google Play originalJson, or HMS inAppPurchaseData).
  std::string signed_data;
  /// Detached cryptographic signature when not embedded inside signed_data (Google Play or HMS dataSignature).
  std::string signature;
  /// Signature algorithm hint when supplied by the provider (for example, "ES256" or "SHA256withRSA").
  std::string signature_algorithm;
  /// Client-side store SDK verification status; always perform authoritative validation on your own backend.
  LocalVerificationStatus local_verification = LocalVerificationStatus::NotChecked;
  /// Additional provider-specific verification metadata (for example, packageName or orderId).
  std::map<std::string, std::string> provider_fields;

  bool operator==(const VerificationPayload&) const = default;
};

/// @brief Snapshot of one store transaction delivered by PurchaseAsync(), ObserveTransactions(), or unfinished queries.
struct Transaction {
  /// Provider that emitted this transaction.
  std::string provider_id;
  /// Unique identifier of this specific transaction or renewal order.
  std::string transaction_id;
  /// Identifier of the initial purchase in a subscription renewal chain, or equal to transaction_id for one-time items.
  std::string original_transaction_id;
  /// Purchased store SKU identifier.
  std::string product_id;
  /// Billing category of the product.
  ProductKind product_kind = ProductKind::Consumable;
  /// Number of units purchased.
  std::uint32_t quantity = 1;

  /// Current transaction status.
  TransactionStatus status = TransactionStatus::Pending;
  /// Billing environment reported by the store.
  StoreEnvironment environment = StoreEnvironment::Unknown;
  /// Direct purchase vs. family-shared ownership.
  OwnershipKind ownership = OwnershipKind::Unknown;

  /// UTC timestamp when the store recorded the purchase, when available.
  std::optional<std::chrono::system_clock::time_point> purchase_time;
  /// UTC timestamp when a subscription period expires, when applicable.
  std::optional<std::chrono::system_clock::time_point> expiration_time;
  /// UTC timestamp when the store refunded or revoked the transaction, when applicable.
  std::optional<std::chrono::system_clock::time_point> revocation_time;

  /// Echoed account correlation token originally supplied in PurchaseRequest::account_token, when available.
  std::optional<std::string> account_token;
  /// True when the application must call Store::FinishTransactionAsync() after verifying and fulfilling the order.
  bool requires_finish = false;
  /// Store-issued verification proof for backend validation.
  VerificationPayload verification;

  bool operator==(const Transaction&) const = default;
};

/// @brief Replacement proration mode when upgrading or downgrading an active subscription.
enum class SubscriptionReplacementMode {
  /// Replacement takes effect immediately and remaining time is prorated toward the new plan.
  WithTimeProration,
  /// Replacement takes effect immediately and the user is charged the prorated price difference.
  ChargeProratedPrice,
  /// Replacement takes effect immediately without prorating remaining paid time.
  WithoutProration,
  /// Replacement takes effect when the current billing period expires.
  Deferred,
  /// Replacement takes effect immediately and charges the full price of the new plan.
  ChargeFullPrice,
};

/// @brief Subscription upgrade or downgrade parameters (primarily used by Google Play Billing).
struct SubscriptionChange {
  /// Purchase token of the existing subscription being replaced. Must be non-empty.
  std::string old_purchase_token;
  /// Proration behavior requested for the plan change.
  SubscriptionReplacementMode replacement_mode = SubscriptionReplacementMode::WithTimeProration;

  bool operator==(const SubscriptionChange&) const = default;
};

/// @brief Server-signed Apple StoreKit 2 promotional offer parameters.
struct PromotionalOfferSignature {
  /// Promotional offer identifier configured in App Store Connect.
  std::string offer_id;
  /// Key ID of the In-App Purchase private key used on your server.
  std::string key_id;
  /// Lowercase UUID v4 string generated by your server for this signature.
  std::string nonce;
  /// Base64-encoded ECDSA signature generated by your server.
  std::string signature;
  /// Unix timestamp in milliseconds at which the server signed the offer.
  std::int64_t timestamp_ms = 0;

  bool operator==(const PromotionalOfferSignature&) const = default;
};

/// @brief Parameters for initiating a native store purchase flow through Store::PurchaseAsync().
///
/// @code{.cpp}
/// using namespace huxerui::inapppurchase;
///
/// PurchaseRequest request{
///     .owner = window,
///     .product_id = "pro_monthly",
///     .product_kind = ProductKind::AutoRenewableSubscription,
///     .offer_token = selected_offer.offer_token,
///     .account_token = "550e8400-e29b-41d4-a716-446655440000",
/// };
/// @endcode
struct PurchaseRequest {
  /// Optional originating HuxerUI window used to anchor native purchase UI (Activity on Android, scene/window on Apple).
  std::optional<WindowHandle> owner;
  /// Non-empty SKU identifier to purchase.
  std::string product_id;
  /// Expected product billing kind.
  ProductKind product_kind = ProductKind::Consumable;
  /// Opaque offer token obtained from SubscriptionOffer::offer_token (required for Google Play subscriptions).
  std::optional<std::string> offer_token;
  /// Positive quantity to purchase (must be >= 1; values > 1 require StoreCapabilities::supports_quantity).
  std::uint32_t quantity = 1;
  /// Optional obfuscated user account identifier (UUID string for StoreKit 2 appAccountToken; obfuscatedAccountId on
  /// Google Play; developer payload on channel SDKs).
  std::optional<std::string> account_token;
  /// Optional secondary obfuscated profile identifier (mapped to obfuscatedProfileId on Google Play).
  std::optional<std::string> profile_token;
  /// Optional subscription replacement settings when upgrading or downgrading an existing subscription.
  std::optional<SubscriptionChange> subscription_change;
  /// Optional server-signed promotional offer payload (Apple StoreKit 2).
  std::optional<PromotionalOfferSignature> promotional_offer;
  /// Optional provider-specific key-value parameters passed verbatim to custom store adapters.
  std::map<std::string, std::string> provider_extras;

  bool operator==(const PurchaseRequest&) const = default;
};

/// @brief Immediate settlement status returned by Store::PurchaseAsync().
///
/// User cancellation is reported via StoreErrorCode::UserCanceled rather than a PurchaseStatus value so that
/// StoreResult::Succeeded() strictly indicates a live transaction.
enum class PurchaseStatus {
  /// The store confirmed payment. Verify, grant goods, and call Store::FinishTransactionAsync().
  Purchased,
  /// Payment is awaiting approval or offline completion; wait for delivery through Store::ObserveTransactions().
  Pending,
};

/// @brief Successful outcome of Store::PurchaseAsync().
struct PurchaseOutcome {
  /// Whether the purchase settled immediately or entered a pending approval flow.
  PurchaseStatus status = PurchaseStatus::Pending;
  /// Transaction snapshot carrying verification proof and finish requirements.
  Transaction transaction;

  bool operator==(const PurchaseOutcome&) const = default;
};

/// @brief Finalization action requested by Store::FinishTransactionAsync().
enum class FinishMode {
  /// Automatically selects Consume for ProductKind::Consumable and Acknowledge for non-consumables and subscriptions.
  Auto,
  /// Explicitly consumes the purchase so it can be bought again (consumables).
  Consume,
  /// Explicitly acknowledges the purchase without consuming it (non-consumables and subscriptions).
  Acknowledge,
};

/// @brief Snapshot of an active non-consumable or subscription entitlement currently held in the store ledger.
struct Entitlement {
  /// Provider reporting this entitlement.
  std::string provider_id;
  /// Entitled store SKU identifier.
  std::string product_id;
  /// Product billing category.
  ProductKind product_kind = ProductKind::NonConsumable;
  /// Latest transaction identifier backing this entitlement.
  std::string transaction_id;
  /// Initial purchase identifier for subscription chains.
  std::string original_transaction_id;
  /// Direct purchase vs. family-shared ownership.
  OwnershipKind ownership = OwnershipKind::Unknown;
  /// Billing environment reported by the store.
  StoreEnvironment environment = StoreEnvironment::Unknown;

  /// UTC timestamp of the purchase or latest renewal, when available.
  std::optional<std::chrono::system_clock::time_point> purchase_time;
  /// UTC timestamp when the subscription expires, when applicable.
  std::optional<std::chrono::system_clock::time_point> expiration_time;
  /// Whether auto-renewal is currently enabled for this subscription, when disclosed by the store.
  std::optional<bool> auto_renew_enabled;
  /// Store-issued verification proof for server re-validation.
  VerificationPayload verification;

  bool operator==(const Entitlement&) const = default;
};

/// @brief Asynchronous transaction notification delivered to Store::ObserveTransactions() callbacks.
struct TransactionUpdate {
  /// Updated, recovered, renewed, or revoked transaction snapshot.
  Transaction transaction;

  bool operator==(const TransactionUpdate&) const = default;
};

/// @brief Callback invoked on the application thread for each TransactionUpdate or asynchronous observer error.
using TransactionCallback = std::function<void(StoreResult<TransactionUpdate>)>;

/// @brief Configuration for InstallWithOptions() and MakeInstallHook().
///
/// @code{.cpp}
/// using namespace huxerui;
/// using namespace huxerui::inapppurchase;
///
/// const Application application{
///     App,
///     {.application_hooks = {MakeInstallHook({
///          .preferred_provider_id = std::string(kProviderGooglePlay),
///      })}},
/// };
/// @endcode
struct InstallOptions {
  /// Optional explicit provider identifier to activate. When unset, the highest-priority available provider is chosen.
  std::optional<std::string> preferred_provider_id;
  /// Whether to include the platform's built-in provider (Apple StoreKit 2 or Android SPI bridge). Set to false in
  /// isolated tests using only custom_providers.
  bool enable_builtin_providers = true;
  /// Optional key-value initialization parameters forwarded to the active provider (for example, channel `appId`,
  /// `cpId`, or sandbox mode settings required by Android store adapters). Keys must be non-empty valid UTF-8.
  std::map<std::string, std::string> provider_config;
  /// Custom C++ StoreProvider registrations injected at application installation time.
  std::vector<ProviderRegistration> custom_providers;
};

namespace detail {
class StoreServiceImpl;
} // namespace detail

/// @brief Move-only RAII handle owning an active Store::ObserveTransactions() registration.
///
/// Manage and destroy live handles on the application thread. Calling Stop(), move-assigning, or destroying a handle
/// immediately unregisters the callback and suppresses queued deliveries. Runtime shutdown retires all subscriptions.
/// @see Store::ObserveTransactions()
class TransactionSubscription final {
public:
  TransactionSubscription() = default;
  ~TransactionSubscription();
  TransactionSubscription(TransactionSubscription&& other) noexcept;
  TransactionSubscription& operator=(TransactionSubscription&& other) noexcept;
  TransactionSubscription(const TransactionSubscription&) = delete;
  TransactionSubscription& operator=(const TransactionSubscription&) = delete;

  /// @brief Stops transaction delivery immediately and releases this subscription.
  ///
  /// Safe to call repeatedly, on an empty handle, or from inside the subscription callback itself.
  void Stop() noexcept;

private:
  TransactionSubscription(std::weak_ptr<detail::StoreServiceImpl> service, std::uint64_t id);

  std::weak_ptr<detail::StoreServiceImpl> service_;
  std::uint64_t id_ = 0;

  friend class detail::StoreServiceImpl;
};

/// @brief Application-wide service for store-managed in-app purchases, subscriptions, and anti-loss transaction flows.
///
/// Acquire through UseService<Store>() or UseStore() after registering Install() or MakeInstallHook() in
/// AppOptions::application_hooks. Create and await returned Tasks on the application thread inside a TaskScope.
///
/// To prevent lost purchases across crashes, network drops, Ask to Buy approvals, and renewals, register
/// ObserveTransactions() during application startup, validate each purchased transaction's VerificationPayload on your
/// backend, grant entitlements idempotently, and only then call FinishTransactionAsync().
///
/// @code{.cpp}
/// #include <huxerui/huxerui.h>
/// #include <huxerui/inapppurchase.h>
///
/// using namespace huxerui;
/// using namespace huxerui::inapppurchase;
///
/// Task<void> PurchaseAndFulfillAsync(WindowHandle owner, std::string product_id) {
///   auto store = UseStore();
///   const auto purchase = co_await store->PurchaseAsync({
///       .owner = owner,
///       .product_id = std::move(product_id),
///       .product_kind = ProductKind::Consumable,
///   });
///   if (!purchase.Succeeded() || purchase->status != PurchaseStatus::Purchased) {
///     co_return;
///   }
///   // Validate purchase->transaction.verification on your server and grant goods first.
///   co_await store->FinishTransactionAsync(purchase->transaction);
/// }
/// @endcode
/// @see Install(), MakeInstallHook(), UseStore(), TransactionSubscription
class Store final {
public:
  ~Store();
  Store(const Store&) = delete;
  Store& operator=(const Store&) = delete;
  Store(Store&&) = delete;
  Store& operator=(Store&&) = delete;

  /// @brief Queries availability and feature support of the active store provider without displaying UI.
  ///
  /// Unsupported platforms (Windows, Linux, Web) succeed with StoreAvailability::UnsupportedPlatform and all feature
  /// flags set to false. Android builds without a registered channel adapter succeed with
  /// StoreAvailability::NoProviderRegistered.
  /// @return Lazy Task yielding StoreCapabilities on success, or StoreErrorCode::Closed after runtime shutdown.
  /// @pre Call and await on the application thread inside a live TaskScope.
  Task<StoreResult<StoreCapabilities>> QueryCapabilitiesAsync() const;

  /// @brief Queries storefront country and currency metadata for the signed-in store account.
  /// @return Lazy Task yielding StorefrontInfo on success, or a StoreError such as StoreErrorCode::Unsupported,
  /// StoreErrorCode::NoProvider, StoreErrorCode::BillingUnavailable, or StoreErrorCode::Closed.
  /// @pre Call and await on the application thread inside a live TaskScope.
  Task<StoreResult<StorefrontInfo>> QueryStorefrontAsync() const;

  /// @brief Fetches localized metadata, prices, and subscription offers for the requested products.
  ///
  /// Unrecognized or unavailable SKUs are reported in ProductQueryResult::invalid_product_ids rather than failing the
  /// entire batch when the store returns a partial response.
  /// @param query Non-empty list of distinct ProductDescriptor entries to fetch.
  /// @return Lazy Task yielding ProductQueryResult on success, or a StoreError (such as InvalidArgument, Unsupported,
  /// NoProvider, BillingUnavailable, NetworkError, or Closed).
  /// @pre Call and await on the application thread inside a live TaskScope.
  Task<StoreResult<ProductQueryResult>> QueryProductsAsync(ProductQuery query) const;

  /// @brief Presents the native store purchase sheet for one product or subscription offer.
  ///
  /// Only one interactive purchase may be active at a time; overlapping calls fail with StoreErrorCode::Busy. User
  /// dismissal fails with StoreErrorCode::UserCanceled. A Purchased outcome still requires backend validation followed
  /// by FinishTransactionAsync().
  /// @param request Product identifier, kind, optional window anchor, offer token, and account binding metadata.
  /// @return Lazy Task yielding PurchaseOutcome on Purchased or Pending settlement, or a StoreError on failure.
  /// @pre Call and await on the application thread inside a live TaskScope.
  Task<StoreResult<PurchaseOutcome>> PurchaseAsync(PurchaseRequest request) const;

  /// @brief Subscribes to continuous store transaction updates and automatically replays unfinished transactions.
  ///
  /// Register once during startup and retain the returned TransactionSubscription for the application's lifetime.
  /// On admission, the active provider begins listening for renewals, Ask to Buy approvals, revocations, and promoted
  /// purchases, and replays any unfinished transactions still held in the store queue.
  ///
  /// Uses a two-stage error boundary: admission errors (InvalidArgument, Closed, Unsupported, NoProvider) are returned
  /// synchronously, while runtime provider errors are delivered asynchronously to `on_update`.
  /// @param on_update Non-empty callback invoked on the application thread for each transaction update or error.
  /// @return StoreResult owning a live TransactionSubscription on admission, or a synchronous StoreError.
  /// @pre Call on the application thread outside composition.
  StoreResult<TransactionSubscription> ObserveTransactions(TransactionCallback on_update) const;

  /// @brief Explicitly queries all transactions that remain unfinished, unconsumed, or unacknowledged in the store.
  ///
  /// Complements ObserveTransactions() for manual "check pending orders" recovery actions.
  /// @return Lazy Task yielding unfinished Transaction snapshots, or a StoreError on failure.
  /// @pre Call and await on the application thread inside a live TaskScope.
  Task<StoreResult<std::vector<Transaction>>> QueryUnfinishedTransactionsAsync() const;

  /// @brief Explicitly finishes, consumes, or acknowledges a verified transaction to close the anti-loss loop.
  ///
  /// Call only after your backend has verified Transaction::verification and durably granted the user's goods.
  /// Calling this method on a transaction that is already finished succeeds idempotently. Passing a Pending or Revoked
  /// transaction fails with StoreErrorCode::InvalidArgument.
  /// @param transaction Transaction snapshot obtained from PurchaseAsync(), ObserveTransactions(), or unfinished query.
  /// @param mode Explicit Consume/Acknowledge directive, or FinishMode::Auto to derive from transaction.product_kind.
  /// @return Lazy Task yielding success without a payload, or a StoreError on failure.
  /// @pre Call and await on the application thread inside a live TaskScope.
  Task<StoreResult<void>> FinishTransactionAsync(
      const Transaction& transaction, FinishMode mode = FinishMode::Auto) const;

  /// @brief Queries currently active non-consumable and subscription entitlements in the store ledger.
  /// @return Lazy Task yielding active Entitlement snapshots, or a StoreError on failure.
  /// @pre Call and await on the application thread inside a live TaskScope.
  Task<StoreResult<std::vector<Entitlement>>> QueryEntitlementsAsync() const;

  /// @brief Explicitly synchronizes historical purchases across devices and returns active entitlements.
  ///
  /// On Apple platforms, invokes AppStore.sync() (which may prompt for Apple Account authentication). Bind this method
  /// to a user-initiated "Restore Purchases" button rather than calling it silently on launch.
  /// @return Lazy Task yielding restored active Entitlement snapshots, or a StoreError on failure.
  /// @pre Call and await on the application thread inside a live TaskScope.
  Task<StoreResult<std::vector<Entitlement>>> RestorePurchasesAsync() const;

  /// @brief Opens the operating system or store subscription management interface.
  /// @param owner Optional originating window used to anchor native sheet presentation on Apple/Android.
  /// @return Lazy Task yielding success when presentation completes or launches, or StoreErrorCode::Unsupported if the
  /// active provider does not expose subscription management UI.
  /// @pre Call and await on the application thread inside a live TaskScope.
  Task<StoreResult<void>> ShowManageSubscriptionsAsync(std::optional<WindowHandle> owner = {}) const;

  /// @brief Presents the native store offer code redemption sheet (supported on iOS).
  /// @param owner Optional originating window used to anchor native sheet presentation.
  /// @return Lazy Task yielding success when the redemption flow completes, or StoreErrorCode::Unsupported on platforms
  /// without a native offer code sheet.
  /// @pre Call and await on the application thread inside a live TaskScope.
  Task<StoreResult<void>> PresentOfferCodeRedemptionAsync(std::optional<WindowHandle> owner = {}) const;

private:
  explicit Store(std::weak_ptr<detail::StoreServiceImpl> impl);

  std::weak_ptr<detail::StoreServiceImpl> impl_;

  friend void InstallWithOptions(ApplicationContext& context, InstallOptions options);
};

/// @brief Installs Store into the application using default platform provider selection.
///
/// Installation registers only the service and lazy factories; it never initializes store SDKs, accesses the network,
/// or displays authentication prompts.
/// @param context Borrowed application installation context; not retained after this function returns.
/// @pre Register once in AppOptions::application_hooks before calling UseService<Store>() or UseStore().
/// @code{.cpp}
/// const huxerui::Application application{
///     App,
///     {.application_hooks = {huxerui::inapppurchase::Install}},
/// };
/// @endcode
/// @see InstallWithOptions(), MakeInstallHook(), UseStore()
void Install(ApplicationContext& context);

/// @brief Installs Store with explicit provider selection and custom C++ StoreProvider registrations.
/// @param context Borrowed application installation context; not retained after this function returns.
/// @param options Preferred provider identifier, built-in toggle, and custom provider registrations.
/// @pre Call once during AppOptions::application_hooks.
/// @throws std::invalid_argument If a ProviderRegistration has an empty provider_id, duplicate provider_id, or empty
/// factory, or if preferred_provider_id contains embedded null bytes.
/// @see Install(), MakeInstallHook()
void InstallWithOptions(ApplicationContext& context, InstallOptions options);

/// @brief Creates an ApplicationHook that installs Store with explicit provider options.
/// @param options Provider configuration retained by the returned hook until installation executes.
/// @return An ApplicationHook suitable for AppOptions::application_hooks.
/// @code{.cpp}
/// const huxerui::Application application{
///     App,
///     {.application_hooks = {huxerui::inapppurchase::MakeInstallHook({
///          .preferred_provider_id = std::string(huxerui::inapppurchase::kProviderAppleStoreKit2),
///      })}},
/// };
/// @endcode
/// @see Install(), InstallWithOptions()
ApplicationHook MakeInstallHook(InstallOptions options);

/// @brief Acquires the installed application-wide Store service.
///
/// Equivalent to `huxerui::UseService<huxerui::inapppurchase::Store>()`. Callable during composition or from
/// application-thread handlers; asynchronous methods on the returned Store must still be launched outside composition.
/// @return Retained shared pointer to the installed Store service.
/// @pre Install(), InstallWithOptions(), or MakeInstallHook() must have been registered in AppOptions::application_hooks.
/// @throws std::logic_error If Store was not installed or no live application context exists.
std::shared_ptr<Store> UseStore();

} // namespace huxerui::inapppurchase
