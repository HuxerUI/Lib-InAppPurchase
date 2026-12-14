#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#include <huxerui/ios/platform_registry.h>

#include "../../../src/inapppurchase_internal.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

extern "C" void HUXInAppPurchaseInvoke(const void* request, void (^completion)(NSDictionary*))
    __attribute__((weak_import));
extern "C" std::uint64_t HUXInAppPurchaseStartObserver(void (^on_event)(NSDictionary*))
    __attribute__((weak_import));
extern "C" void HUXInAppPurchaseStopObserver(std::uint64_t handle) __attribute__((weak_import));

namespace huxerui::inapppurchase::detail {

namespace {

NSString* ToNSString(std::string_view value) {
  return [[NSString alloc] initWithBytes:value.data() length:value.size() encoding:NSUTF8StringEncoding];
}

std::string FromNSString(id value) {
  if ([value isKindOfClass:[NSString class]]) {
    const char* utf8 = static_cast<NSString*>(value).UTF8String;
    return utf8 ? std::string(utf8) : std::string{};
  }
  return {};
}

bool FromNSBool(id value, bool fallback = false) {
  if ([value isKindOfClass:[NSNumber class]]) {
    return static_cast<NSNumber*>(value).boolValue != NO;
  }
  return fallback;
}

std::int64_t FromNSInt64(id value, std::int64_t fallback = 0) {
  if ([value isKindOfClass:[NSNumber class]]) {
    return static_cast<NSNumber*>(value).longLongValue;
  }
  return fallback;
}

std::optional<std::chrono::system_clock::time_point> FromEpochMillis(id value) {
  if ([value isKindOfClass:[NSNumber class]]) {
    return std::chrono::system_clock::time_point{
        std::chrono::milliseconds{static_cast<NSNumber*>(value).longLongValue}};
  }
  return std::nullopt;
}

ProductKind DecodeProductKind(std::string_view value) {
  if (value == "non-consumable") return ProductKind::NonConsumable;
  if (value == "auto-renewable") return ProductKind::AutoRenewableSubscription;
  if (value == "non-renewable") return ProductKind::NonRenewableSubscription;
  return ProductKind::Consumable;
}

NSString* EncodeProductKind(ProductKind kind) {
  switch (kind) {
    case ProductKind::Consumable: return @"consumable";
    case ProductKind::NonConsumable: return @"non-consumable";
    case ProductKind::AutoRenewableSubscription: return @"auto-renewable";
    case ProductKind::NonRenewableSubscription: return @"non-renewable";
  }
  return @"consumable";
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

StoreErrorCode DecodeErrorCode(std::string_view code) {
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

StoreError DecodeError(NSDictionary* dict) {
  const std::string code_str = FromNSString(dict[@"errorCode"]);
  std::string message = FromNSString(dict[@"errorMessage"]);
  if (message.empty()) {
    message = "iOS StoreKit 2 operation failed";
  }
  std::optional<std::int64_t> provider_code;
  if ([dict[@"providerCode"] isKindOfClass:[NSNumber class]]) {
    provider_code = static_cast<NSNumber*>(dict[@"providerCode"]).longLongValue;
  }
  return MakeError(
      DecodeErrorCode(code_str),
      std::move(message),
      std::string(kProviderAppleStoreKit2),
      provider_code,
      FromNSBool(dict[@"retryable"], false));
}

Price DecodePrice(NSDictionary* dict) {
  Price price;
  if (![dict isKindOfClass:[NSDictionary class]]) {
    return price;
  }
  price.amount_micros = FromNSInt64(dict[@"amountMicros"]);
  price.currency_code = FromNSString(dict[@"currencyCode"]);
  price.formatted = FromNSString(dict[@"formatted"]);
  return price;
}

VerificationPayload DecodeVerification(NSDictionary* dict) {
  VerificationPayload payload;
  if (![dict isKindOfClass:[NSDictionary class]]) {
    return payload;
  }
  payload.format = DecodeVerificationFormat(FromNSString(dict[@"format"]));
  payload.token = FromNSString(dict[@"token"]);
  payload.signed_data = FromNSString(dict[@"signedData"]);
  payload.signature = FromNSString(dict[@"signature"]);
  payload.signature_algorithm = FromNSString(dict[@"signatureAlgorithm"]);
  payload.local_verification = DecodeLocalVerification(FromNSString(dict[@"localVerification"]));
  if ([dict[@"providerFields"] isKindOfClass:[NSDictionary class]]) {
    NSDictionary* fields = dict[@"providerFields"];
    for (id key in fields) {
      payload.provider_fields.emplace(FromNSString(key), FromNSString(fields[key]));
    }
  }
  return payload;
}

Transaction DecodeTransaction(NSDictionary* dict) {
  Transaction tx;
  if (![dict isKindOfClass:[NSDictionary class]]) {
    return tx;
  }
  tx.provider_id = FromNSString(dict[@"providerId"]);
  if (tx.provider_id.empty()) {
    tx.provider_id = std::string(kProviderAppleStoreKit2);
  }
  tx.transaction_id = FromNSString(dict[@"transactionId"]);
  tx.original_transaction_id = FromNSString(dict[@"originalTransactionId"]);
  tx.product_id = FromNSString(dict[@"productId"]);
  tx.product_kind = DecodeProductKind(FromNSString(dict[@"productKind"]));
  tx.quantity = static_cast<std::uint32_t>(FromNSInt64(dict[@"quantity"], 1));
  tx.status = DecodeTransactionStatus(FromNSString(dict[@"status"]));
  tx.environment = DecodeEnvironment(FromNSString(dict[@"environment"]));
  tx.ownership = DecodeOwnership(FromNSString(dict[@"ownership"]));
  tx.purchase_time = FromEpochMillis(dict[@"purchaseTimeMs"]);
  tx.expiration_time = FromEpochMillis(dict[@"expirationTimeMs"]);
  tx.revocation_time = FromEpochMillis(dict[@"revocationTimeMs"]);
  if (dict[@"accountToken"] != nil) {
    const std::string token = FromNSString(dict[@"accountToken"]);
    if (!token.empty()) {
      tx.account_token = token;
    }
  }
  tx.requires_finish = FromNSBool(dict[@"requiresFinish"], false);
  tx.verification = DecodeVerification(dict[@"verification"]);
  return tx;
}

Entitlement DecodeEntitlement(NSDictionary* dict) {
  Entitlement ent;
  if (![dict isKindOfClass:[NSDictionary class]]) {
    return ent;
  }
  ent.provider_id = FromNSString(dict[@"providerId"]);
  if (ent.provider_id.empty()) {
    ent.provider_id = std::string(kProviderAppleStoreKit2);
  }
  ent.product_id = FromNSString(dict[@"productId"]);
  ent.product_kind = DecodeProductKind(FromNSString(dict[@"productKind"]));
  ent.transaction_id = FromNSString(dict[@"transactionId"]);
  ent.original_transaction_id = FromNSString(dict[@"originalTransactionId"]);
  ent.ownership = DecodeOwnership(FromNSString(dict[@"ownership"]));
  ent.environment = DecodeEnvironment(FromNSString(dict[@"environment"]));
  ent.purchase_time = FromEpochMillis(dict[@"purchaseTimeMs"]);
  ent.expiration_time = FromEpochMillis(dict[@"expirationTimeMs"]);
  if ([dict[@"autoRenewEnabled"] isKindOfClass:[NSNumber class]]) {
    ent.auto_renew_enabled = FromNSBool(dict[@"autoRenewEnabled"]);
  }
  ent.verification = DecodeVerification(dict[@"verification"]);
  return ent;
}

Product DecodeProduct(NSDictionary* dict) {
  Product product;
  if (![dict isKindOfClass:[NSDictionary class]]) {
    return product;
  }
  product.id = FromNSString(dict[@"id"]);
  product.kind = DecodeProductKind(FromNSString(dict[@"kind"]));
  product.title = FromNSString(dict[@"title"]);
  product.description = FromNSString(dict[@"description"]);
  product.price = DecodePrice(dict[@"price"]);
  if ([dict[@"subscription"] isKindOfClass:[NSDictionary class]]) {
    NSDictionary* sub_dict = dict[@"subscription"];
    SubscriptionInfo sub;
    sub.group_id = FromNSString(sub_dict[@"groupId"]);
    if (sub_dict[@"defaultPeriodUnit"] != nil) {
      sub.default_period = SubscriptionPeriod{
          .unit = DecodePeriodUnit(FromNSString(sub_dict[@"defaultPeriodUnit"])),
          .value = static_cast<std::uint32_t>(FromNSInt64(sub_dict[@"defaultPeriodValue"], 1)),
      };
    }
    if ([sub_dict[@"offers"] isKindOfClass:[NSArray class]]) {
      for (id item in static_cast<NSArray*>(sub_dict[@"offers"])) {
        if (![item isKindOfClass:[NSDictionary class]]) continue;
        NSDictionary* offer_dict = static_cast<NSDictionary*>(item);
        SubscriptionOffer offer;
        offer.offer_token = FromNSString(offer_dict[@"offerToken"]);
        if (offer_dict[@"basePlanId"] != nil) {
          offer.base_plan_id = FromNSString(offer_dict[@"basePlanId"]);
        }
        if (offer_dict[@"offerId"] != nil) {
          offer.offer_id = FromNSString(offer_dict[@"offerId"]);
        }
        offer.kind = DecodeOfferKind(FromNSString(offer_dict[@"kind"]));
        if ([offer_dict[@"pricingPhases"] isKindOfClass:[NSArray class]]) {
          for (id phase_item in static_cast<NSArray*>(offer_dict[@"pricingPhases"])) {
            if (![phase_item isKindOfClass:[NSDictionary class]]) continue;
            NSDictionary* phase_dict = static_cast<NSDictionary*>(phase_item);
            PricingPhase phase;
            phase.price = DecodePrice(phase_dict[@"price"]);
            phase.billing_period.unit = DecodePeriodUnit(FromNSString(phase_dict[@"periodUnit"]));
            phase.billing_period.value =
                static_cast<std::uint32_t>(FromNSInt64(phase_dict[@"periodValue"], 1));
            phase.billing_cycle_count =
                static_cast<std::uint32_t>(FromNSInt64(phase_dict[@"cycleCount"], 0));
            phase.recurrence = DecodePricingRecurrence(FromNSString(phase_dict[@"recurrence"]));
            offer.pricing_phases.push_back(std::move(phase));
          }
        }
        sub.offers.push_back(std::move(offer));
      }
    }
    product.subscription = std::move(sub);
  }
  return product;
}

class IOSStoreKit2Provider final : public StoreProvider {
public:
  std::string ProviderId() const override { return std::string(kProviderAppleStoreKit2); }

  ProviderCancelHandle QueryCapabilities(ProviderCallback<StoreCapabilities> completion) override {
    if (HUXInAppPurchaseInvoke == nullptr) {
      StoreCapabilities caps;
      caps.availability = StoreAvailability::NotConfigured;
      caps.provider_id = std::string(kProviderAppleStoreKit2);
      caps.provider_display_name = "Apple App Store";
      completion(StoreResult<StoreCapabilities>::Success(std::move(caps)));
      return {};
    }
    NSDictionary* request = @{@"method": @"queryCapabilities"};
    HUXInAppPurchaseInvoke((__bridge const void*)request, ^(NSDictionary* response) {
      if (!FromNSBool(response[@"ok"], false)) {
        completion(StoreResult<StoreCapabilities>::Failure(DecodeError(response)));
        return;
      }
      StoreCapabilities caps;
      const std::string avail = FromNSString(response[@"availability"]);
      caps.availability =
          avail == "available" ? StoreAvailability::Available : StoreAvailability::BillingUnavailable;
      caps.provider_id = std::string(kProviderAppleStoreKit2);
      caps.provider_display_name = FromNSString(response[@"providerDisplayName"]);
      caps.supports_consumables = FromNSBool(response[@"supportsConsumables"]);
      caps.supports_non_consumables = FromNSBool(response[@"supportsNonConsumables"]);
      caps.supports_auto_renewable_subscriptions = FromNSBool(response[@"supportsAutoRenewableSubscriptions"]);
      caps.supports_non_renewable_subscriptions = FromNSBool(response[@"supportsNonRenewableSubscriptions"]);
      caps.supports_subscription_offers = FromNSBool(response[@"supportsSubscriptionOffers"]);
      caps.supports_subscription_change = FromNSBool(response[@"supportsSubscriptionChange"]);
      caps.supports_restore_purchases = FromNSBool(response[@"supportsRestorePurchases"]);
      caps.supports_pending_transactions = FromNSBool(response[@"supportsPendingTransactions"]);
      caps.supports_quantity = FromNSBool(response[@"supportsQuantity"]);
      caps.supports_account_token = FromNSBool(response[@"supportsAccountToken"]);
      caps.supports_manage_subscriptions_ui = FromNSBool(response[@"supportsManageSubscriptionsUi"]);
      caps.supports_offer_code_redemption_ui = FromNSBool(response[@"supportsOfferCodeRedemptionUi"]);
      caps.supports_storefront_query = FromNSBool(response[@"supportsStorefrontQuery"]);
      completion(StoreResult<StoreCapabilities>::Success(std::move(caps)));
    });
    return {};
  }

  ProviderCancelHandle QueryStorefront(ProviderCallback<StorefrontInfo> completion) override {
    if (HUXInAppPurchaseInvoke == nullptr) {
      completion(StoreResult<StorefrontInfo>::Failure(BridgeUnavailableError()));
      return {};
    }
    NSDictionary* request = @{@"method": @"queryStorefront"};
    HUXInAppPurchaseInvoke((__bridge const void*)request, ^(NSDictionary* response) {
      if (!FromNSBool(response[@"ok"], false)) {
        completion(StoreResult<StorefrontInfo>::Failure(DecodeError(response)));
        return;
      }
      StorefrontInfo info{
          .country_code = FromNSString(response[@"countryCode"]),
          .currency_code = FromNSString(response[@"currencyCode"]),
      };
      completion(StoreResult<StorefrontInfo>::Success(std::move(info)));
    });
    return {};
  }

  ProviderCancelHandle QueryProducts(
      ProductQuery query, ProviderCallback<ProductQueryResult> completion) override {
    if (HUXInAppPurchaseInvoke == nullptr) {
      completion(StoreResult<ProductQueryResult>::Failure(BridgeUnavailableError()));
      return {};
    }
    NSMutableArray* descriptors = [NSMutableArray arrayWithCapacity:query.products.size()];
    for (const auto& item : query.products) {
      [descriptors addObject:@{
        @"id": ToNSString(item.id),
        @"kind": EncodeProductKind(item.kind),
      }];
    }
    NSDictionary* request = @{
      @"method": @"queryProducts",
      @"products": descriptors,
    };
    HUXInAppPurchaseInvoke((__bridge const void*)request, ^(NSDictionary* response) {
      if (!FromNSBool(response[@"ok"], false)) {
        completion(StoreResult<ProductQueryResult>::Failure(DecodeError(response)));
        return;
      }
      ProductQueryResult result;
      if ([response[@"products"] isKindOfClass:[NSArray class]]) {
        for (id item in static_cast<NSArray*>(response[@"products"])) {
          if ([item isKindOfClass:[NSDictionary class]]) {
            result.products.push_back(DecodeProduct(static_cast<NSDictionary*>(item)));
          }
        }
      }
      if ([response[@"invalidProductIds"] isKindOfClass:[NSArray class]]) {
        for (id item in static_cast<NSArray*>(response[@"invalidProductIds"])) {
          result.invalid_product_ids.push_back(FromNSString(item));
        }
      }
      completion(StoreResult<ProductQueryResult>::Success(std::move(result)));
    });
    return {};
  }

  ProviderCancelHandle Purchase(PurchaseRequest request, ProviderCallback<PurchaseOutcome> completion) override {
    if (HUXInAppPurchaseInvoke == nullptr) {
      completion(StoreResult<PurchaseOutcome>::Failure(BridgeUnavailableError()));
      return {};
    }
    NSMutableDictionary* payload = [NSMutableDictionary dictionaryWithDictionary:@{
      @"method": @"purchase",
      @"productId": ToNSString(request.product_id),
      @"productKind": EncodeProductKind(request.product_kind),
      @"quantity": @(request.quantity),
    }];
    if (request.owner.has_value()) {
      if (UIWindow* native_window = huxerui::ios::GetPlatformWindow(*request.owner)) {
        payload[@"window"] = native_window;
      }
    }
    if (request.account_token.has_value()) {
      payload[@"accountToken"] = ToNSString(*request.account_token);
    }
    if (request.promotional_offer.has_value()) {
      const auto& promo = *request.promotional_offer;
      payload[@"promotionalOffer"] = @{
        @"offerId": ToNSString(promo.offer_id),
        @"keyId": ToNSString(promo.key_id),
        @"nonce": ToNSString(promo.nonce),
        @"signature": ToNSString(promo.signature),
        @"timestampMs": @(promo.timestamp_ms),
      };
    }
    HUXInAppPurchaseInvoke((__bridge const void*)payload, ^(NSDictionary* response) {
      if (!FromNSBool(response[@"ok"], false)) {
        completion(StoreResult<PurchaseOutcome>::Failure(DecodeError(response)));
        return;
      }
      const std::string status = FromNSString(response[@"status"]);
      PurchaseOutcome outcome{
          .status = status == "purchased" ? PurchaseStatus::Purchased : PurchaseStatus::Pending,
          .transaction = DecodeTransaction(response[@"transaction"]),
      };
      completion(StoreResult<PurchaseOutcome>::Success(std::move(outcome)));
    });
    return {};
  }

  StoreResult<ProviderCancelHandle> StartObservingTransactions(ProviderTransactionSink sink) override {
    if (HUXInAppPurchaseStartObserver == nullptr || HUXInAppPurchaseStopObserver == nullptr) {
      return StoreResult<ProviderCancelHandle>::Failure(BridgeUnavailableError());
    }
    const std::uint64_t handle = HUXInAppPurchaseStartObserver(^(NSDictionary* event) {
      if (!FromNSBool(event[@"ok"], false)) {
        sink(StoreResult<TransactionUpdate>::Failure(DecodeError(event)));
        return;
      }
      sink(StoreResult<TransactionUpdate>::Success(
          TransactionUpdate{.transaction = DecodeTransaction(event[@"transaction"])}));
    });
    return StoreResult<ProviderCancelHandle>::Success([handle] { HUXInAppPurchaseStopObserver(handle); });
  }

  ProviderCancelHandle QueryUnfinishedTransactions(
      ProviderCallback<std::vector<Transaction>> completion) override {
    if (HUXInAppPurchaseInvoke == nullptr) {
      completion(StoreResult<std::vector<Transaction>>::Failure(BridgeUnavailableError()));
      return {};
    }
    NSDictionary* request = @{@"method": @"queryUnfinishedTransactions"};
    HUXInAppPurchaseInvoke((__bridge const void*)request, ^(NSDictionary* response) {
      if (!FromNSBool(response[@"ok"], false)) {
        completion(StoreResult<std::vector<Transaction>>::Failure(DecodeError(response)));
        return;
      }
      std::vector<Transaction> items;
      if ([response[@"transactions"] isKindOfClass:[NSArray class]]) {
        for (id item in static_cast<NSArray*>(response[@"transactions"])) {
          if ([item isKindOfClass:[NSDictionary class]]) {
            items.push_back(DecodeTransaction(static_cast<NSDictionary*>(item)));
          }
        }
      }
      completion(StoreResult<std::vector<Transaction>>::Success(std::move(items)));
    });
    return {};
  }

  ProviderCancelHandle FinishTransaction(
      Transaction transaction, FinishMode, ProviderCallback<void> completion) override {
    if (HUXInAppPurchaseInvoke == nullptr) {
      completion(StoreResult<void>::Failure(BridgeUnavailableError()));
      return {};
    }
    NSDictionary* request = @{
      @"method": @"finishTransaction",
      @"transactionId": ToNSString(transaction.transaction_id),
    };
    HUXInAppPurchaseInvoke((__bridge const void*)request, ^(NSDictionary* response) {
      if (!FromNSBool(response[@"ok"], false)) {
        completion(StoreResult<void>::Failure(DecodeError(response)));
        return;
      }
      completion(StoreResult<void>::Success());
    });
    return {};
  }

  ProviderCancelHandle QueryEntitlements(ProviderCallback<std::vector<Entitlement>> completion) override {
    if (HUXInAppPurchaseInvoke == nullptr) {
      completion(StoreResult<std::vector<Entitlement>>::Failure(BridgeUnavailableError()));
      return {};
    }
    NSDictionary* request = @{@"method": @"queryEntitlements"};
    HUXInAppPurchaseInvoke((__bridge const void*)request, ^(NSDictionary* response) {
      if (!FromNSBool(response[@"ok"], false)) {
        completion(StoreResult<std::vector<Entitlement>>::Failure(DecodeError(response)));
        return;
      }
      std::vector<Entitlement> items;
      if ([response[@"entitlements"] isKindOfClass:[NSArray class]]) {
        for (id item in static_cast<NSArray*>(response[@"entitlements"])) {
          if ([item isKindOfClass:[NSDictionary class]]) {
            items.push_back(DecodeEntitlement(static_cast<NSDictionary*>(item)));
          }
        }
      }
      completion(StoreResult<std::vector<Entitlement>>::Success(std::move(items)));
    });
    return {};
  }

  ProviderCancelHandle RestorePurchases(ProviderCallback<std::vector<Entitlement>> completion) override {
    if (HUXInAppPurchaseInvoke == nullptr) {
      completion(StoreResult<std::vector<Entitlement>>::Failure(BridgeUnavailableError()));
      return {};
    }
    NSDictionary* request = @{@"method": @"restorePurchases"};
    HUXInAppPurchaseInvoke((__bridge const void*)request, ^(NSDictionary* response) {
      if (!FromNSBool(response[@"ok"], false)) {
        completion(StoreResult<std::vector<Entitlement>>::Failure(DecodeError(response)));
        return;
      }
      std::vector<Entitlement> items;
      if ([response[@"entitlements"] isKindOfClass:[NSArray class]]) {
        for (id item in static_cast<NSArray*>(response[@"entitlements"])) {
          if ([item isKindOfClass:[NSDictionary class]]) {
            items.push_back(DecodeEntitlement(static_cast<NSDictionary*>(item)));
          }
        }
      }
      completion(StoreResult<std::vector<Entitlement>>::Success(std::move(items)));
    });
    return {};
  }

  ProviderCancelHandle ShowManageSubscriptions(
      std::optional<WindowHandle> owner, ProviderCallback<void> completion) override {
    if (HUXInAppPurchaseInvoke == nullptr) {
      completion(StoreResult<void>::Failure(BridgeUnavailableError()));
      return {};
    }
    NSMutableDictionary* request = [NSMutableDictionary dictionaryWithObject:@"showManageSubscriptions" forKey:@"method"];
    if (owner.has_value()) {
      if (UIWindow* native_window = huxerui::ios::GetPlatformWindow(*owner)) {
        request[@"window"] = native_window;
      }
    }
    HUXInAppPurchaseInvoke((__bridge const void*)request, ^(NSDictionary* response) {
      if (!FromNSBool(response[@"ok"], false)) {
        completion(StoreResult<void>::Failure(DecodeError(response)));
        return;
      }
      completion(StoreResult<void>::Success());
    });
    return {};
  }

  ProviderCancelHandle PresentOfferCodeRedemption(
      std::optional<WindowHandle> owner, ProviderCallback<void> completion) override {
    if (HUXInAppPurchaseInvoke == nullptr) {
      completion(StoreResult<void>::Failure(BridgeUnavailableError()));
      return {};
    }
    NSMutableDictionary* request =
        [NSMutableDictionary dictionaryWithObject:@"presentOfferCodeRedemption" forKey:@"method"];
    if (owner.has_value()) {
      if (UIWindow* native_window = huxerui::ios::GetPlatformWindow(*owner)) {
        request[@"window"] = native_window;
      }
    }
    HUXInAppPurchaseInvoke((__bridge const void*)request, ^(NSDictionary* response) {
      if (!FromNSBool(response[@"ok"], false)) {
        completion(StoreResult<void>::Failure(DecodeError(response)));
        return;
      }
      completion(StoreResult<void>::Success());
    });
    return {};
  }

private:
  static StoreError BridgeUnavailableError() {
    return MakeError(
        StoreErrorCode::NotConfigured,
        "HuxerUI InAppPurchase iOS StoreKit 2 Swift bridge is not linked into this target",
        std::string(kProviderAppleStoreKit2));
  }
};

} // namespace

void RegisterPlatformHooks(ApplicationContext&, const InstallOptions&) {}

std::vector<ProviderRegistration> BuiltinProviderRegistrations(const InstallOptions&) {
  return {
      ProviderRegistration{
          .provider_id = std::string(kProviderAppleStoreKit2),
          .priority = 100,
          .factory = [](Runtime&) -> std::shared_ptr<StoreProvider> {
            return std::make_shared<IOSStoreKit2Provider>();
          },
      },
  };
}

} // namespace huxerui::inapppurchase::detail
