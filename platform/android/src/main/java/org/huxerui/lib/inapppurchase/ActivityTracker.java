package org.huxerui.lib.inapppurchase;

import android.app.Activity;
import android.app.Application;
import android.content.Context;
import android.os.Bundle;

import java.lang.ref.WeakReference;

/**
 * Tracks the currently resumed foreground {@link Activity} without retaining strong references.
 */
final class ActivityTracker implements Application.ActivityLifecycleCallbacks {
    private static final ActivityTracker INSTANCE = new ActivityTracker();

    private boolean registered = false;
    private WeakReference<Activity> currentActivity = new WeakReference<>(null);

    private ActivityTracker() {}

    static synchronized ActivityTracker ensureRegistered(Context context) {
        if (!INSTANCE.registered && context != null) {
            Context app = context.getApplicationContext();
            if (app instanceof Application) {
                ((Application) app).registerActivityLifecycleCallbacks(INSTANCE);
                INSTANCE.registered = true;
            }
            if (context instanceof Activity) {
                INSTANCE.currentActivity = new WeakReference<>((Activity) context);
            }
        }
        return INSTANCE;
    }

    synchronized Activity getCurrentActivity() {
        Activity activity = currentActivity.get();
        if (activity == null || activity.isFinishing() || activity.isDestroyed()) {
            return null;
        }
        return activity;
    }

    @Override
    public void onActivityCreated(Activity activity, Bundle savedInstanceState) {}

    @Override
    public void onActivityStarted(Activity activity) {
        synchronized (this) {
            if (currentActivity.get() == null) {
                currentActivity = new WeakReference<>(activity);
            }
        }
    }

    @Override
    public synchronized void onActivityResumed(Activity activity) {
        currentActivity = new WeakReference<>(activity);
    }

    @Override
    public synchronized void onActivityPaused(Activity activity) {
        if (currentActivity.get() == activity) {
            currentActivity.clear();
        }
    }

    @Override
    public void onActivityStopped(Activity activity) {}

    @Override
    public void onActivitySaveInstanceState(Activity activity, Bundle outState) {}

    @Override
    public synchronized void onActivityDestroyed(Activity activity) {
        if (currentActivity.get() == activity) {
            currentActivity.clear();
        }
    }
}
