package org.huxerui.lib.inapppurchase;

import android.app.Activity;
import android.content.Context;

import java.util.List;
import java.util.Map;

/**
 * Pluggable Android store provider SPI for HuxerUI::InAppPurchase.
 *
 * <p>Implement this interface to adapt Google Play Billing or any domestic Android distribution channel
 * (such as Huawei HMS IAP, Xiaomi, OPPO, vivo, or Honor) without writing JNI or C++ code. Implementations
 * may be registered explicitly via {@link InAppPurchaseProviderRegistry#register(InAppPurchaseProvider)} or
 * discovered automatically through {@code META-INF/services/org.huxerui.lib.inapppurchase.InAppPurchaseProvider}.
 */
public interface InAppPurchaseProvider {
    /**
     * Returns the unique UTF-8 provider identifier (for example, {@code "google.play"} or {@code "huawei.hms"}).
     *
     * @return Non-empty provider identifier.
     */
    String getProviderId();

    /**
     * Returns selection priority used when no explicit preferred provider identifier is requested.
     *
     * @return Priority value; larger numbers win.
     */
    int getPriority();

    /**
     * Initializes the provider with the application context and host callback endpoint.
     *
     * @param applicationContext Long-lived Android application context.
     * @param host               Host bridge for activity lookup and transaction event emission.
     */
    void initialize(Context applicationContext, InAppPurchaseHost host);

    /**
     * Queries runtime availability and supported store capabilities without presenting UI.
     *
     * @param callback Receives a capability map or failure.
     */
    void queryCapabilities(ProviderCallback<Map<String, Object>> callback);

    /**
     * Queries storefront country and currency metadata when supported by the channel.
     *
     * @param callback Receives a storefront map or failure (for example, {@code "unsupported"}).
     */
    void queryStorefront(ProviderCallback<Map<String, Object>> callback);

    /**
     * Queries localized product details and subscription offers for the requested SKU descriptors.
     *
     * @param descriptors List of maps containing {@code "id"} and {@code "kind"}.
     * @param callback    Receives a map with {@code "products"} and {@code "invalidProductIds"}.
     */
    void queryProducts(List<Map<String, Object>> descriptors, ProviderCallback<Map<String, Object>> callback);

    /**
     * Launches the channel's native purchase flow anchored to {@code activity}.
     *
     * <p>Implementations must not automatically consume or acknowledge successful purchases.
     *
     * @param activity Current foreground activity, or {@code null} if unavailable.
     * @param request  Purchase request map ({@code productId}, {@code productKind}, optional {@code offerToken}, etc.).
     * @param callback Receives a map containing {@code "status"} and {@code "transaction"}, or failure.
     */
    void purchase(Activity activity, Map<String, Object> request, ProviderCallback<Map<String, Object>> callback);

    /**
     * Starts observing store transaction updates and replays any unfinished transactions through
     * {@link InAppPurchaseHost#emitTransactionUpdate(Map)}.
     *
     * @param callback Completes once observation is active, or fails on admission error.
     */
    void startObservingTransactions(ProviderCallback<Void> callback);

    /**
     * Stops observing store transaction updates.
     */
    void stopObservingTransactions();

    /**
     * Queries all transactions still awaiting explicit consumption or acknowledgement.
     *
     * @param callback Receives a list of unfinished transaction maps.
     */
    void queryUnfinishedTransactions(ProviderCallback<List<Map<String, Object>>> callback);

    /**
     * Explicitly consumes or acknowledges a verified transaction.
     *
     * <p>Repeated calls for an already-finished transaction should succeed idempotently.
     *
     * @param transaction Serialized transaction map.
     * @param finishMode  Resolved finish mode: {@code "consume"} or {@code "acknowledge"}.
     * @param callback    Completes on success or fails with a portable error.
     */
    void finishTransaction(
            Map<String, Object> transaction, String finishMode, ProviderCallback<Void> callback);

    /**
     * Queries active non-consumable and subscription entitlements held in the store ledger.
     *
     * @param callback Receives a list of entitlement maps.
     */
    void queryEntitlements(ProviderCallback<List<Map<String, Object>>> callback);

    /**
     * Refreshes and returns restorable entitlements from the store account.
     *
     * @param callback Receives a list of restored entitlement maps.
     */
    void restorePurchases(ProviderCallback<List<Map<String, Object>>> callback);

    /**
     * Opens the store's native subscription management interface when supported.
     *
     * @param activity Current foreground activity, or {@code null}.
     * @param callback Completes when launched, or fails with {@code "unsupported"}.
     */
    void showManageSubscriptions(Activity activity, ProviderCallback<Void> callback);

    /**
     * Releases connections, listeners, and background resources during module disposal.
     */
    void dispose();
}
