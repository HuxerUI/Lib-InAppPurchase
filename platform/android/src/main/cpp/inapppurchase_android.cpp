#include <huxerui/android/jni.h>
#include <huxerui/android/platform_registry.h>

#include "../../../../../src/inapppurchase_internal.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace huxerui::inapppurchase::detail {

namespace {

constexpr char kAndroidModuleName[] = "inapppurchase/AndroidModule";
constexpr char kAndroidFactoryClass[] = "org.huxerui.lib.inapppurchase.InAppPurchaseModule$Factory";

struct AndroidModuleOptions {
  std::string preferred_provider_id;
  std::map<std::string, std::string> provider_config;

  static PlatformPayload Encode(const AndroidModuleOptions& value) {
    PlatformPayload::Object obj;
    if (!value.preferred_provider_id.empty()) {
      obj.emplace("preferredProviderId", PlatformPayload(value.preferred_provider_id));
    }
    if (!value.provider_config.empty()) {
      PlatformPayload::Object cfg;
      for (const auto& [k, v] : value.provider_config) {
        cfg.emplace(k, PlatformPayload(v));
      }
      obj.emplace("providerConfig", PlatformPayload(std::move(cfg)));
    }
    return PlatformPayload(std::move(obj));
  }
};

struct RawPayload {
  PlatformPayload value;

