package org.huxerui.lib.inapppurchase.googleplay;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;

import com.android.billingclient.api.AcknowledgePurchaseParams;
import com.android.billingclient.api.BillingClient;
import com.android.billingclient.api.BillingClientStateListener;
import com.android.billingclient.api.BillingFlowParams;
import com.android.billingclient.api.BillingResult;
import com.android.billingclient.api.ConsumeParams;
import com.android.billingclient.api.GetBillingConfigParams;
import com.android.billingclient.api.PendingPurchasesParams;
import com.android.billingclient.api.ProductDetails;
import com.android.billingclient.api.Purchase;
import com.android.billingclient.api.PurchasesUpdatedListener;
import com.android.billingclient.api.QueryProductDetailsParams;
import com.android.billingclient.api.QueryPurchasesParams;

import org.huxerui.lib.inapppurchase.InAppPurchaseHost;
import org.huxerui.lib.inapppurchase.InAppPurchaseProvider;
import org.huxerui.lib.inapppurchase.ProviderCallback;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Optional Google Play Billing Library (v7+) provider implementing {@link InAppPurchaseProvider}.
 *
 * <p>Distributed in the separate {@code provider-googleplay} module so domestic Android channel flavors
 * can omit Google Play Billing completely. Discovered automatically via {@code META-INF/services} when
 * included in an application's Gradle dependencies.
 */
public final class GooglePlayInAppPurchaseProvider implements InAppPurchaseProvider, PurchasesUpdatedListener {
    public static final String PROVIDER_ID = "google.play";

    private final Handler mainHandler = new Handler(Looper.getMainLooper());
    private final Object connectionLock = new Object();
    private final List<Runnable> pendingConnectTasks = new ArrayList<>();
    private final Map<String, ProductDetails> productCache = new ConcurrentHashMap<>();
    private final Map<String, String> productKindHints = new ConcurrentHashMap<>();

    private Context appContext;
    private InAppPurchaseHost host;
    private BillingClient billingClient;
    private boolean connecting = false;
    private volatile boolean observing = false;
    private volatile boolean disposed = false;

    private final Object purchaseLock = new Object();
    private String activePurchaseProductId;
    private String activePurchaseKind;
    private ProviderCallback<Map<String, Object>> activePurchaseCallback;

    @Override
    public String getProviderId() {
        return PROVIDER_ID;
    }

    @Override
    public int getPriority() {
        return 100;
    }

    @Override
    public void initialize(Context applicationContext, InAppPurchaseHost host) {
        this.appContext = applicationContext.getApplicationContext();
        this.host = host;
        this.disposed = false;
        this.billingClient = BillingClient.newBuilder(this.appContext)
                .setListener(this)
                .enablePendingPurchases(PendingPurchasesParams.newBuilder()
                        .enableOneTimeProducts()
                        .enablePrepaidPlans()
                        .build())
                .build();
    }

    private void ensureConnected(Runnable onReady, ProviderCallback<?> onFailure) {
        if (disposed || billingClient == null) {
            if (onFailure != null) {
                onFailure.onFailure("closed", "Google Play Billing provider is not initialized", null, false);
            }
            return;
        }
        synchronized (connectionLock) {
            if (billingClient.isReady()) {
                onReady.run();
                return;
            }
            pendingConnectTasks.add(() -> {
                if (billingClient != null && billingClient.isReady()) {
                    onReady.run();
                } else if (onFailure != null) {
                    onFailure.onFailure(
                            "billing-unavailable",
                            "Google Play Billing service connection failed",
                            (long) BillingClient.BillingResponseCode.SERVICE_UNAVAILABLE,
                            true);
                }
            });
            if (connecting) {
                return;
            }
            connecting = true;
        }

        billingClient.startConnection(new BillingClientStateListener() {
            @Override
            public void onBillingSetupFinished(BillingResult billingResult) {
                List<Runnable> tasks;
                synchronized (connectionLock) {
                    connecting = false;
                    tasks = new ArrayList<>(pendingConnectTasks);
                    pendingConnectTasks.clear();
                }
                for (Runnable task : tasks) {
                    task.run();
                }
            }

            @Override
            public void onBillingServiceDisconnected() {
                synchronized (connectionLock) {
                    connecting = false;
                }
            }
        });
    }

