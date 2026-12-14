package org.huxerui.lib.inapppurchase;

import org.huxerui.PlatformPayload;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Bidirectional conversion between {@link PlatformPayload} and plain Java maps/lists used by Android SPI providers.
 */
final class PayloadConverter {
    private PayloadConverter() {}

    static PlatformPayload toPayload(Object value) {
        if (value == null) {
            return PlatformPayload.nullValue();
        }
        if (value instanceof PlatformPayload) {
            return (PlatformPayload) value;
        }
        if (value instanceof Boolean) {
            return PlatformPayload.booleanValue((Boolean) value);
        }
        if (value instanceof Byte || value instanceof Short || value instanceof Integer || value instanceof Long) {
            return PlatformPayload.int64(((Number) value).longValue());
        }
        if (value instanceof Float || value instanceof Double) {
            return PlatformPayload.doubleValue(((Number) value).doubleValue());
        }
        if (value instanceof String) {
            return PlatformPayload.string((String) value);
        }
        if (value instanceof byte[]) {
            return PlatformPayload.bytes((byte[]) value);
        }
        if (value instanceof List<?>) {
            List<?> raw = (List<?>) value;
            List<PlatformPayload> out = new ArrayList<>(raw.size());
            for (Object item : raw) {
                out.add(toPayload(item));
            }
            return PlatformPayload.list(out);
        }
        if (value instanceof Map<?, ?>) {
            Map<?, ?> raw = (Map<?, ?>) value;
            Map<String, PlatformPayload> out = new LinkedHashMap<>();
            for (Map.Entry<?, ?> entry : raw.entrySet()) {
                if (entry.getKey() != null && entry.getValue() != null) {
                    out.put(String.valueOf(entry.getKey()), toPayload(entry.getValue()));
                }
            }
            return PlatformPayload.object(out);
        }
        return PlatformPayload.string(String.valueOf(value));
    }

    static Object fromPayload(PlatformPayload payload) {
        if (payload == null || payload.isNull()) {
            return null;
        }
        switch (payload.kind()) {
            case BOOLEAN:
                return payload.requireBoolean();
            case INT64:
                return payload.requireInt64();
            case DOUBLE:
                return payload.requireDouble();
            case STRING:
                return payload.requireString();
            case BYTES:
                return payload.requireBytes();
            case LIST: {
                List<PlatformPayload> elements = payload.elements();
                List<Object> out = new ArrayList<>(elements.size());
                for (PlatformPayload item : elements) {
                    out.add(fromPayload(item));
                }
                return out;
            }
            case OBJECT: {
                Map<String, PlatformPayload> fields = payload.fields();
                Map<String, Object> out = new LinkedHashMap<>();
                for (Map.Entry<String, PlatformPayload> entry : fields.entrySet()) {
                    out.put(entry.getKey(), fromPayload(entry.getValue()));
                }
                return out;
            }
            default:
                return null;
        }
    }

    @SuppressWarnings("unchecked")
    static Map<String, Object> asObjectMap(PlatformPayload payload) {
        Object decoded = fromPayload(payload);
        if (decoded instanceof Map<?, ?>) {
            return (Map<String, Object>) decoded;
        }
        return new LinkedHashMap<>();
    }
}
