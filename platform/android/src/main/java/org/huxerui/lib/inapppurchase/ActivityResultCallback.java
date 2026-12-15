package org.huxerui.lib.inapppurchase;

import android.content.Intent;

/**
 * Callback receiving the outcome of a resolution or checkout {@link android.app.Activity} launched through
 * {@link InAppPurchaseHost}.
 */
public interface ActivityResultCallback {
    /**
     * Invoked once when the launched store resolution or checkout activity finishes.
     *
     * @param resultCode Standard Android {@link android.app.Activity} result code.
     * @param data       Optional result intent returned by the store activity, or {@code null}.
     */
    void onActivityResult(int resultCode, Intent data);
}