  static RawPayload Decode(const PlatformPayload& payload) { return {payload}; }
};

struct TransactionUpdateEvent : Event<void(const RawPayload&)> {
  static constexpr std::string_view Name = "transactionUpdate";
};

std::string GetStringField(const PlatformPayload::Object& obj, std::string_view key, std::string fallback = {}) {
  const auto it = obj.find(key);
  if (it != obj.end() && it->second.Kind() == PlatformPayloadKind::String) {
    return std::string(it->second.AsString());
  }
  return fallback;
}

bool GetBoolField(const PlatformPayload::Object& obj, std::string_view key, bool fallback = false) {
  const auto it = obj.find(key);
  if (it != obj.end() && it->second.Kind() == PlatformPayloadKind::Boolean) {
    return it->second.AsBoolean();
  }
  return fallback;
}

std::int64_t GetInt64Field(const PlatformPayload::Object& obj, std::string_view key, std::int64_t fallback = 0) {
  const auto it = obj.find(key);
  if (it != obj.end() && it->second.Kind() == PlatformPayloadKind::Integer) {
    return it->second.AsInteger();
  }
  return fallback;
}

std::optional<std::chrono::system_clock::time_point> GetEpochMillisField(
    const PlatformPayload::Object& obj, std::string_view key) {
  const auto it = obj.find(key);
  if (it != obj.end() && it->second.Kind() == PlatformPayloadKind::Integer) {
    return std::chrono::system_clock::time_point{std::chrono::milliseconds{it->second.AsInteger()}};
  }
  return std::nullopt;
}

std::string EncodeProductKind(ProductKind kind) {
  switch (kind) {
    case ProductKind::Consumable: return "consumable";
    case ProductKind::NonConsumable: return "non-consumable";
    case ProductKind::AutoRenewableSubscription: return "auto-renewable";
    case ProductKind::NonRenewableSubscription: return "non-renewable";
  }
  return "consumable";
}

ProductKind DecodeProductKind(std::string_view value) {
  if (value == "non-consumable") return ProductKind::NonConsumable;
  if (value == "auto-renewable") return ProductKind::AutoRenewableSubscription;
  if (value == "non-renewable") return ProductKind::NonRenewableSubscription;
  return ProductKind::Consumable;
}

PeriodUnit DecodePeriodUnit(std::string_view value) {
  if (value == "day") return PeriodUnit::Day;
  if (value == "week") return PeriodUnit::Week;
  if (value == "year") return PeriodUnit::Year;
  return PeriodUnit::Month;
}

PricingRecurrence DecodePricingRecurrence(std::string_view value) {
  if (value == "non-recurring") return PricingRecurrence::NonRecurring;
  if (value == "finite") return PricingRecurrence::FiniteRecurring;
  return PricingRecurrence::InfiniteRecurring;
}

OfferKind DecodeOfferKind(std::string_view value) {
  if (value == "introductory") return OfferKind::Introductory;
  if (value == "promotional") return OfferKind::Promotional;
  if (value == "win-back") return OfferKind::WinBack;
  if (value == "developer-determined") return OfferKind::DeveloperDetermined;
  return OfferKind::BasePlan;
}

StoreEnvironment DecodeEnvironment(std::string_view value) {
  if (value == "production") return StoreEnvironment::Production;
  if (value == "sandbox") return StoreEnvironment::Sandbox;
  if (value == "local-test") return StoreEnvironment::LocalTest;
  return StoreEnvironment::Unknown;
}

OwnershipKind DecodeOwnership(std::string_view value) {
  if (value == "purchased") return OwnershipKind::Purchased;
  if (value == "family-shared") return OwnershipKind::FamilyShared;
  return OwnershipKind::Unknown;
}

TransactionStatus DecodeTransactionStatus(std::string_view value) {
  if (value == "purchased") return TransactionStatus::Purchased;
  if (value == "restored") return TransactionStatus::Restored;
  if (value == "revoked") return TransactionStatus::Revoked;
  return TransactionStatus::Pending;
}

VerificationFormat DecodeVerificationFormat(std::string_view value) {
  if (value == "apple-jws") return VerificationFormat::AppleJws;
  if (value == "google-play") return VerificationFormat::GooglePlayPurchase;
  return VerificationFormat::OpaqueProviderPayload;
}

LocalVerificationStatus DecodeLocalVerification(std::string_view value) {
  if (value == "verified") return LocalVerificationStatus::VerifiedByStoreSdk;
  if (value == "failed") return LocalVerificationStatus::Failed;
  return LocalVerificationStatus::NotChecked;
}

std::string EncodeReplacementMode(SubscriptionReplacementMode mode) {
  switch (mode) {
    case SubscriptionReplacementMode::WithTimeProration: return "with-time-proration";
    case SubscriptionReplacementMode::ChargeProratedPrice: return "charge-prorated-price";
    case SubscriptionReplacementMode::WithoutProration: return "without-proration";
    case SubscriptionReplacementMode::Deferred: return "deferred";
    case SubscriptionReplacementMode::ChargeFullPrice: return "charge-full-price";
  }
  return "with-time-proration";
}

StoreErrorCode DecodeErrorCode(std::string_view code) {
  if (code.starts_with("inapppurchase/")) {
    code.remove_prefix(std::string_view("inapppurchase/").size());
  }
  if (code == "unsupported") return StoreErrorCode::Unsupported;
  if (code == "no-provider") return StoreErrorCode::NoProvider;
  if (code == "billing-unavailable") return StoreErrorCode::BillingUnavailable;
  if (code == "not-configured") return StoreErrorCode::NotConfigured;
  if (code == "invalid-argument") return StoreErrorCode::InvalidArgument;
  if (code == "product-not-found") return StoreErrorCode::ProductNotFound;
  if (code == "user-canceled") return StoreErrorCode::UserCanceled;
  if (code == "already-owned") return StoreErrorCode::AlreadyOwned;
  if (code == "not-owned") return StoreErrorCode::NotOwned;
  if (code == "payment-declined") return StoreErrorCode::PaymentDeclined;
  if (code == "network-error") return StoreErrorCode::NetworkError;
  if (code == "verification-failed") return StoreErrorCode::VerificationFailed;
  if (code == "busy") return StoreErrorCode::Busy;
  if (code == "closed") return StoreErrorCode::Closed;
  return StoreErrorCode::PlatformFailure;
}

StoreError MapPlatformError(const PlatformError& err) {
  std::string provider_id;
  std::optional<std::int64_t> provider_code;
  bool retryable = false;
  if (err.details.Kind() == PlatformPayloadKind::Object) {
    const auto& details = err.details.AsObject();
    provider_id = GetStringField(details, "providerId");
    if (const auto it = details.find("providerCode");
        it != details.end() && it->second.Kind() == PlatformPayloadKind::Integer) {
      provider_code = it->second.AsInteger();
    }
    retryable = GetBoolField(details, "retryable");
  }
  return MakeError(
      DecodeErrorCode(err.code),
      err.message.empty() ? err.code : err.message,
      std::move(provider_id),
      provider_code,
      retryable);
}

Price DecodePrice(const PlatformPayload& payload) {
  Price price;
  if (payload.Kind() != PlatformPayloadKind::Object) {
    return price;
  }
  const auto& obj = payload.AsObject();
  price.amount_micros = GetInt64Field(obj, "amountMicros");
  price.currency_code = GetStringField(obj, "currencyCode");
  price.formatted = GetStringField(obj, "formatted");
  return price;
}

VerificationPayload DecodeVerification(const PlatformPayload& payload) {
  VerificationPayload out;
  if (payload.Kind() != PlatformPayloadKind::Object) {
    return out;
  }
  const auto& obj = payload.AsObject();
  out.format = DecodeVerificationFormat(GetStringField(obj, "format"));
  out.token = GetStringField(obj, "token");
  out.signed_data = GetStringField(obj, "signedData");
  out.signature = GetStringField(obj, "signature");
  out.signature_algorithm = GetStringField(obj, "signatureAlgorithm");
  out.local_verification = DecodeLocalVerification(GetStringField(obj, "localVerification"));
  if (const auto it = obj.find("providerFields");
      it != obj.end() && it->second.Kind() == PlatformPayloadKind::Object) {
    for (const auto& [k, v] : it->second.AsObject()) {
      if (v.Kind() == PlatformPayloadKind::String) {
        out.provider_fields.emplace(k, std::string(v.AsString()));
      }
    }
  }
  return out;
}

Transaction DecodeTransaction(const PlatformPayload& payload) {
  Transaction tx;
  if (payload.Kind() != PlatformPayloadKind::Object) {
    return tx;
  }
  const auto& obj = payload.AsObject();
  tx.provider_id = GetStringField(obj, "providerId");
  tx.transaction_id = GetStringField(obj, "transactionId");
  tx.original_transaction_id = GetStringField(obj, "originalTransactionId");
  tx.product_id = GetStringField(obj, "productId");
  tx.product_kind = DecodeProductKind(GetStringField(obj, "productKind"));
  tx.quantity = static_cast<std::uint32_t>(GetInt64Field(obj, "quantity", 1));
  tx.status = DecodeTransactionStatus(GetStringField(obj, "status"));
  tx.environment = DecodeEnvironment(GetStringField(obj, "environment"));
  tx.ownership = DecodeOwnership(GetStringField(obj, "ownership"));
  tx.purchase_time = GetEpochMillisField(obj, "purchaseTimeMs");
  tx.expiration_time = GetEpochMillisField(obj, "expirationTimeMs");
  tx.revocation_time = GetEpochMillisField(obj, "revocationTimeMs");
  const std::string account = GetStringField(obj, "accountToken");
  if (!account.empty()) {
    tx.account_token = account;
  }
  tx.requires_finish = GetBoolField(obj, "requiresFinish");
  if (const auto it = obj.find("verification"); it != obj.end()) {
    tx.verification = DecodeVerification(it->second);
  }
  return tx;
}

PlatformPayload EncodeTransaction(const Transaction& tx) {
  PlatformPayload::Object verification;
  verification.emplace("token", PlatformPayload(tx.verification.token));
  verification.emplace("signedData", PlatformPayload(tx.verification.signed_data));
  verification.emplace("signature", PlatformPayload(tx.verification.signature));

  PlatformPayload::Object obj;
  obj.emplace("providerId", PlatformPayload(tx.provider_id));
  obj.emplace("transactionId", PlatformPayload(tx.transaction_id));
  obj.emplace("originalTransactionId", PlatformPayload(tx.original_transaction_id));
  obj.emplace("productId", PlatformPayload(tx.product_id));
  obj.emplace("productKind", PlatformPayload(EncodeProductKind(tx.product_kind)));
  obj.emplace("quantity", PlatformPayload(static_cast<std::int64_t>(tx.quantity)));
  obj.emplace("verification", PlatformPayload(std::move(verification)));
  return PlatformPayload(std::move(obj));
}

Entitlement DecodeEntitlement(const PlatformPayload& payload) {
  Entitlement ent;
  if (payload.Kind() != PlatformPayloadKind::Object) {
    return ent;
  }
  const auto& obj = payload.AsObject();
  ent.provider_id = GetStringField(obj, "providerId");
  ent.product_id = GetStringField(obj, "productId");
  ent.product_kind = DecodeProductKind(GetStringField(obj, "productKind"));
  ent.transaction_id = GetStringField(obj, "transactionId");
  ent.original_transaction_id = GetStringField(obj, "originalTransactionId");
  ent.ownership = DecodeOwnership(GetStringField(obj, "ownership"));
  ent.environment = DecodeEnvironment(GetStringField(obj, "environment"));
  ent.purchase_time = GetEpochMillisField(obj, "purchaseTimeMs");
  ent.expiration_time = GetEpochMillisField(obj, "expirationTimeMs");
  if (const auto it = obj.find("autoRenewEnabled");
      it != obj.end() && it->second.Kind() == PlatformPayloadKind::Boolean) {
    ent.auto_renew_enabled = it->second.AsBoolean();
  }
  if (const auto it = obj.find("verification"); it != obj.end()) {
    ent.verification = DecodeVerification(it->second);
  }
  return ent;
}

Product DecodeProduct(const PlatformPayload& payload) {
  Product product;
  if (payload.Kind() != PlatformPayloadKind::Object) {
    return product;
  }
  const auto& obj = payload.AsObject();
  product.id = GetStringField(obj, "id");
  product.kind = DecodeProductKind(GetStringField(obj, "kind"));
  product.title = GetStringField(obj, "title");
  product.description = GetStringField(obj, "description");
  if (const auto it = obj.find("price"); it != obj.end()) {
    product.price = DecodePrice(it->second);
  }
  if (const auto sub_it = obj.find("subscription");
      sub_it != obj.end() && sub_it->second.Kind() == PlatformPayloadKind::Object) {
    const auto& sub_obj = sub_it->second.AsObject();
    SubscriptionInfo sub;
    sub.group_id = GetStringField(sub_obj, "groupId");
    const std::string unit_str = GetStringField(sub_obj, "defaultPeriodUnit");
    if (!unit_str.empty()) {
      sub.default_period = SubscriptionPeriod{
          .unit = DecodePeriodUnit(unit_str),
          .value = static_cast<std::uint32_t>(GetInt64Field(sub_obj, "defaultPeriodValue", 1)),
      };
    }
    if (const auto offers_it = sub_obj.find("offers");
        offers_it != sub_obj.end() && offers_it->second.Kind() == PlatformPayloadKind::List) {
      for (const auto& offer_item : offers_it->second.AsList()) {
        if (offer_item.Kind() != PlatformPayloadKind::Object) continue;
        const auto& offer_obj = offer_item.AsObject();
        SubscriptionOffer offer;
        offer.offer_token = GetStringField(offer_obj, "offerToken");
        const std::string base_plan = GetStringField(offer_obj, "basePlanId");
        if (!base_plan.empty()) {
          offer.base_plan_id = base_plan;
        }
        const std::string offer_id = GetStringField(offer_obj, "offerId");
        if (!offer_id.empty()) {
          offer.offer_id = offer_id;
        }
        offer.kind = DecodeOfferKind(GetStringField(offer_obj, "kind"));
        if (const auto phases_it = offer_obj.find("pricingPhases");
            phases_it != offer_obj.end() && phases_it->second.Kind() == PlatformPayloadKind::List) {
          for (const auto& phase_item : phases_it->second.AsList()) {
            if (phase_item.Kind() != PlatformPayloadKind::Object) continue;
            const auto& phase_obj = phase_item.AsObject();
            PricingPhase phase;
            if (const auto p_it = phase_obj.find("price"); p_it != phase_obj.end()) {
              phase.price = DecodePrice(p_it->second);
            }
            phase.billing_period.unit = DecodePeriodUnit(GetStringField(phase_obj, "periodUnit"));
            phase.billing_period.value =
                static_cast<std::uint32_t>(GetInt64Field(phase_obj, "periodValue", 1));
            phase.billing_cycle_count =
                static_cast<std::uint32_t>(GetInt64Field(phase_obj, "cycleCount", 0));
            phase.recurrence = DecodePricingRecurrence(GetStringField(phase_obj, "recurrence"));
            offer.pricing_phases.push_back(std::move(phase));
          }
        }
        if (const auto tags_it = offer_obj.find("offerTags");
            tags_it != offer_obj.end() && tags_it->second.Kind() == PlatformPayloadKind::List) {
          for (const auto& tag_item : tags_it->second.AsList()) {
            if (tag_item.Kind() == PlatformPayloadKind::String) {
              offer.offer_tags.emplace_back(tag_item.AsString());
            }
          }
        }
        sub.offers.push_back(std::move(offer));
      }
    }
    product.subscription = std::move(sub);
  }
  return product;
}

StoreAvailability DecodeAvailability(std::string_view value) {
  if (value == "available") return StoreAvailability::Available;
  if (value == "billing-unavailable") return StoreAvailability::BillingUnavailable;
  if (value == "not-configured") return StoreAvailability::NotConfigured;
  if (value == "no-provider") return StoreAvailability::NoProviderRegistered;
  return StoreAvailability::UnsupportedPlatform;
}

class AndroidStoreProvider final : public StoreProvider {
public:
  AndroidStoreProvider(PlatformChannel channel, std::string provider_id)
      : channel_(std::move(channel)), provider_id_(std::move(provider_id)) {}