    @Override
    public void queryCapabilities(ProviderCallback<Map<String, Object>> callback) {
        if (disposed || billingClient == null) {
            callback.onFailure("closed", "Google Play Billing provider is disposed", null, false);
            return;
        }
        ensureConnected(() -> {
            BillingResult subsSupport = billingClient.isFeatureSupported(BillingClient.FeatureType.SUBSCRIPTIONS);
            boolean subsOk = subsSupport.getResponseCode() == BillingClient.BillingResponseCode.OK;
            BillingResult configSupport = billingClient.isFeatureSupported(BillingClient.FeatureType.BILLING_CONFIG);
            boolean configOk = configSupport.getResponseCode() == BillingClient.BillingResponseCode.OK;

            Map<String, Object> caps = new LinkedHashMap<>();
            caps.put("availability", "available");
            caps.put("providerId", PROVIDER_ID);
            caps.put("providerDisplayName", "Google Play");
            caps.put("supportsConsumables", true);
            caps.put("supportsNonConsumables", true);
            caps.put("supportsAutoRenewableSubscriptions", subsOk);
            caps.put("supportsNonRenewableSubscriptions", subsOk);
            caps.put("supportsSubscriptionOffers", subsOk);
            caps.put("supportsSubscriptionChange", subsOk);
            caps.put("supportsRestorePurchases", true);
            caps.put("supportsPendingTransactions", true);
            caps.put("supportsQuantity", false);
            caps.put("supportsAccountToken", true);
            caps.put("supportsManageSubscriptionsUi", true);
            caps.put("supportsOfferCodeRedemptionUi", false);
            caps.put("supportsStorefrontQuery", configOk);
            callback.onSuccess(caps);
        }, new ProviderCallback<Object>() {
            @Override
            public void onSuccess(Object value) {}

            @Override
            public void onFailure(String code, String message, Long providerCode, boolean retryable) {
                Map<String, Object> caps = new LinkedHashMap<>();
                caps.put("availability", "billing-unavailable");
                caps.put("providerId", PROVIDER_ID);
                caps.put("providerDisplayName", "Google Play");
                callback.onSuccess(caps);
            }
        });
    }

    @Override
    public void queryStorefront(ProviderCallback<Map<String, Object>> callback) {
        ensureConnected(() -> billingClient.getBillingConfigAsync(
                GetBillingConfigParams.newBuilder().build(),
                (billingResult, billingConfig) -> {
                    if (billingResult.getResponseCode() != BillingClient.BillingResponseCode.OK
                            || billingConfig == null) {
                        reportBillingError(billingResult, callback);
                        return;
                    }
                    Map<String, Object> info = new LinkedHashMap<>();
                    info.put("countryCode", billingConfig.getCountryCode());
                    info.put("currencyCode", "");
                    callback.onSuccess(info);
                }), callback);
    }

