package org.huxerui.lib.inapppurchase;

/**
 * Asynchronous completion callback passed to {@link InAppPurchaseProvider} operations.
 *
 * @param <T> Result value type delivered on success.
 */
public interface ProviderCallback<T> {
    /**
     * Completes the operation with a result payload.
     *
     * @param value Result value, or {@code null} for void operations.
     */
    void onSuccess(T value);

    /**
     * Fails the operation with a portable error code and optional raw provider diagnostic code.
     *
     * @param code         Portable error code string (for example, {@code "user-canceled"} or {@code "network-error"}).
     * @param message      Human-readable English diagnostic message.
     * @param providerCode Optional store-native numeric error code, or {@code null}.
     * @param retryable    True when the caller may safely retry after backoff.
     */
    void onFailure(String code, String message, Long providerCode, boolean retryable);
}
