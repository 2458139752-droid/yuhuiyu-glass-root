package dev.yuhuiyu.glassroot;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

/** 覆盖安装后，若旧守护进程在跑，自动换成新版。 */
public class UpdateReceiver extends BroadcastReceiver {
    @Override
    public void onReceive(Context context, Intent intent) {
        final Context app = context.getApplicationContext();
        new Thread(new Runnable() {
            @Override public void run() {
                if (Bin.isRunning()) {
                    Bin.killOld();
                    try { Thread.sleep(300); } catch (InterruptedException ignored) {}
                    Bin.start(app);
                }
            }
        }).start();
    }
}