    @Override
    public void queryProducts(
            List<Map<String, Object>> descriptors, ProviderCallback<Map<String, Object>> callback) {
        ensureConnected(() -> {
            List<QueryProductDetailsParams.Product> inappProducts = new ArrayList<>();
            List<QueryProductDetailsParams.Product> subsProducts = new ArrayList<>();
            List<String> requestedOrder = new ArrayList<>();

            for (Map<String, Object> desc : descriptors) {
                String id = asString(desc.get("id"));
                String kind = asString(desc.get("kind"));
                if (id.isEmpty()) {
                    continue;
                }
                requestedOrder.add(id);
                productKindHints.put(id, kind);
                boolean isSub = "auto-renewable".equals(kind) || "non-renewable".equals(kind);
                String playType = isSub ? BillingClient.ProductType.SUBS : BillingClient.ProductType.INAPP;
                QueryProductDetailsParams.Product entry = QueryProductDetailsParams.Product.newBuilder()
                        .setProductId(id)
                        .setProductType(playType)
                        .build();
                if (isSub) {
                    subsProducts.add(entry);
                } else {
                    inappProducts.add(entry);
                }
            }

            int batches = (inappProducts.isEmpty() ? 0 : 1) + (subsProducts.isEmpty() ? 0 : 1);
            if (batches == 0) {
                Map<String, Object> empty = new LinkedHashMap<>();
                empty.put("products", Collections.emptyList());
                empty.put("invalidProductIds", Collections.emptyList());
                callback.onSuccess(empty);
                return;
            }

            AtomicInteger remaining = new AtomicInteger(batches);
            Map<String, ProductDetails> resolved = new ConcurrentHashMap<>();
            List<BillingResult> failures = Collections.synchronizedList(new ArrayList<>());

            Runnable maybeComplete = () -> {
                if (remaining.decrementAndGet() != 0) {
                    return;
                }
                if (!failures.isEmpty() && resolved.isEmpty()) {
                    reportBillingError(failures.get(0), callback);
                    return;
                }
                List<Map<String, Object>> encodedProducts = new ArrayList<>();
                List<String> invalidIds = new ArrayList<>();
                for (String id : requestedOrder) {
                    ProductDetails details = resolved.get(id);
                    if (details != null) {
                        productCache.put(id, details);
                        encodedProducts.add(encodeProductDetails(details, productKindHints.get(id)));
                    } else {
                        invalidIds.add(id);
                    }
                }
                Map<String, Object> response = new LinkedHashMap<>();
                response.put("products", encodedProducts);
                response.put("invalidProductIds", invalidIds);
                callback.onSuccess(response);
            };

            if (!inappProducts.isEmpty()) {
                QueryProductDetailsParams params = QueryProductDetailsParams.newBuilder()
                        .setProductList(inappProducts)
                        .build();
                billingClient.queryProductDetailsAsync(params, (result, list) -> {
                    if (result.getResponseCode() == BillingClient.BillingResponseCode.OK && list != null) {
                        for (ProductDetails details : list) {
                            resolved.put(details.getProductId(), details);
                        }
                    } else {
                        failures.add(result);
                    }
                    maybeComplete.run();
                });
            }
            if (!subsProducts.isEmpty()) {
                QueryProductDetailsParams params = QueryProductDetailsParams.newBuilder()
                        .setProductList(subsProducts)
                        .build();
                billingClient.queryProductDetailsAsync(params, (result, list) -> {
                    if (result.getResponseCode() == BillingClient.BillingResponseCode.OK && list != null) {
                        for (ProductDetails details : list) {
                            resolved.put(details.getProductId(), details);
                        }
                    } else {
                        failures.add(result);
                    }
                    maybeComplete.run();
                });
            }
        }, callback);
    }

    @Override
    public void purchase(
            Activity activity, Map<String, Object> request, ProviderCallback<Map<String, Object>> callback) {
        if (activity == null) {
            callback.onFailure(
                    "billing-unavailable",
                    "Google Play Billing requires an active foreground Activity to launch purchase flow",
                    null,
                    true);
            return;
        }
        String productId = asString(request.get("productId"));
        String productKind = asString(request.get("productKind"));
        String offerToken = asString(request.get("offerToken"));
        String accountToken = asString(request.get("accountToken"));
        String profileToken = asString(request.get("profileToken"));
        productKindHints.put(productId, productKind);

        ensureConnected(() -> {
            ProductDetails cached = productCache.get(productId);
            if (cached != null) {
                launchBillingFlow(activity, cached, productKind, offerToken, accountToken, profileToken, request, callback);
                return;
            }
            boolean isSub = "auto-renewable".equals(productKind) || "non-renewable".equals(productKind);
            QueryProductDetailsParams.Product queryItem = QueryProductDetailsParams.Product.newBuilder()
                    .setProductId(productId)
                    .setProductType(isSub ? BillingClient.ProductType.SUBS : BillingClient.ProductType.INAPP)
                    .build();
            billingClient.queryProductDetailsAsync(
                    QueryProductDetailsParams.newBuilder().setProductList(Collections.singletonList(queryItem)).build(),
                    (result, list) -> {
                        if (result.getResponseCode() != BillingClient.BillingResponseCode.OK) {
                            reportBillingError(result, callback);
                            return;
                        }
                        if (list == null || list.isEmpty()) {
                            callback.onFailure("product-not-found", "Google Play product not found: " + productId, null, false);
                            return;
                        }
                        ProductDetails details = list.get(0);
                        productCache.put(productId, details);
                        launchBillingFlow(activity, details, productKind, offerToken, accountToken, profileToken, request, callback);
                    });
        }, callback);
    }