  std::string ProviderId() const override { return provider_id_; }

  ProviderCancelHandle QueryCapabilities(ProviderCallback<StoreCapabilities> completion) override {
    const PlatformRequestId req_id = channel_.Invoke<RawPayload>(
        "queryCapabilities",
        PlatformPayload{},
        [completion = std::move(completion)](PlatformResult<RawPayload> res) {
          if (const auto* err = std::get_if<PlatformError>(&res)) {
            completion(StoreResult<StoreCapabilities>::Failure(MapPlatformError(*err)));
            return;
          }
          const auto& payload = std::get<RawPayload>(res).value;
          StoreCapabilities caps;
          if (payload.Kind() == PlatformPayloadKind::Object) {
            const auto& obj = payload.AsObject();
            caps.availability = DecodeAvailability(GetStringField(obj, "availability"));
            caps.provider_id = GetStringField(obj, "providerId", std::string(kProviderUnsupported));
            caps.provider_display_name = GetStringField(obj, "providerDisplayName");
            caps.supports_consumables = GetBoolField(obj, "supportsConsumables");
            caps.supports_non_consumables = GetBoolField(obj, "supportsNonConsumables");
            caps.supports_auto_renewable_subscriptions = GetBoolField(obj, "supportsAutoRenewableSubscriptions");
            caps.supports_non_renewable_subscriptions = GetBoolField(obj, "supportsNonRenewableSubscriptions");
            caps.supports_subscription_offers = GetBoolField(obj, "supportsSubscriptionOffers");
            caps.supports_subscription_change = GetBoolField(obj, "supportsSubscriptionChange");
            caps.supports_restore_purchases = GetBoolField(obj, "supportsRestorePurchases");
            caps.supports_pending_transactions = GetBoolField(obj, "supportsPendingTransactions");
            caps.supports_quantity = GetBoolField(obj, "supportsQuantity");
            caps.supports_account_token = GetBoolField(obj, "supportsAccountToken");
            caps.supports_manage_subscriptions_ui = GetBoolField(obj, "supportsManageSubscriptionsUi");
            caps.supports_offer_code_redemption_ui = GetBoolField(obj, "supportsOfferCodeRedemptionUi");
            caps.supports_storefront_query = GetBoolField(obj, "supportsStorefrontQuery");
          }
          completion(StoreResult<StoreCapabilities>::Success(std::move(caps)));
        });
    return MakeCancel(req_id);
  }

