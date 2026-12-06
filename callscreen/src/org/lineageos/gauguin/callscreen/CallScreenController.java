package org.lineageos.gauguin.callscreen;

import android.content.Context;
import android.hardware.Sensor;
import android.hardware.display.DisplayManager;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.media.AudioDeviceInfo;
import android.media.AudioManager;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
import android.os.SystemClock;
import android.os.SystemProperties;
import android.util.Log;
import android.view.Display;

/**
 * Turns the screen off while the phone is held at the ear during an earpiece
 * call, as gauguin has no proximity sensor. With ambient light, a covered front
 * light sensor counts as near; in the dark, the at-ear pose from gravity does.
 */
class CallScreenController implements SensorEventListener {
    private static final String TAG = "CallScreen";
    private static final String PROP_ENABLE = "persist.sys.gauguin.callscreen";

    private static final float BRIGHT_LUX = 5f;
    private static final float COVERED_LUX = 1f;
    private static final float COVERED_RATIO = 0.1f;
    private static final float UNCOVERED_LUX = 3f;
    private static final float UNCOVERED_RATIO = 0.25f;
    private static final long AMBIENT_WINDOW_MS = 5000;

    private static final float EAR_PITCH = 60f;
    private static final float EAR_ROLL = 12f;
    private static final float AWAY_PITCH = 50f;
    private static final float AWAY_ROLL = 6f;

    private static final long NEAR_DEBOUNCE_MS = 300;
    private static final long FAR_DEBOUNCE_MS = 150;
    private static final long LINGER_MS = 10000;
    private static final long RESLEEP_MS = 300;
    private static final int SENSOR_PERIOD_US = 100000;

    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final AudioManager mAudioManager;
    private final DisplayManager mDisplayManager;
    private final PowerManager mPowerManager;
    private final SensorManager mSensorManager;
    private final PowerManager.WakeLock mWakeLock;
    private final Sensor mLight;
    private final Sensor mGravity;

    private boolean mArmed;
    private boolean mListening;
    private boolean mNear;
    private boolean mSleptByUs;
    private boolean mDarkMode;
    private float mRefLux;

    private float mLux = -1f;
    private float mPitch;
    private float mRoll;
    private boolean mHaveGravity;

    private final float[] mLuxHistory = new float[64];
    private final long[] mLuxTime = new long[64];
    private int mLuxCount;
    private int mLuxHead;

    private boolean mPendingNear;
    private final Runnable mDebounced = this::applyPending;
    private final Runnable mLingerTimeout = this::stopListening;
    private final Runnable mResleep = this::resleep;

    private final DisplayManager.DisplayListener mDisplayListener =
            new DisplayManager.DisplayListener() {
                @Override
                public void onDisplayAdded(int displayId) {
                }

                @Override
                public void onDisplayRemoved(int displayId) {
                }

                @Override
                public void onDisplayChanged(int displayId) {
                    if (displayId == Display.DEFAULT_DISPLAY && mNear
                            && mPowerManager.isInteractive()) {
                        mHandler.removeCallbacks(mResleep);
                        mHandler.postDelayed(mResleep, RESLEEP_MS);
                    }
                }
            };