    @SuppressWarnings("unchecked")
    private void launchBillingFlow(
            Activity activity,
            ProductDetails details,
            String productKind,
            String offerToken,
            String accountToken,
            String profileToken,
            Map<String, Object> request,
            ProviderCallback<Map<String, Object>> callback) {
        BillingFlowParams.ProductDetailsParams.Builder productParams =
                BillingFlowParams.ProductDetailsParams.newBuilder().setProductDetails(details);

        if (BillingClient.ProductType.SUBS.equals(details.getProductType())) {
            String resolvedToken = offerToken;
            if (resolvedToken.isEmpty()
                    && details.getSubscriptionOfferDetails() != null
                    && !details.getSubscriptionOfferDetails().isEmpty()) {
                resolvedToken = details.getSubscriptionOfferDetails().get(0).getOfferToken();
            }
            if (resolvedToken.isEmpty()) {
                callback.onFailure(
                        "invalid-argument",
                        "Google Play subscription purchase requires a valid offer_token",
                        null,
                        false);
                return;
            }
            productParams.setOfferToken(resolvedToken);
        }

        BillingFlowParams.Builder flowBuilder = BillingFlowParams.newBuilder()
                .setProductDetailsParamsList(Collections.singletonList(productParams.build()));
        if (!accountToken.isEmpty()) {
            flowBuilder.setObfuscatedAccountId(accountToken);
        }
        if (!profileToken.isEmpty()) {
            flowBuilder.setObfuscatedProfileId(profileToken);
        }
        Object changeObj = request.get("subscriptionChange");
        if (changeObj instanceof Map<?, ?>) {
            Map<String, Object> change = (Map<String, Object>) changeObj;
            String oldToken = asString(change.get("oldPurchaseToken"));
            String mode = asString(change.get("replacementMode"));
            if (!oldToken.isEmpty()) {
                flowBuilder.setSubscriptionUpdateParams(
                        BillingFlowParams.SubscriptionUpdateParams.newBuilder()
                                .setOldPurchaseToken(oldToken)
                                .setSubscriptionReplacementMode(mapReplacementMode(mode))
                                .build());
            }
        }

        synchronized (purchaseLock) {
            activePurchaseProductId = details.getProductId();
            activePurchaseKind = productKind;
            activePurchaseCallback = callback;
        }

        mainHandler.post(() -> {
            BillingResult launchResult = billingClient.launchBillingFlow(activity, flowBuilder.build());
            if (launchResult.getResponseCode() != BillingClient.BillingResponseCode.OK) {
                ProviderCallback<Map<String, Object>> pendingCb;
                synchronized (purchaseLock) {
                    pendingCb = activePurchaseCallback;
                    activePurchaseCallback = null;
                    activePurchaseProductId = null;
                    activePurchaseKind = null;
                }
                if (pendingCb != null) {
                    reportBillingError(launchResult, pendingCb);
                }
            }
        });
    }

    @Override
    public void onPurchasesUpdated(BillingResult billingResult, List<Purchase> purchases) {
        ProviderCallback<Map<String, Object>> pendingCb;
        String targetProductId;
        String targetKind;
        synchronized (purchaseLock) {
            pendingCb = activePurchaseCallback;
            targetProductId = activePurchaseProductId;
            targetKind = activePurchaseKind;
            activePurchaseCallback = null;
            activePurchaseProductId = null;
            activePurchaseKind = null;
        }

        if (billingResult.getResponseCode() != BillingClient.BillingResponseCode.OK) {
            if (pendingCb != null) {
                reportBillingError(billingResult, pendingCb);
            } else if (observing && host != null
                    && billingResult.getResponseCode() != BillingClient.BillingResponseCode.USER_CANCELED) {
                host.emitObserverError(
                        mapResponseCode(billingResult.getResponseCode()),
                        billingResult.getDebugMessage(),
                        (long) billingResult.getResponseCode(),
                        isRetryable(billingResult.getResponseCode()));
            }
            return;
        }

        if (purchases == null || purchases.isEmpty()) {
            if (pendingCb != null) {
                pendingCb.onFailure(
                        "platform-failure",
                        "Google Play Billing reported OK with an empty purchase list",
                        (long) billingResult.getResponseCode(),
                        false);
            }
            return;
        }

        boolean deliveredPending = false;
        for (Purchase purchase : purchases) {
            String sku = purchase.getProducts().isEmpty() ? "" : purchase.getProducts().get(0);
            String kind = productKindHints.getOrDefault(sku, targetKind != null ? targetKind : "consumable");
            Map<String, Object> encodedTx = encodePurchaseAsTransaction(purchase, kind);

            if (pendingCb != null && !deliveredPending
                    && (targetProductId == null || purchase.getProducts().contains(targetProductId))) {
                deliveredPending = true;
                Map<String, Object> outcome = new LinkedHashMap<>();
                outcome.put("status", purchase.getPurchaseState() == Purchase.PurchaseState.PURCHASED ? "purchased" : "pending");
                outcome.put("transaction", encodedTx);
                pendingCb.onSuccess(outcome);
            }
            if (observing && host != null) {
                host.emitTransactionUpdate(encodedTx);
            }
        }
    }

