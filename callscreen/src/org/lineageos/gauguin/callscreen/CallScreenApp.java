package org.lineageos.gauguin.callscreen;

import android.app.Application;
import android.os.UserHandle;

public class CallScreenApp extends Application {
    @Override
    public void onCreate() {
        super.onCreate();
        if (UserHandle.myUserId() == UserHandle.USER_SYSTEM) {
            new CallScreenController(this).start();
        }
    }
}
