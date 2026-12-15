package org.huxerui.lib.inapppurchase;

import android.app.Activity;
import android.content.Intent;
import android.content.IntentSender;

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
     * Returns an immutable view of optional configuration entries supplied via C++ {@code InstallOptions::provider_config}.
     *
     * @return Non-null map of configuration key-value pairs (empty when unset).
     */
    Map<String, String> getProviderConfig();

    /**
     * Launches a store resolution {@link IntentSender} (such as Huawei HMS or Honor checkout/login resolution)
     * through the library's transparent proxy activity and delivers the result to {@code callback}.
     *
     * @param intentSender Non-null resolution IntentSender returned by the store SDK.
     * @param callback     Callback invoked once when the resolution activity finishes.
     */
    void launchIntentSenderForResult(IntentSender intentSender, ActivityResultCallback callback);

    /**
     * Launches a store checkout {@link Intent} through the library's transparent proxy activity and delivers
     * the result to {@code callback}.
     *
     * @param intent   Non-null checkout intent.
     * @param callback Callback invoked once when the target activity finishes.
     */
    void launchActivityForResult(Intent intent, ActivityResultCallback callback);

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