    @Override
    public void startObservingTransactions(ProviderCallback<Void> callback) {
        observing = true;
        queryUnfinishedTransactions(new ProviderCallback<List<Map<String, Object>>>() {
            @Override
            public void onSuccess(List<Map<String, Object>> transactions) {
                callback.onSuccess(null);
                if (observing && host != null && transactions != null) {
                    for (Map<String, Object> tx : transactions) {
                        host.emitTransactionUpdate(tx);
                    }
                }
            }

            @Override
            public void onFailure(String code, String message, Long providerCode, boolean retryable) {
                callback.onFailure(code, message, providerCode, retryable);
            }
        });
    }

    @Override
    public void stopObservingTransactions() {
        observing = false;
    }

    @Override
    public void queryUnfinishedTransactions(ProviderCallback<List<Map<String, Object>>> callback) {
        queryAllPurchases((purchases, errorResult) -> {
            if (errorResult != null) {
                reportBillingError(errorResult, callback);
                return;
            }
            List<Map<String, Object>> unfinished = new ArrayList<>();
            for (PurchaseEntry entry : purchases) {
                Purchase p = entry.purchase;
                boolean needsFinish = p.getPurchaseState() == Purchase.PurchaseState.PURCHASED
                        && (!p.isAcknowledged() || "consumable".equals(entry.kind));
                if (needsFinish || p.getPurchaseState() == Purchase.PurchaseState.PENDING) {
                    unfinished.add(encodePurchaseAsTransaction(p, entry.kind));
                }
            }
            callback.onSuccess(unfinished);
        }, callback);
    }

    @Override
    public void finishTransaction(
            Map<String, Object> transaction, String finishMode, ProviderCallback<Void> callback) {
        String purchaseToken = "";
        Object verObj = transaction.get("verification");
        if (verObj instanceof Map<?, ?>) {
            purchaseToken = asString(((Map<?, ?>) verObj).get("token"));
        }
        if (purchaseToken.isEmpty()) {
            callback.onFailure(
                    "invalid-argument",
                    "Google Play finishTransaction requires verification.token (purchaseToken)",
                    null,
                    false);
            return;
        }
        final String token = purchaseToken;
        ensureConnected(() -> {
            if ("consume".equals(finishMode)) {
                ConsumeParams params = ConsumeParams.newBuilder().setPurchaseToken(token).build();
                billingClient.consumeAsync(params, (result, outToken) -> {
                    int code = result.getResponseCode();
                    if (code == BillingClient.BillingResponseCode.OK
                            || code == BillingClient.BillingResponseCode.ITEM_NOT_OWNED) {
                        callback.onSuccess(null);
                    } else {
                        reportBillingError(result, callback);
                    }
                });
            } else {
                AcknowledgePurchaseParams params = AcknowledgePurchaseParams.newBuilder()
                        .setPurchaseToken(token)
                        .build();
                billingClient.acknowledgePurchase(params, result -> {
                    int code = result.getResponseCode();
                    if (code == BillingClient.BillingResponseCode.OK
                            || code == BillingClient.BillingResponseCode.ITEM_NOT_OWNED) {
                        callback.onSuccess(null);
                    } else {
                        reportBillingError(result, callback);
                    }
                });
            }
        }, callback);
    }

    @Override
    public void queryEntitlements(ProviderCallback<List<Map<String, Object>>> callback) {
        queryAllPurchases((purchases, errorResult) -> {
            if (errorResult != null) {
                reportBillingError(errorResult, callback);
                return;
            }
            List<Map<String, Object>> entitlements = new ArrayList<>();
            for (PurchaseEntry entry : purchases) {
                Purchase p = entry.purchase;
                if (p.getPurchaseState() != Purchase.PurchaseState.PURCHASED) {
                    continue;
                }
                if ("consumable".equals(entry.kind)) {
                    continue;
                }
                entitlements.add(encodePurchaseAsEntitlement(p, entry.kind));
            }
            callback.onSuccess(entitlements);
        }, callback);
    }

    @Override
    public void restorePurchases(ProviderCallback<List<Map<String, Object>>> callback) {
        queryEntitlements(callback);
    }

