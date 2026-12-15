package org.huxerui.lib.inapppurchase;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.IntentSender;
import android.os.Bundle;

import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Transparent trampoline {@link Activity} that captures {@code onActivityResult} for store SDKs requiring
 * {@code startIntentSenderForResult} or {@code startActivityForResult} (such as Huawei HMS IAP and Honor IAP)
 * without modifying the host application's {@code MainActivity}.
 */
public final class InAppPurchaseActivityProxy extends Activity {
    private static final String EXTRA_REQUEST_ID = "org.huxerui.lib.inapppurchase.REQUEST_ID";
    private static final int PROXY_REQUEST_CODE = 0x4849;

    private static final AtomicInteger NEXT_REQUEST_ID = new AtomicInteger(1);
    private static final Map<Integer, PendingLaunch> PENDING = new ConcurrentHashMap<>();

    static final class PendingLaunch {
        final IntentSender intentSender;
        final Intent intent;
        final ActivityResultCallback callback;

        PendingLaunch(IntentSender intentSender, Intent intent, ActivityResultCallback callback) {
            this.intentSender = intentSender;
            this.intent = intent;
            this.callback = callback;
        }
    }

    private int activeRequestId = 0;
    private boolean delivered = false;

    static void launchIntentSender(
            Context context, Activity anchor, IntentSender intentSender, ActivityResultCallback callback) {
        if (intentSender == null) {
            if (callback != null) {
                callback.onActivityResult(Activity.RESULT_CANCELED, null);
            }
            return;
        }
        launch(context, anchor, new PendingLaunch(intentSender, null, callback));
    }

    static void launchIntent(
            Context context, Activity anchor, Intent intent, ActivityResultCallback callback) {
        if (intent == null) {
            if (callback != null) {
                callback.onActivityResult(Activity.RESULT_CANCELED, null);
            }
            return;
        }
        launch(context, anchor, new PendingLaunch(null, intent, callback));
    }

    static int registerPendingForTest(PendingLaunch launch) {
        int id = NEXT_REQUEST_ID.getAndIncrement();
        PENDING.put(id, launch);
        return id;
    }

    static boolean completePending(int requestId, int resultCode, Intent data) {
        PendingLaunch pending = PENDING.remove(requestId);
        if (pending == null) {
            return false;
        }
        if (pending.callback != null) {
            pending.callback.onActivityResult(resultCode, data);
        }
        return true;
    }

    private static void launch(Context context, Activity anchor, PendingLaunch pending) {
        int requestId = NEXT_REQUEST_ID.getAndIncrement();
        PENDING.put(requestId, pending);

        Context starter = anchor != null ? anchor : context;
        if (starter == null) {
            completePending(requestId, Activity.RESULT_CANCELED, null);
            return;
        }
        Intent proxyIntent = new Intent(starter, InAppPurchaseActivityProxy.class);
        proxyIntent.putExtra(EXTRA_REQUEST_ID, requestId);
        if (!(starter instanceof Activity)) {
            proxyIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        }
        try {
            starter.startActivity(proxyIntent);
        } catch (RuntimeException ex) {
            completePending(requestId, Activity.RESULT_CANCELED, null);
        }
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        activeRequestId = getIntent().getIntExtra(EXTRA_REQUEST_ID, 0);
        PendingLaunch pending = PENDING.get(activeRequestId);
        if (pending == null) {
            finish();
            return;
        }
        if (savedInstanceState != null) {
            return;
        }
        try {
            if (pending.intentSender != null) {
                startIntentSenderForResult(pending.intentSender, PROXY_REQUEST_CODE, null, 0, 0, 0);
            } else if (pending.intent != null) {
                startActivityForResult(pending.intent, PROXY_REQUEST_CODE);
            } else {
                deliverAndFinish(Activity.RESULT_CANCELED, null);
            }
        } catch (IntentSender.SendIntentException | RuntimeException ex) {
            deliverAndFinish(Activity.RESULT_CANCELED, null);
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == PROXY_REQUEST_CODE) {
            deliverAndFinish(resultCode, data);
        }
    }

    @Override
    protected void onDestroy() {
        if (!delivered && isFinishing() && activeRequestId != 0) {
            completePending(activeRequestId, Activity.RESULT_CANCELED, null);
            delivered = true;
        }
        super.onDestroy();
    }

    private void deliverAndFinish(int resultCode, Intent data) {
        if (!delivered && activeRequestId != 0) {
            delivered = true;
            completePending(activeRequestId, resultCode, data);
        }
        finish();
        overridePendingTransition(0, 0);
    }
}