  ProviderCancelHandle QueryStorefront(ProviderCallback<StorefrontInfo> completion) override {
    const PlatformRequestId req_id = channel_.Invoke<RawPayload>(
        "queryStorefront",
        PlatformPayload{},
        [completion = std::move(completion)](PlatformResult<RawPayload> res) {
          if (const auto* err = std::get_if<PlatformError>(&res)) {
            completion(StoreResult<StorefrontInfo>::Failure(MapPlatformError(*err)));
            return;
          }
          const auto& payload = std::get<RawPayload>(res).value;
          StorefrontInfo info;
          if (payload.Kind() == PlatformPayloadKind::Object) {
            const auto& obj = payload.AsObject();
            info.country_code = GetStringField(obj, "countryCode");
            info.currency_code = GetStringField(obj, "currencyCode");
          }
          completion(StoreResult<StorefrontInfo>::Success(std::move(info)));
        });
    return MakeCancel(req_id);
  }

  ProviderCancelHandle QueryProducts(
      ProductQuery query, ProviderCallback<ProductQueryResult> completion) override {
    PlatformPayload::List descriptors;
    descriptors.reserve(query.products.size());
    for (const auto& item : query.products) {
      PlatformPayload::Object entry;
      entry.emplace("id", PlatformPayload(item.id));
      entry.emplace("kind", PlatformPayload(EncodeProductKind(item.kind)));
      descriptors.emplace_back(std::move(entry));
    }
    PlatformPayload::Object args;
    args.emplace("products", PlatformPayload(std::move(descriptors)));

    const PlatformRequestId req_id = channel_.Invoke<RawPayload>(
        "queryProducts",
        PlatformPayload(std::move(args)),
        [completion = std::move(completion)](PlatformResult<RawPayload> res) {
          if (const auto* err = std::get_if<PlatformError>(&res)) {
            completion(StoreResult<ProductQueryResult>::Failure(MapPlatformError(*err)));
            return;
          }
          ProductQueryResult out;
          const auto& payload = std::get<RawPayload>(res).value;
          if (payload.Kind() == PlatformPayloadKind::Object) {
            const auto& obj = payload.AsObject();
            if (const auto it = obj.find("products");
                it != obj.end() && it->second.Kind() == PlatformPayloadKind::List) {
              for (const auto& item : it->second.AsList()) {
                out.products.push_back(DecodeProduct(item));
              }
            }
            if (const auto it = obj.find("invalidProductIds");
                it != obj.end() && it->second.Kind() == PlatformPayloadKind::List) {
              for (const auto& item : it->second.AsList()) {
                if (item.Kind() == PlatformPayloadKind::String) {
                  out.invalid_product_ids.emplace_back(item.AsString());
                }
              }
            }
          }
          completion(StoreResult<ProductQueryResult>::Success(std::move(out)));
        });
    return MakeCancel(req_id);
  }