    @Override
    public void showManageSubscriptions(Activity activity, ProviderCallback<Void> callback) {
        if (appContext == null) {
            callback.onFailure("closed", "Google Play Billing provider is not initialized", null, false);
            return;
        }
        Uri uri = Uri.parse("https://play.google.com/store/account/subscriptions?package=" + appContext.getPackageName());
        Intent intent = new Intent(Intent.ACTION_VIEW, uri);
        if (activity != null) {
            activity.startActivity(intent);
        } else {
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            appContext.startActivity(intent);
        }
        callback.onSuccess(null);
    }

    @Override
    public void dispose() {
        disposed = true;
        observing = false;
        synchronized (purchaseLock) {
            activePurchaseCallback = null;
        }
        if (billingClient != null) {
            billingClient.endConnection();
            billingClient = null;
        }
    }

    private static final class PurchaseEntry {
        final Purchase purchase;
        final String kind;

        PurchaseEntry(Purchase purchase, String kind) {
            this.purchase = purchase;
            this.kind = kind;
        }
    }

    private interface PurchaseQueryListener {
        void onComplete(List<PurchaseEntry> purchases, BillingResult error);
    }

    private void queryAllPurchases(PurchaseQueryListener listener, ProviderCallback<?> failureTarget) {
        ensureConnected(() -> {
            AtomicInteger remaining = new AtomicInteger(2);
            List<PurchaseEntry> collected = Collections.synchronizedList(new ArrayList<>());
            List<BillingResult> errors = Collections.synchronizedList(new ArrayList<>());
            Set<String> seenTokens = Collections.synchronizedSet(new HashSet<>());

            Runnable finishBatch = () -> {
                if (remaining.decrementAndGet() != 0) {
                    return;
                }
                if (!errors.isEmpty() && collected.isEmpty()) {
                    listener.onComplete(Collections.emptyList(), errors.get(0));
                } else {
                    listener.onComplete(collected, null);
                }
            };

            billingClient.queryPurchasesAsync(
                    QueryPurchasesParams.newBuilder().setProductType(BillingClient.ProductType.INAPP).build(),
                    (result, purchases) -> {
                        if (result.getResponseCode() == BillingClient.BillingResponseCode.OK && purchases != null) {
                            for (Purchase p : purchases) {
                                if (seenTokens.add(p.getPurchaseToken())) {
                                    String sku = p.getProducts().isEmpty() ? "" : p.getProducts().get(0);
                                    String hint = productKindHints.getOrDefault(sku, "non-consumable");
                                    collected.add(new PurchaseEntry(p, hint));
                                }
                            }
                        } else {
                            errors.add(result);
                        }
                        finishBatch.run();
                    });

            billingClient.queryPurchasesAsync(
                    QueryPurchasesParams.newBuilder().setProductType(BillingClient.ProductType.SUBS).build(),
                    (result, purchases) -> {
                        if (result.getResponseCode() == BillingClient.BillingResponseCode.OK && purchases != null) {
                            for (Purchase p : purchases) {
                                if (seenTokens.add(p.getPurchaseToken())) {
                                    collected.add(new PurchaseEntry(p, "auto-renewable"));
                                }
                            }
                        } else {
                            errors.add(result);
                        }
                        finishBatch.run();
                    });
        }, failureTarget);
    }

