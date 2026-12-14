package org.huxerui.lib.inapppurchase;

import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.ServiceLoader;

/**
 * Thread-safe registry and discovery facade for Android {@link InAppPurchaseProvider} implementations.
 *
 * <p>Combines explicitly registered channel adapters with {@link ServiceLoader}-discovered optional modules
 * (such as {@code provider-googleplay}) so domestic builds never bundle unwanted store SDKs.
 */
public final class InAppPurchaseProviderRegistry {
    private static final Map<String, InAppPurchaseProvider> EXPLICIT_PROVIDERS = new LinkedHashMap<>();
    private static boolean serviceLoaderEnabled = true;

    private InAppPurchaseProviderRegistry() {}

    /**
     * Registers or replaces an Android store provider by its {@link InAppPurchaseProvider#getProviderId()}.
     *
     * @param provider Non-null provider implementation with a non-empty identifier.
     */
    public static synchronized void register(InAppPurchaseProvider provider) {
        if (provider == null) {
            throw new IllegalArgumentException("HuxerUI InAppPurchase provider must not be null");
        }
        String id = provider.getProviderId();
        if (id == null || id.isEmpty()) {
            throw new IllegalArgumentException("HuxerUI InAppPurchase provider id must not be empty");
        }
        EXPLICIT_PROVIDERS.put(id, provider);
    }

    /**
     * Unregisters a previously registered provider identifier.
     *
     * @param providerId Provider identifier to remove.
     */
    public static synchronized void unregister(String providerId) {
        if (providerId != null) {
            EXPLICIT_PROVIDERS.remove(providerId);
        }
    }

    /**
     * Clears all explicitly registered providers (primarily intended for unit tests).
     */
    public static synchronized void clear() {
        EXPLICIT_PROVIDERS.clear();
    }

    /**
     * Enables or disables automatic {@link ServiceLoader} discovery (primarily intended for isolated unit tests).
     *
     * @param enabled True to include ServiceLoader providers; false to use only explicit registrations.
     */
    public static synchronized void setServiceLoaderEnabled(boolean enabled) {
        serviceLoaderEnabled = enabled;
    }

    /**
     * Returns all currently available providers ordered by descending priority.
     *
     * @return Snapshot list of discovered providers.
     */
    public static synchronized List<InAppPurchaseProvider> listProviders() {
        Map<String, InAppPurchaseProvider> merged = new LinkedHashMap<>();
        if (serviceLoaderEnabled) {
            ClassLoader loader = InAppPurchaseProvider.class.getClassLoader();
            ServiceLoader<InAppPurchaseProvider> discovered =
                    ServiceLoader.load(InAppPurchaseProvider.class, loader);
            for (InAppPurchaseProvider provider : discovered) {
                if (provider != null && provider.getProviderId() != null && !provider.getProviderId().isEmpty()) {
                    merged.putIfAbsent(provider.getProviderId(), provider);
                }
            }
        }
        merged.putAll(EXPLICIT_PROVIDERS);

        List<InAppPurchaseProvider> ordered = new ArrayList<>(merged.values());
        Collections.sort(ordered, new Comparator<InAppPurchaseProvider>() {
            @Override
            public int compare(InAppPurchaseProvider a, InAppPurchaseProvider b) {
                return Integer.compare(b.getPriority(), a.getPriority());
            }
        });
        return ordered;
    }

    /**
     * Selects the requested provider by identifier, or the highest-priority available provider when unset.
     *
     * @param preferredProviderId Optional explicit provider identifier, or {@code null}/empty for automatic selection.
     * @return Matching provider, or {@code null} if none matches or none is registered.
     */
    public static synchronized InAppPurchaseProvider select(String preferredProviderId) {
        List<InAppPurchaseProvider> candidates = listProviders();
        if (preferredProviderId != null && !preferredProviderId.isEmpty()) {
            for (InAppPurchaseProvider provider : candidates) {
                if (preferredProviderId.equals(provider.getProviderId())) {
                    return provider;
                }
            }
            return null;
        }
        return candidates.isEmpty() ? null : candidates.get(0);
    }
}