  ProviderCancelHandle Purchase(PurchaseRequest request, ProviderCallback<PurchaseOutcome> completion) override {
    PlatformPayload::Object args;
    args.emplace("productId", PlatformPayload(request.product_id));
    args.emplace("productKind", PlatformPayload(EncodeProductKind(request.product_kind)));
    args.emplace("quantity", PlatformPayload(static_cast<std::int64_t>(request.quantity)));
    if (request.offer_token.has_value()) {
      args.emplace("offerToken", PlatformPayload(*request.offer_token));
    }
    if (request.account_token.has_value()) {
      args.emplace("accountToken", PlatformPayload(*request.account_token));
    }
    if (request.profile_token.has_value()) {
      args.emplace("profileToken", PlatformPayload(*request.profile_token));
    }
    if (request.subscription_change.has_value()) {
      PlatformPayload::Object change;
      change.emplace("oldPurchaseToken", PlatformPayload(request.subscription_change->old_purchase_token));
      change.emplace(
          "replacementMode",
          PlatformPayload(EncodeReplacementMode(request.subscription_change->replacement_mode)));
      args.emplace("subscriptionChange", PlatformPayload(std::move(change)));
    }
    if (!request.provider_extras.empty()) {
      PlatformPayload::Object extras;
      for (const auto& [k, v] : request.provider_extras) {
        extras.emplace(k, PlatformPayload(v));
      }
      args.emplace("providerExtras", PlatformPayload(std::move(extras)));
    }

    const PlatformRequestId req_id = channel_.Invoke<RawPayload>(
        "purchase",
        PlatformPayload(std::move(args)),
        [completion = std::move(completion)](PlatformResult<RawPayload> res) {
          if (const auto* err = std::get_if<PlatformError>(&res)) {
            completion(StoreResult<PurchaseOutcome>::Failure(MapPlatformError(*err)));
            return;
          }
          PurchaseOutcome outcome;
          const auto& payload = std::get<RawPayload>(res).value;
          if (payload.Kind() == PlatformPayloadKind::Object) {
            const auto& obj = payload.AsObject();
            outcome.status = GetStringField(obj, "status") == "purchased"
                                 ? PurchaseStatus::Purchased
                                 : PurchaseStatus::Pending;
            if (const auto it = obj.find("transaction"); it != obj.end()) {
              outcome.transaction = DecodeTransaction(it->second);
            }
          }
          completion(StoreResult<PurchaseOutcome>::Success(std::move(outcome)));
        });
    return MakeCancel(req_id);
  }

