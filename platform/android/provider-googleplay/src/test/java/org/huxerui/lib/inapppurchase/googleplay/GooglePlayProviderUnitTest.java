package org.huxerui.lib.inapppurchase.googleplay;

import com.android.billingclient.api.BillingClient;

import org.huxerui.lib.inapppurchase.InAppPurchaseProvider;
import org.huxerui.lib.inapppurchase.InAppPurchaseProviderRegistry;
import org.junit.After;
import org.junit.Before;
import org.junit.Test;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

public final class GooglePlayProviderUnitTest {

    @Before
    public void setUp() {
        InAppPurchaseProviderRegistry.clear();
        InAppPurchaseProviderRegistry.setServiceLoaderEnabled(true);
    }

    @After
    public void tearDown() {
        InAppPurchaseProviderRegistry.clear();
    }

    @Test
    public void serviceLoaderDiscoversGooglePlayProvider() {
        InAppPurchaseProvider provider = InAppPurchaseProviderRegistry.select(GooglePlayInAppPurchaseProvider.PROVIDER_ID);
        assertNotNull(provider);
        assertEquals("google.play", provider.getProviderId());
        assertEquals(100, provider.getPriority());
    }

    @Test
    public void billingResponseCodeMappingMatchesContract() {
        assertEquals("user-canceled",
                GooglePlayInAppPurchaseProvider.mapResponseCode(BillingClient.BillingResponseCode.USER_CANCELED));
        assertEquals("already-owned",
                GooglePlayInAppPurchaseProvider.mapResponseCode(BillingClient.BillingResponseCode.ITEM_ALREADY_OWNED));
        assertEquals("not-owned",
                GooglePlayInAppPurchaseProvider.mapResponseCode(BillingClient.BillingResponseCode.ITEM_NOT_OWNED));
        assertEquals("network-error",
                GooglePlayInAppPurchaseProvider.mapResponseCode(BillingClient.BillingResponseCode.NETWORK_ERROR));
        assertEquals("product-not-found",
                GooglePlayInAppPurchaseProvider.mapResponseCode(BillingClient.BillingResponseCode.ITEM_UNAVAILABLE));

        assertTrue(GooglePlayInAppPurchaseProvider.isRetryable(BillingClient.BillingResponseCode.NETWORK_ERROR));
        assertTrue(GooglePlayInAppPurchaseProvider.isRetryable(BillingClient.BillingResponseCode.SERVICE_DISCONNECTED));
        assertFalse(GooglePlayInAppPurchaseProvider.isRetryable(BillingClient.BillingResponseCode.USER_CANCELED));
    }

    @Test
    public void isoPeriodParserHandlesCommonBillingPeriods() {
        assertEquals("day", GooglePlayInAppPurchaseProvider.parseIsoPeriod("P7D").unit);
        assertEquals(7, GooglePlayInAppPurchaseProvider.parseIsoPeriod("P7D").value);
        assertEquals("week", GooglePlayInAppPurchaseProvider.parseIsoPeriod("P2W").unit);
        assertEquals(2, GooglePlayInAppPurchaseProvider.parseIsoPeriod("P2W").value);
        assertEquals("month", GooglePlayInAppPurchaseProvider.parseIsoPeriod("P1M").unit);
        assertEquals(1, GooglePlayInAppPurchaseProvider.parseIsoPeriod("P1M").value);
        assertEquals("year", GooglePlayInAppPurchaseProvider.parseIsoPeriod("P1Y").unit);
        assertEquals(1, GooglePlayInAppPurchaseProvider.parseIsoPeriod("P1Y").value);
    }
}