    private Map<String, Object> encodeProductDetails(ProductDetails details, String kindHint) {
        String kind = kindHint != null && !kindHint.isEmpty()
                ? kindHint
                : (BillingClient.ProductType.SUBS.equals(details.getProductType()) ? "auto-renewable" : "consumable");
        Map<String, Object> map = new LinkedHashMap<>();
        map.put("id", details.getProductId());
        map.put("kind", kind);
        map.put("title", details.getName());
        map.put("description", details.getDescription());

        ProductDetails.OneTimePurchaseOfferDetails oneTime = details.getOneTimePurchaseOfferDetails();
        if (oneTime != null) {
            map.put("price", encodePrice(
                    oneTime.getPriceAmountMicros(),
                    oneTime.getPriceCurrencyCode(),
                    oneTime.getFormattedPrice()));
        } else if (details.getSubscriptionOfferDetails() != null && !details.getSubscriptionOfferDetails().isEmpty()) {
            List<Map<String, Object>> offers = new ArrayList<>();
            Map<String, Object> defaultPrice = null;
            for (ProductDetails.SubscriptionOfferDetails offer : details.getSubscriptionOfferDetails()) {
                List<Map<String, Object>> phases = new ArrayList<>();
                for (ProductDetails.PricingPhase phase : offer.getPricingPhases().getPricingPhaseList()) {
                    Map<String, Object> priceMap = encodePrice(
                            phase.getPriceAmountMicros(),
                            phase.getPriceCurrencyCode(),
                            phase.getFormattedPrice());
                    if (defaultPrice == null) {
                        defaultPrice = priceMap;
                    }
                    Map<String, Object> phaseMap = new LinkedHashMap<>();
                    phaseMap.put("price", priceMap);
                    ParsedPeriod parsed = parseIsoPeriod(phase.getBillingPeriod());
                    phaseMap.put("periodUnit", parsed.unit);
                    phaseMap.put("periodValue", parsed.value);
                    phaseMap.put("cycleCount", phase.getBillingCycleCount());
                    phaseMap.put("recurrence", encodeRecurrence(phase.getRecurrenceMode()));
                    phases.add(phaseMap);
                }
                Map<String, Object> offerMap = new LinkedHashMap<>();
                offerMap.put("offerToken", offer.getOfferToken());
                offerMap.put("basePlanId", offer.getBasePlanId());
                if (offer.getOfferId() != null) {
                    offerMap.put("offerId", offer.getOfferId());
                }
                offerMap.put("kind", offer.getOfferId() == null ? "base-plan" : "introductory");
                offerMap.put("pricingPhases", phases);
                offerMap.put("offerTags", new ArrayList<>(offer.getOfferTags()));
                offers.add(offerMap);
            }
            map.put("price", defaultPrice != null ? defaultPrice : encodePrice(0L, "", ""));
            Map<String, Object> sub = new LinkedHashMap<>();
            sub.put("groupId", "");
            sub.put("offers", offers);
            map.put("subscription", sub);
        } else {
            map.put("price", encodePrice(0L, "", ""));
        }
        return map;
    }

    private Map<String, Object> encodePurchaseAsTransaction(Purchase purchase, String kind) {
        String sku = purchase.getProducts().isEmpty() ? "" : purchase.getProducts().get(0);
        String orderId = purchase.getOrderId() != null ? purchase.getOrderId() : purchase.getPurchaseToken();
        boolean isPurchased = purchase.getPurchaseState() == Purchase.PurchaseState.PURCHASED;

        Map<String, Object> map = new LinkedHashMap<>();
        map.put("providerId", PROVIDER_ID);
        map.put("transactionId", orderId);
        map.put("originalTransactionId", orderId);
        map.put("productId", sku);
        map.put("productKind", kind);
        map.put("quantity", purchase.getQuantity());
        map.put("status", isPurchased ? "purchased" : "pending");
        map.put("environment", "unknown");
        map.put("ownership", "purchased");
        map.put("purchaseTimeMs", purchase.getPurchaseTime());
        if (purchase.getAccountIdentifiers() != null
                && purchase.getAccountIdentifiers().getObfuscatedAccountId() != null) {
            map.put("accountToken", purchase.getAccountIdentifiers().getObfuscatedAccountId());
        }
        boolean requiresFinish = isPurchased && (!purchase.isAcknowledged() || "consumable".equals(kind));
        map.put("requiresFinish", requiresFinish);
        map.put("verification", encodeVerification(purchase));
        return map;
    }

    private Map<String, Object> encodePurchaseAsEntitlement(Purchase purchase, String kind) {
        String sku = purchase.getProducts().isEmpty() ? "" : purchase.getProducts().get(0);
        String orderId = purchase.getOrderId() != null ? purchase.getOrderId() : purchase.getPurchaseToken();
        Map<String, Object> map = new LinkedHashMap<>();
        map.put("providerId", PROVIDER_ID);
        map.put("productId", sku);
        map.put("productKind", kind);
        map.put("transactionId", orderId);
        map.put("originalTransactionId", orderId);
        map.put("ownership", "purchased");
        map.put("environment", "unknown");
        map.put("purchaseTimeMs", purchase.getPurchaseTime());
        if ("auto-renewable".equals(kind)) {
            map.put("autoRenewEnabled", purchase.isAutoRenewing());
        }
        map.put("verification", encodeVerification(purchase));
        return map;
    }

    private Map<String, Object> encodeVerification(Purchase purchase) {
        Map<String, Object> fields = new HashMap<>();
        fields.put("packageName", purchase.getPackageName());
        if (purchase.getOrderId() != null) {
            fields.put("orderId", purchase.getOrderId());
        }
        Map<String, Object> ver = new LinkedHashMap<>();
        ver.put("format", "google-play");
        ver.put("token", purchase.getPurchaseToken());
        ver.put("signedData", purchase.getOriginalJson());
        ver.put("signature", purchase.getSignature());
        ver.put("signatureAlgorithm", "SHA1withRSA");
        ver.put("localVerification", "not-checked");
        ver.put("providerFields", fields);
        return ver;
    }