  StoreResult<ProviderCancelHandle> StartObservingTransactions(ProviderTransactionSink sink) override {
    channel_.On<TransactionUpdateEvent>([sink](const RawPayload& raw) {
      const PlatformPayload& payload = raw.value;
      if (payload.Kind() != PlatformPayloadKind::Object) {
        return;
      }
      const auto& obj = payload.AsObject();
      if (!GetBoolField(obj, "ok", false)) {
        std::optional<std::int64_t> provider_code;
        if (const auto it = obj.find("providerCode");
            it != obj.end() && it->second.Kind() == PlatformPayloadKind::Integer) {
          provider_code = it->second.AsInteger();
        }
        sink(StoreResult<TransactionUpdate>::Failure(MakeError(
            DecodeErrorCode(GetStringField(obj, "errorCode")),
            GetStringField(obj, "errorMessage", "Android store observer error"),
            GetStringField(obj, "providerId"),
            provider_code,
            GetBoolField(obj, "retryable"))));
        return;
      }
      if (const auto it = obj.find("transaction"); it != obj.end()) {
        sink(StoreResult<TransactionUpdate>::Success(
            TransactionUpdate{.transaction = DecodeTransaction(it->second)}));
      }
    });

    channel_.Invoke<std::monostate>(
        "startObservingTransactions",
        PlatformPayload{},
        [sink](PlatformResult<std::monostate> res) {
          if (const auto* err = std::get_if<PlatformError>(&res)) {
            sink(StoreResult<TransactionUpdate>::Failure(MapPlatformError(*err)));
          }
        });

    PlatformChannel channel = channel_;
    return StoreResult<ProviderCancelHandle>::Success([channel]() mutable {
      channel.Invoke<std::monostate>(
          "stopObservingTransactions", PlatformPayload{}, [](PlatformResult<std::monostate>) {});
    });
  }

