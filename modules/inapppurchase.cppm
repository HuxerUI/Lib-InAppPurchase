module;

#include <typeinfo>
#include <huxerui/inapppurchase.h>
#include <huxerui/inapppurchase_provider.h>

export module huxerui.inapppurchase;

export import huxerui;

export namespace huxerui::inapppurchase {
    using huxerui::inapppurchase::kProviderAppleStoreKit2;
    using huxerui::inapppurchase::kProviderGooglePlay;
    using huxerui::inapppurchase::kProviderUnsupported;
    using huxerui::inapppurchase::ProviderFactory;
    using huxerui::inapppurchase::ProviderRegistration;
    using huxerui::inapppurchase::StoreErrorCode;
    using huxerui::inapppurchase::StoreError;
    using huxerui::inapppurchase::StoreResult;
    using huxerui::inapppurchase::StoreAvailability;
    using huxerui::inapppurchase::StoreCapabilities;
    using huxerui::inapppurchase::StorefrontInfo;
    using huxerui::inapppurchase::ProductKind;
    using huxerui::inapppurchase::ProductDescriptor;
    using huxerui::inapppurchase::ProductQuery;
    using huxerui::inapppurchase::Price;
    using huxerui::inapppurchase::PeriodUnit;
    using huxerui::inapppurchase::SubscriptionPeriod;
    using huxerui::inapppurchase::PricingRecurrence;
    using huxerui::inapppurchase::PricingPhase;
    using huxerui::inapppurchase::OfferKind;
    using huxerui::inapppurchase::SubscriptionOffer;
    using huxerui::inapppurchase::SubscriptionInfo;
    using huxerui::inapppurchase::Product;
    using huxerui::inapppurchase::ProductQueryResult;
    using huxerui::inapppurchase::StoreEnvironment;
    using huxerui::inapppurchase::TransactionStatus;
    using huxerui::inapppurchase::OwnershipKind;
    using huxerui::inapppurchase::VerificationFormat;
    using huxerui::inapppurchase::LocalVerificationStatus;
    using huxerui::inapppurchase::VerificationPayload;
    using huxerui::inapppurchase::Transaction;
    using huxerui::inapppurchase::SubscriptionReplacementMode;
    using huxerui::inapppurchase::SubscriptionChange;
    using huxerui::inapppurchase::PromotionalOfferSignature;
    using huxerui::inapppurchase::PurchaseRequest;
    using huxerui::inapppurchase::PurchaseStatus;
    using huxerui::inapppurchase::PurchaseOutcome;
    using huxerui::inapppurchase::FinishMode;
    using huxerui::inapppurchase::Entitlement;
    using huxerui::inapppurchase::TransactionUpdate;
    using huxerui::inapppurchase::TransactionCallback;
    using huxerui::inapppurchase::InstallOptions;
    using huxerui::inapppurchase::TransactionSubscription;
    using huxerui::inapppurchase::Store;
    using huxerui::inapppurchase::Install;
    using huxerui::inapppurchase::InstallWithOptions;
    using huxerui::inapppurchase::MakeInstallHook;
    using huxerui::inapppurchase::UseStore;
    using huxerui::inapppurchase::ProviderCancelHandle;
    using huxerui::inapppurchase::ProviderCallback;
    using huxerui::inapppurchase::ProviderTransactionSink;
    using huxerui::inapppurchase::StoreProvider;
    using huxerui::inapppurchase::MockStoreProvider;
}