    CallScreenController(Context context) {
        mAudioManager = context.getSystemService(AudioManager.class);
        mDisplayManager = context.getSystemService(DisplayManager.class);
        mPowerManager = context.getSystemService(PowerManager.class);
        mSensorManager = context.getSystemService(SensorManager.class);
        mWakeLock = mPowerManager.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, TAG);
        mWakeLock.setReferenceCounted(false);
        mLight = mSensorManager.getDefaultSensor(Sensor.TYPE_LIGHT);
        mGravity = mSensorManager.getDefaultSensor(Sensor.TYPE_GRAVITY);
    }

    void start() {
        if (mLight == null || mGravity == null) {
            Log.e(TAG, "light or gravity sensor missing");
            return;
        }
        mAudioManager.addOnModeChangedListener(mHandler::post, mode -> update());
        mAudioManager.addOnCommunicationDeviceChangedListener(mHandler::post, dev -> update());
        update();
    }

    private void update() {
        int mode = mAudioManager.getMode();
        AudioDeviceInfo dev = mAudioManager.getCommunicationDevice();
        boolean inCall = mode == AudioManager.MODE_IN_CALL
                || mode == AudioManager.MODE_IN_COMMUNICATION;
        boolean earpiece = dev != null && dev.getType() == AudioDeviceInfo.TYPE_BUILTIN_EARPIECE;
        boolean armed = inCall && earpiece && SystemProperties.getBoolean(PROP_ENABLE, true);
        if (armed == mArmed) {
            return;
        }
        mArmed = armed;
        Log.i(TAG, "armed " + armed + " (mode " + mode + ", device "
                + (dev == null ? "none" : dev.getType()) + ")");
        if (armed) {
            mHandler.removeCallbacks(mLingerTimeout);
            startListening();
        } else if (mNear && mSleptByUs) {
            mHandler.postDelayed(mLingerTimeout, LINGER_MS);
        } else {
            stopListening();
        }
    }

    private void startListening() {
        if (mListening) {
            return;
        }
        mListening = true;
        mNear = false;
        mPendingNear = false;
        mSleptByUs = false;
        mHaveGravity = false;
        mLux = -1f;
        mLuxCount = 0;
        mWakeLock.acquire();
        mSensorManager.registerListener(this, mLight, SENSOR_PERIOD_US, mHandler);
        mSensorManager.registerListener(this, mGravity, SENSOR_PERIOD_US, mHandler);
        mDisplayManager.registerDisplayListener(mDisplayListener, mHandler);
    }

    private void stopListening() {
        mHandler.removeCallbacks(mDebounced);
        mHandler.removeCallbacks(mLingerTimeout);
        mHandler.removeCallbacks(mResleep);
        if (!mListening) {
            return;
        }
        mListening = false;
        mSensorManager.unregisterListener(this);
        mDisplayManager.unregisterDisplayListener(mDisplayListener);
        if (mNear) {
            Log.i(TAG, "stopped while near, screen left as is");
        }
        mNear = false;
        mSleptByUs = false;
        mWakeLock.release();
    }

    @Override
    public void onSensorChanged(SensorEvent e) {
        long now = SystemClock.uptimeMillis();
        if (e.sensor == mLight) {
            mLux = e.values[0];
            if (!mNear) {
                recordLux(now, mLux);
            }
        } else {
            float g = (float) Math.sqrt(e.values[0] * e.values[0] + e.values[1] * e.values[1]
                    + e.values[2] * e.values[2]);
            if (g < 1f) {
                return;
            }
            mPitch = (float) Math.toDegrees(Math.atan2(e.values[1], e.values[2]));
            mRoll = (float) Math.toDegrees(Math.asin(Math.max(-1f, Math.min(1f, e.values[0] / g))));
            mHaveGravity = true;
        }
        evaluate();
    }

    private void evaluate() {
        if (mLux < 0f || !mHaveGravity) {
            return;
        }
        boolean want;
        if (!mNear) {
            float ref = ambientLux();
            boolean dark = ref < BRIGHT_LUX;
            want = dark ? atEar() : mLux <= Math.max(COVERED_LUX, ref * COVERED_RATIO);
            if (want && !mPendingNear) {
                mDarkMode = dark;
                mRefLux = ref;
            }
        } else if (mDarkMode) {
            want = !(awayPose() || mLux > Math.max(BRIGHT_LUX, UNCOVERED_LUX));
        } else {
            want = mLux <= Math.max(UNCOVERED_LUX, mRefLux * UNCOVERED_RATIO);
        }
        if (want == mNear) {
            mHandler.removeCallbacks(mDebounced);
            mPendingNear = mNear;
            return;
        }
        if (want != mPendingNear || !mHandler.hasCallbacks(mDebounced)) {
            mPendingNear = want;
            mHandler.removeCallbacks(mDebounced);
            mHandler.postDelayed(mDebounced, want ? NEAR_DEBOUNCE_MS : FAR_DEBOUNCE_MS);
        }
    }

    private boolean atEar() {
        return mPitch >= EAR_PITCH && Math.abs(mRoll) >= EAR_ROLL;
    }

    private boolean awayPose() {
        return mPitch < AWAY_PITCH || Math.abs(mRoll) < AWAY_ROLL;
    }

    private void applyPending() {
        if (mPendingNear == mNear) {
            return;
        }
        mNear = mPendingNear;
        Log.i(TAG, (mNear ? "near" : "far") + (mDarkMode ? " (dark)" : "")
                + String.format(" lux %.1f ref %.1f pitch %.0f roll %.0f",
                        mLux, mRefLux, mPitch, mRoll));
        if (mNear) {
            sleep();
        } else {
            mHandler.removeCallbacks(mResleep);
            if (mSleptByUs && !mPowerManager.isInteractive()) {
                mPowerManager.wakeUp(SystemClock.uptimeMillis(),
                        PowerManager.WAKE_REASON_APPLICATION, "callscreen:far");
            }
            mSleptByUs = false;
            if (!mArmed) {
                stopListening();
            }
        }
    }

    private void sleep() {
        if (mPowerManager.isInteractive()) {
            mPowerManager.goToSleep(SystemClock.uptimeMillis(),
                    PowerManager.GO_TO_SLEEP_REASON_APPLICATION,
                    PowerManager.GO_TO_SLEEP_FLAG_NO_DOZE);
            mSleptByUs = true;
        }
    }

    /* Keep the screen off while near, as with a proximity sensor: the side key is easily
     * pressed while the phone is held at the ear. */
    private void resleep() {
        if (mListening && mNear && mPowerManager.isInteractive()) {
            Log.i(TAG, "woken while near, screen off again");
            sleep();
        }
    }

    private void recordLux(long now, float lux) {
        mLuxHistory[mLuxHead] = lux;
        mLuxTime[mLuxHead] = now;
        mLuxHead = (mLuxHead + 1) % mLuxHistory.length;
        if (mLuxCount < mLuxHistory.length) {
            mLuxCount++;
        }
    }

    private float ambientLux() {
        long now = SystemClock.uptimeMillis();
        float max = 0f;
        for (int i = 0; i < mLuxCount; i++) {
            int idx = (mLuxHead - 1 - i + mLuxHistory.length) % mLuxHistory.length;
            if (now - mLuxTime[idx] > AMBIENT_WINDOW_MS && i > 0) {
                break;
            }
            max = Math.max(max, mLuxHistory[idx]);
        }
        return max;
    }

    @Override
    public void onAccuracyChanged(Sensor sensor, int accuracy) {
    }
}