  ProviderCancelHandle QueryUnfinishedTransactions(
      ProviderCallback<std::vector<Transaction>> completion) override {
    const PlatformRequestId req_id = channel_.Invoke<RawPayload>(
        "queryUnfinishedTransactions",
        PlatformPayload{},
        [completion = std::move(completion)](PlatformResult<RawPayload> res) {
          if (const auto* err = std::get_if<PlatformError>(&res)) {
            completion(StoreResult<std::vector<Transaction>>::Failure(MapPlatformError(*err)));
            return;
          }
          std::vector<Transaction> items;
          const auto& payload = std::get<RawPayload>(res).value;
          if (payload.Kind() == PlatformPayloadKind::List) {
            for (const auto& item : payload.AsList()) {
              items.push_back(DecodeTransaction(item));
            }
          }
          completion(StoreResult<std::vector<Transaction>>::Success(std::move(items)));
        });
    return MakeCancel(req_id);
  }

  ProviderCancelHandle FinishTransaction(
      Transaction transaction, FinishMode resolved_mode, ProviderCallback<void> completion) override {
    PlatformPayload::Object args;
    args.emplace("transaction", EncodeTransaction(transaction));
    args.emplace(
        "finishMode", PlatformPayload(resolved_mode == FinishMode::Consume ? "consume" : "acknowledge"));

    const PlatformRequestId req_id = channel_.Invoke<std::monostate>(
        "finishTransaction",
        PlatformPayload(std::move(args)),
        [completion = std::move(completion)](PlatformResult<std::monostate> res) {
          if (const auto* err = std::get_if<PlatformError>(&res)) {
            completion(StoreResult<void>::Failure(MapPlatformError(*err)));
            return;
          }
          completion(StoreResult<void>::Success());
        });
    return MakeCancel(req_id);
  }

