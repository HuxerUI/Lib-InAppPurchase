package org.huxerui.lib.inapppurchase;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.IntentSender;

import org.huxerui.HuxerUIPlatformChannel;
import org.huxerui.HuxerUIPlatformModule;
import org.huxerui.PlatformPayload;

import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * HuxerUI Android PlatformModule bridging C++ Store calls to the active {@link InAppPurchaseProvider} SPI adapter.
 *
 * <p>This core module has zero billing SDK dependencies. When no provider adapter is registered (for example,
 * a domestic channel build that has not registered its adapter yet), capability queries report
 * {@code "no-provider"} and store operations fail cleanly with {@code "inapppurchase/no-provider"}.
 */
public final class InAppPurchaseModule implements HuxerUIPlatformModule {
    public static final class Factory implements HuxerUIPlatformModule.Factory {
        @Override
        public HuxerUIPlatformModule create(
                Context context, PlatformPayload options, HuxerUIPlatformChannel.Events events) {
            String preferredId = null;
            Map<String, String> config = new LinkedHashMap<>();
            if (options != null && options.kind() == PlatformPayload.Kind.OBJECT) {
                PlatformPayload field = options.field("preferredProviderId");
                if (field != null && field.kind() == PlatformPayload.Kind.STRING) {
                    preferredId = field.requireString();
                }
                PlatformPayload cfgField = options.field("providerConfig");
                if (cfgField != null && cfgField.kind() == PlatformPayload.Kind.OBJECT) {
                    for (Map.Entry<String, PlatformPayload> entry : cfgField.fields().entrySet()) {
                        if (entry.getValue() != null && entry.getValue().kind() == PlatformPayload.Kind.STRING) {
                            config.put(entry.getKey(), entry.getValue().requireString());
                        }
                    }
                }
            }
            return new InAppPurchaseModule(context, preferredId, config, events);
        }
    }

    private final Context appContext;
    private final String preferredProviderId;
    private final Map<String, String> providerConfig;
    private final HuxerUIPlatformChannel.Events events;
    private final ActivityTracker activityTracker;
    private InAppPurchaseProvider activeProvider;
    private boolean initialized = false;
    private volatile boolean disposed = false;

    private final InAppPurchaseHost host = new InAppPurchaseHost() {
        @Override
        public Activity getCurrentActivity() {
            return activityTracker.getCurrentActivity();
        }

        @Override
        public Map<String, String> getProviderConfig() {
            return providerConfig;
        }

        @Override
        public void launchIntentSenderForResult(IntentSender intentSender, ActivityResultCallback callback) {
            InAppPurchaseActivityProxy.launchIntentSender(
                    appContext, activityTracker.getCurrentActivity(), intentSender, callback);
        }

        @Override
        public void launchActivityForResult(Intent intent, ActivityResultCallback callback) {
            InAppPurchaseActivityProxy.launchIntent(
                    appContext, activityTracker.getCurrentActivity(), intent, callback);
        }

        @Override
        public void emitTransactionUpdate(Map<String, Object> transaction) {
            if (disposed || events == null || transaction == null) {
                return;
            }
            Map<String, Object> envelope = new LinkedHashMap<>();
            envelope.put("ok", true);
            envelope.put("transaction", transaction);
            events.emit("transactionUpdate", PayloadConverter.toPayload(envelope));
        }

        @Override
        public void emitObserverError(String code, String message, Long providerCode, boolean retryable) {
            if (disposed || events == null) {
                return;
            }
            Map<String, Object> envelope = new LinkedHashMap<>();
            envelope.put("ok", false);
            envelope.put("errorCode", code != null ? code : "platform-failure");
            envelope.put("errorMessage", message != null ? message : "Android store observer error");
            envelope.put("providerId", currentProviderId());
            if (providerCode != null) {
                envelope.put("providerCode", providerCode);
            }
            envelope.put("retryable", retryable);
            events.emit("transactionUpdate", PayloadConverter.toPayload(envelope));
        }
    };

    private InAppPurchaseModule(
            Context context,
            String preferredProviderId,
            Map<String, String> providerConfig,
            HuxerUIPlatformChannel.Events events) {
        this.appContext = context.getApplicationContext();
        this.preferredProviderId = preferredProviderId;
        this.providerConfig = Collections.unmodifiableMap(new LinkedHashMap<>(providerConfig));
        this.events = events;
        this.activityTracker = ActivityTracker.ensureRegistered(context);
    }

    private synchronized InAppPurchaseProvider ensureProvider() {
        if (!initialized) {
            initialized = true;
            activeProvider = InAppPurchaseProviderRegistry.select(preferredProviderId);
            if (activeProvider != null) {
                activeProvider.initialize(appContext, host);
            }
        }
        return activeProvider;
    }

    private synchronized String currentProviderId() {
        if (activeProvider != null) {
            return activeProvider.getProviderId();
        }
        return preferredProviderId != null && !preferredProviderId.isEmpty() ? preferredProviderId : "unsupported";
    }

