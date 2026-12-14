package org.huxerui.lib.inapppurchase;

import android.app.Activity;

import java.util.Map;

/**
 * Host bridge supplied to an {@link InAppPurchaseProvider} during initialization.
 */
public interface InAppPurchaseHost {
    /**
     * Returns the currently resumed foreground {@link Activity}, or {@code null} when no activity is active.
     *
     * @return Foreground activity suitable for presenting native billing UI, or {@code null}.
     */
    Activity getCurrentActivity();

    /**
     * Publishes one updated, pending, restored, or revoked transaction map to the C++ Store observer stream.
     *
     * @param transaction Serialized transaction map matching the Lib-InAppPurchase wire contract.
     */
    void emitTransactionUpdate(Map<String, Object> transaction);

    /**
     * Publishes an asynchronous provider error to active transaction observers.
     *
     * @param code         Portable error code string.
     * @param message      Human-readable English diagnostic message.
     * @param providerCode Optional native provider error code, or {@code null}.
     * @param retryable    Whether the failure is transient.
     */
    void emitObserverError(String code, String message, Long providerCode, boolean retryable);
}
