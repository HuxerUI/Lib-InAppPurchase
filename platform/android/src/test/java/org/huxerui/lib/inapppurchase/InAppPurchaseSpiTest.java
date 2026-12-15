package org.huxerui.lib.inapppurchase;

import android.app.Activity;
import android.content.Context;

import org.huxerui.PlatformPayload;
import org.junit.After;
import org.junit.Before;
import org.junit.Test;

import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

public final class InAppPurchaseSpiTest {

    private static final class StubProvider implements InAppPurchaseProvider {
        private final String id;
        private final int priority;

        StubProvider(String id, int priority) {
            this.id = id;
            this.priority = priority;
        }

        @Override
        public String getProviderId() {
            return id;
        }

        @Override
        public int getPriority() {
            return priority;
        }

        @Override
        public void initialize(Context applicationContext, InAppPurchaseHost host) {}

        @Override
        public void queryCapabilities(ProviderCallback<Map<String, Object>> callback) {
            Map<String, Object> caps = new LinkedHashMap<>();
            caps.put("availability", "available");
            caps.put("providerId", id);
            callback.onSuccess(caps);
        }

        @Override
        public void queryStorefront(ProviderCallback<Map<String, Object>> callback) {
            callback.onFailure("unsupported", "unsupported", null, false);
        }

        @Override
        public void queryProducts(
                List<Map<String, Object>> descriptors, ProviderCallback<Map<String, Object>> callback) {
            callback.onSuccess(Collections.emptyMap());
        }

        @Override
        public void purchase(
                Activity activity, Map<String, Object> request, ProviderCallback<Map<String, Object>> callback) {
            callback.onFailure("user-canceled", "canceled", null, false);
        }

        @Override
        public void startObservingTransactions(ProviderCallback<Void> callback) {
            callback.onSuccess(null);
        }

        @Override
        public void stopObservingTransactions() {}

        @Override
        public void queryUnfinishedTransactions(ProviderCallback<List<Map<String, Object>>> callback) {
            callback.onSuccess(Collections.emptyList());
        }

        @Override
        public void finishTransaction(
                Map<String, Object> transaction, String finishMode, ProviderCallback<Void> callback) {
            callback.onSuccess(null);
        }

        @Override
        public void queryEntitlements(ProviderCallback<List<Map<String, Object>>> callback) {
            callback.onSuccess(Collections.emptyList());
        }

        @Override
        public void restorePurchases(ProviderCallback<List<Map<String, Object>>> callback) {
            callback.onSuccess(Collections.emptyList());
        }

        @Override
        public void showManageSubscriptions(Activity activity, ProviderCallback<Void> callback) {
            callback.onFailure("unsupported", "unsupported", null, false);
        }

        @Override
        public void dispose() {}
    }

    @Before
    public void setUp() {
        InAppPurchaseProviderRegistry.clear();
        InAppPurchaseProviderRegistry.setServiceLoaderEnabled(false);
    }

    @After
    public void tearDown() {
        InAppPurchaseProviderRegistry.clear();
        InAppPurchaseProviderRegistry.setServiceLoaderEnabled(true);
    }

    @Test
    public void registrySelectsByPriorityAndPreferredId() {
        assertNull(InAppPurchaseProviderRegistry.select(null));

        InAppPurchaseProviderRegistry.register(new StubProvider("xiaomi.mipay", 10));
        InAppPurchaseProviderRegistry.register(new StubProvider("huawei.hms", 80));

        InAppPurchaseProvider autoSelected = InAppPurchaseProviderRegistry.select(null);
        assertNotNull(autoSelected);
        assertEquals("huawei.hms", autoSelected.getProviderId());

        InAppPurchaseProvider preferred = InAppPurchaseProviderRegistry.select("xiaomi.mipay");
        assertNotNull(preferred);
        assertEquals("xiaomi.mipay", preferred.getProviderId());

        assertNull(InAppPurchaseProviderRegistry.select("nonexistent.channel"));
    }

    @Test
    public void payloadConverterRoundTripsNestedStructures() {
        Map<String, Object> input = new LinkedHashMap<>();
        input.put("providerId", "huawei.hms");
        input.put("amountMicros", 18000000L);
        input.put("requiresFinish", true);
        List<Object> tags = new ArrayList<>();
        tags.add("promo");
        tags.add("cn");
        input.put("tags", tags);

        PlatformPayload encoded = PayloadConverter.toPayload(input);
        Map<String, Object> decoded = PayloadConverter.asObjectMap(encoded);

        assertEquals("huawei.hms", decoded.get("providerId"));
        assertEquals(18000000L, decoded.get("amountMicros"));
        assertEquals(Boolean.TRUE, decoded.get("requiresFinish"));
        assertTrue(decoded.get("tags") instanceof List<?>);
        assertEquals(2, ((List<?>) decoded.get("tags")).size());
    }

    @Test
    public void activityProxyCompletesPendingCallbackExactlyOnce() {
        final int[] count = {0};
        final int[] capturedCode = {0};
        int requestId = InAppPurchaseActivityProxy.registerPendingForTest(
                new InAppPurchaseActivityProxy.PendingLaunch(null, null, (resultCode, data) -> {
                    count[0]++;
                    capturedCode[0] = resultCode;
                }));
        assertTrue(InAppPurchaseActivityProxy.completePending(requestId, Activity.RESULT_OK, null));
        assertEquals(1, count[0]);
        assertEquals(Activity.RESULT_OK, capturedCode[0]);
        assertTrue(!InAppPurchaseActivityProxy.completePending(requestId, Activity.RESULT_CANCELED, null));
        assertEquals(1, count[0]);
    }
}