    @Override
    public HuxerUIPlatformChannel.Cancellation invoke(
            String method, PlatformPayload arguments, HuxerUIPlatformChannel.Result result) {
        if (disposed) {
            fail(result, "closed", "Android InAppPurchase module has been disposed", null, false);
            return null;
        }

        InAppPurchaseProvider provider = ensureProvider();
        if ("queryCapabilities".equals(method)) {
            if (provider == null) {
                Map<String, Object> caps = new LinkedHashMap<>();
                caps.put("availability", "no-provider");
                caps.put("providerId", currentProviderId());
                caps.put("providerDisplayName", "No Android Store Provider");
                result.complete(PayloadConverter.toPayload(caps));
                return null;
            }
            provider.queryCapabilities(new ForwardCallback<>(result));
            return null;
        }

        if (provider == null) {
            fail(
                    result,
                    "no-provider",
                    "No Android InAppPurchaseProvider is registered. Add provider-googleplay or register a channel provider.",
                    null,
                    false);
            return null;
        }

        Map<String, Object> args = PayloadConverter.asObjectMap(arguments);
        if ("queryStorefront".equals(method)) {
            provider.queryStorefront(new ForwardCallback<>(result));
        } else if ("queryProducts".equals(method)) {
            List<Map<String, Object>> descriptors = extractListOfMaps(args.get("products"));
            provider.queryProducts(descriptors, new ForwardCallback<>(result));
        } else if ("purchase".equals(method)) {
            provider.purchase(activityTracker.getCurrentActivity(), args, new ForwardCallback<>(result));
        } else if ("startObservingTransactions".equals(method)) {
            provider.startObservingTransactions(new ForwardCallback<>(result));
        } else if ("stopObservingTransactions".equals(method)) {
            provider.stopObservingTransactions();
            result.complete(PlatformPayload.nullValue());
        } else if ("queryUnfinishedTransactions".equals(method)) {
            provider.queryUnfinishedTransactions(new ForwardCallback<>(result));
        } else if ("finishTransaction".equals(method)) {
            Map<String, Object> tx = extractMap(args.get("transaction"));
            String mode = args.get("finishMode") instanceof String ? (String) args.get("finishMode") : "acknowledge";
            provider.finishTransaction(tx, mode, new ForwardCallback<>(result));
        } else if ("queryEntitlements".equals(method)) {
            provider.queryEntitlements(new ForwardCallback<>(result));
        } else if ("restorePurchases".equals(method)) {
            provider.restorePurchases(new ForwardCallback<>(result));
        } else if ("showManageSubscriptions".equals(method)) {
            provider.showManageSubscriptions(activityTracker.getCurrentActivity(), new ForwardCallback<>(result));
        } else if ("presentOfferCodeRedemption".equals(method)) {
            fail(result, "unsupported", "Offer code redemption sheet is unsupported on Android", null, false);
        } else {
            fail(result, "unsupported", "Unknown Android InAppPurchase method: " + method, null, false);
        }
        return null;
    }

    @Override
    public synchronized void dispose() {
        if (disposed) {
            return;
        }
        disposed = true;
        if (activeProvider != null) {
            try {
                activeProvider.stopObservingTransactions();
            } catch (RuntimeException ignored) {
            }
            try {
                activeProvider.dispose();
            } catch (RuntimeException ignored) {
            }
            activeProvider = null;
        }
    }

    private void fail(
            HuxerUIPlatformChannel.Result result,
            String code,
            String message,
            Long providerCode,
            boolean retryable) {
        Map<String, Object> details = new LinkedHashMap<>();
        details.put("providerId", currentProviderId());
        if (providerCode != null) {
            details.put("providerCode", providerCode);
        }
        details.put("retryable", retryable);
        result.fail("inapppurchase/" + code, message, PayloadConverter.toPayload(details));
    }

    private final class ForwardCallback<T> implements ProviderCallback<T> {
        private final HuxerUIPlatformChannel.Result result;

        ForwardCallback(HuxerUIPlatformChannel.Result result) {
            this.result = result;
        }

        @Override
        public void onSuccess(T value) {
            if (!disposed) {
                result.complete(PayloadConverter.toPayload(value));
            }
        }

        @Override
        public void onFailure(String code, String message, Long providerCode, boolean retryable) {
            if (!disposed) {
                fail(
                        result,
                        code != null ? code : "platform-failure",
                        message != null ? message : "Android store provider failure",
                        providerCode,
                        retryable);
            }
        }
    }

    @SuppressWarnings("unchecked")
    private static Map<String, Object> extractMap(Object value) {
        if (value instanceof Map<?, ?>) {
            return (Map<String, Object>) value;
        }
        return new LinkedHashMap<>();
    }

    @SuppressWarnings("unchecked")
    private static List<Map<String, Object>> extractListOfMaps(Object value) {
        List<Map<String, Object>> out = new ArrayList<>();
        if (value instanceof List<?>) {
            for (Object item : (List<?>) value) {
                if (item instanceof Map<?, ?>) {
                    out.add((Map<String, Object>) item);
                }
            }
        }
        return out;
    }
}