  ProviderCancelHandle QueryEntitlements(ProviderCallback<std::vector<Entitlement>> completion) override {
    const PlatformRequestId req_id = channel_.Invoke<RawPayload>(
        "queryEntitlements",
        PlatformPayload{},
        [completion = std::move(completion)](PlatformResult<RawPayload> res) {
          if (const auto* err = std::get_if<PlatformError>(&res)) {
            completion(StoreResult<std::vector<Entitlement>>::Failure(MapPlatformError(*err)));
            return;
          }
          std::vector<Entitlement> items;
          const auto& payload = std::get<RawPayload>(res).value;
          if (payload.Kind() == PlatformPayloadKind::List) {
            for (const auto& item : payload.AsList()) {
              items.push_back(DecodeEntitlement(item));
            }
          }
          completion(StoreResult<std::vector<Entitlement>>::Success(std::move(items)));
        });
    return MakeCancel(req_id);
  }

  ProviderCancelHandle RestorePurchases(ProviderCallback<std::vector<Entitlement>> completion) override {
    const PlatformRequestId req_id = channel_.Invoke<RawPayload>(
        "restorePurchases",
        PlatformPayload{},
        [completion = std::move(completion)](PlatformResult<RawPayload> res) {
          if (const auto* err = std::get_if<PlatformError>(&res)) {
            completion(StoreResult<std::vector<Entitlement>>::Failure(MapPlatformError(*err)));
            return;
          }
          std::vector<Entitlement> items;
          const auto& payload = std::get<RawPayload>(res).value;
          if (payload.Kind() == PlatformPayloadKind::List) {
            for (const auto& item : payload.AsList()) {
              items.push_back(DecodeEntitlement(item));
            }
          }
          completion(StoreResult<std::vector<Entitlement>>::Success(std::move(items)));
        });
    return MakeCancel(req_id);
  }

  ProviderCancelHandle ShowManageSubscriptions(
      std::optional<WindowHandle>, ProviderCallback<void> completion) override {
    const PlatformRequestId req_id = channel_.Invoke<std::monostate>(
        "showManageSubscriptions",
        PlatformPayload{},
        [completion = std::move(completion)](PlatformResult<std::monostate> res) {
          if (const auto* err = std::get_if<PlatformError>(&res)) {
            completion(StoreResult<void>::Failure(MapPlatformError(*err)));
            return;
          }
          completion(StoreResult<void>::Success());
        });
    return MakeCancel(req_id);
  }

  ProviderCancelHandle PresentOfferCodeRedemption(
      std::optional<WindowHandle>, ProviderCallback<void> completion) override {
    completion(StoreResult<void>::Failure(MakeError(
        StoreErrorCode::Unsupported,
        "Offer code redemption sheet is unsupported on Android",
        provider_id_)));
    return {};
  }

  void Shutdown() noexcept override { channel_.Close(); }

private:
  ProviderCancelHandle MakeCancel(PlatformRequestId req_id) const {
    PlatformChannel channel = channel_;
    return [channel, req_id]() mutable { channel.Cancel(req_id); };
  }

  PlatformChannel channel_;
  std::string provider_id_;
};

} // namespace

void RegisterPlatformHooks(ApplicationContext& context, const InstallOptions&) {
  android::JavaPlatformModuleFactory<PlatformChannel, AndroidModuleOptions> factory;
  factory.class_name = kAndroidFactoryClass;
  factory.create = [](PlatformChannel channel) { return channel; };
  context.RegisterPlatformModule<PlatformChannel, AndroidModuleOptions>(kAndroidModuleName, std::move(factory));
}

std::vector<ProviderRegistration> BuiltinProviderRegistrations(const InstallOptions& options) {
  const std::string preferred = options.preferred_provider_id.value_or(std::string{});
  const std::string reg_id = preferred.empty() ? std::string(kProviderGooglePlay) : preferred;
  const std::map<std::string, std::string> config = options.provider_config;
  return {
      ProviderRegistration{
          .provider_id = reg_id,
          .priority = 50,
          .factory = [preferred, reg_id, config](Runtime&) -> std::shared_ptr<StoreProvider> {
            auto channel = OpenPlatformModule<PlatformChannel>(
                kAndroidModuleName,
                AndroidModuleOptions{.preferred_provider_id = preferred, .provider_config = config});
            return std::make_shared<AndroidStoreProvider>(std::move(channel), reg_id);
          },
      },
  };
}

} // namespace huxerui::inapppurchase::detail