    private static Map<String, Object> encodePrice(long micros, String currency, String formatted) {
        Map<String, Object> price = new LinkedHashMap<>();
        price.put("amountMicros", micros);
        price.put("currencyCode", currency != null ? currency : "");
        price.put("formatted", formatted != null ? formatted : "");
        return price;
    }

    static final class ParsedPeriod {
        final String unit;
        final int value;

        ParsedPeriod(String unit, int value) {
            this.unit = unit;
            this.value = value;
        }
    }

    static ParsedPeriod parseIsoPeriod(String iso) {
        if (iso == null || iso.length() < 3 || iso.charAt(0) != 'P') {
            return new ParsedPeriod("month", 1);
        }
        char suffix = iso.charAt(iso.length() - 1);
        int amount = 1;
        try {
            amount = Integer.parseInt(iso.substring(1, iso.length() - 1));
        } catch (NumberFormatException ignored) {
        }
        switch (suffix) {
            case 'D': return new ParsedPeriod("day", Math.max(1, amount));
            case 'W': return new ParsedPeriod("week", Math.max(1, amount));
            case 'Y': return new ParsedPeriod("year", Math.max(1, amount));
            default: return new ParsedPeriod("month", Math.max(1, amount));
        }
    }

    private static String encodeRecurrence(int mode) {
        if (mode == ProductDetails.RecurrenceMode.NON_RECURRING) return "non-recurring";
        if (mode == ProductDetails.RecurrenceMode.FINITE_RECURRING) return "finite";
        return "infinite";
    }

    private static int mapReplacementMode(String mode) {
        if ("charge-prorated-price".equals(mode)) {
            return BillingFlowParams.SubscriptionUpdateParams.ReplacementMode.CHARGE_PRORATED_PRICE;
        }
        if ("without-proration".equals(mode)) {
            return BillingFlowParams.SubscriptionUpdateParams.ReplacementMode.WITHOUT_PRORATION;
        }
        if ("deferred".equals(mode)) {
            return BillingFlowParams.SubscriptionUpdateParams.ReplacementMode.DEFERRED;
        }
        if ("charge-full-price".equals(mode)) {
            return BillingFlowParams.SubscriptionUpdateParams.ReplacementMode.CHARGE_FULL_PRICE;
        }
        return BillingFlowParams.SubscriptionUpdateParams.ReplacementMode.WITH_TIME_PRORATION;
    }

    private static void reportBillingError(BillingResult result, ProviderCallback<?> callback) {
        int code = result.getResponseCode();
        String msg = result.getDebugMessage();
        if (msg == null || msg.isEmpty()) {
            msg = "Google Play Billing failed with response code " + code;
        }
        callback.onFailure(mapResponseCode(code), msg, (long) code, isRetryable(code));
    }

    static String mapResponseCode(int code) {
        switch (code) {
            case BillingClient.BillingResponseCode.USER_CANCELED:
                return "user-canceled";
            case BillingClient.BillingResponseCode.SERVICE_UNAVAILABLE:
            case BillingClient.BillingResponseCode.SERVICE_DISCONNECTED:
            case BillingClient.BillingResponseCode.BILLING_UNAVAILABLE:
                return "billing-unavailable";
            case BillingClient.BillingResponseCode.ITEM_UNAVAILABLE:
                return "product-not-found";
            case BillingClient.BillingResponseCode.DEVELOPER_ERROR:
                return "invalid-argument";
            case BillingClient.BillingResponseCode.ITEM_ALREADY_OWNED:
                return "already-owned";
            case BillingClient.BillingResponseCode.ITEM_NOT_OWNED:
                return "not-owned";
            case BillingClient.BillingResponseCode.NETWORK_ERROR:
                return "network-error";
            case BillingClient.BillingResponseCode.FEATURE_NOT_SUPPORTED:
                return "unsupported";
            default:
                return "platform-failure";
        }
    }

    static boolean isRetryable(int code) {
        return code == BillingClient.BillingResponseCode.SERVICE_UNAVAILABLE
                || code == BillingClient.BillingResponseCode.SERVICE_DISCONNECTED
                || code == BillingClient.BillingResponseCode.NETWORK_ERROR;
    }

    private static String asString(Object value) {
        return value instanceof String ? (String) value : "";
    }
}
