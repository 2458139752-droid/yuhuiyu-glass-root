package dev.yuhuiyu.glassroot;

import android.app.Activity;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.ScrollView;
import android.widget.Toast;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * 玉惠玉 Root 版主页：液态玻璃弹窗卡片（与免 Root 版同风格）。
 * Root 版悬浮窗是守护进程（SurfaceControl 直接画），这里只负责启动/关闭。
 * 首次启动在 KernelSU 里给本 App 授权 root 即可，不需要悬浮窗/无障碍权限。
 */
public class MainActivity extends Activity {
    private TextView status;
    // 代次计数：启动/关闭的结果不被初始刷新线程覆盖回「未运行」
    private final AtomicInteger gen = new AtomicInteger(0);

    private int dp(float v) {
        return Math.round(TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics()));
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        hideSystemBars();
        getWindow().setBackgroundDrawableResource(android.R.color.black);

        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(Color.parseColor("#060607"));

        ImageView bg = new ImageView(this);
        bg.setImageResource(R.drawable.bg_blur);
        bg.setScaleType(ImageView.ScaleType.FIT_CENTER);
        root.addView(bg, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setGravity(Gravity.CENTER_HORIZONTAL);
        card.setPadding(dp(26), dp(28), dp(26), dp(24));
        GradientDrawable cardBg = new GradientDrawable(
                GradientDrawable.Orientation.TL_BR,
                new int[]{Color.argb(150, 42, 44, 58), Color.argb(120, 18, 19, 28)});
        cardBg.setCornerRadius(dp(32));
        cardBg.setStroke(Math.max(1, dp(1)), Color.argb(90, 255, 255, 255));
        card.setBackground(cardBg);

        ImageView avatar = new ImageView(this);
        avatar.setImageResource(R.drawable.avatar_circle);
        avatar.setScaleType(ImageView.ScaleType.FIT_CENTER);
        LinearLayout.LayoutParams avLp = new LinearLayout.LayoutParams(dp(92), dp(92));
        avLp.bottomMargin = dp(14);
        card.addView(avatar, avLp);

        TextView title = new TextView(this);
        title.setText("玉惠玉");
        title.setTextColor(Color.parseColor("#FFF6E8"));
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 30);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setGravity(Gravity.CENTER);
        title.setLetterSpacing(0.08f);
        card.addView(title);

        TextView sub = new TextView(this);
        sub.setText("液态玻璃悬浮窗 · Root 版 v4.0");
        sub.setTextColor(Color.parseColor("#B9B3CC"));
        sub.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        sub.setGravity(Gravity.CENTER);
        sub.setPadding(0, dp(6), 0, dp(18));
        card.addView(sub);

        TextView notice = new TextView(this);
        notice.setText("公告\n本程序由玉惠玉开发维护。\n打开本页守护进程自动常驻待命，单击任意音量键立即展开/收起；调音量请按住音量键不放（长按连续调）。\n遇到问题欢迎反馈，感谢你的使用与支持。");
        notice.setTextColor(Color.parseColor("#E8E2F2"));
        notice.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        notice.setLineSpacing(dp(4), 1f);
        notice.setGravity(Gravity.CENTER);
        notice.setPadding(0, 0, 0, dp(18));
        card.addView(notice);

        status = new TextView(this);
        status.setText("正在检测悬浮窗状态…");
        status.setTextColor(Color.parseColor("#9A93B4"));
        status.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        status.setGravity(Gravity.START);
        status.setTextIsSelectable(true);
        status.setPadding(0, 0, 0, dp(14));
        card.addView(status);

        card.addView(makeButton("启动 Root 悬浮窗", true, new View.OnClickListener() {
            @Override public void onClick(View v) { startFloat(); }
        }));
        View spacer = new View(this);
        spacer.setLayoutParams(new LinearLayout.LayoutParams(1, dp(10)));
        card.addView(spacer);
        card.addView(makeButton("关闭悬浮窗", false, new View.OnClickListener() {
            @Override public void onClick(View v) { closeFloat(); }
        }));

        TextView hint = new TextView(this);
        hint.setText("首次启动请在 KernelSU 里允许本 App 的 root 授权。\n不需要悬浮窗和无障碍权限。");
        hint.setTextColor(Color.parseColor("#7E7799"));
        hint.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        hint.setGravity(Gravity.CENTER);
        hint.setPadding(0, dp(16), 0, 0);
        card.addView(hint);

        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.addView(card, new ScrollView.LayoutParams(
                ScrollView.LayoutParams.MATCH_PARENT,
                ScrollView.LayoutParams.WRAP_CONTENT));
        FrameLayout.LayoutParams cardLp = new FrameLayout.LayoutParams(
                Math.min(dp(380), getResources().getDisplayMetrics().widthPixels - dp(32)),
                FrameLayout.LayoutParams.MATCH_PARENT);
        cardLp.gravity = Gravity.CENTER;
        cardLp.topMargin = dp(16);
        cardLp.bottomMargin = dp(16);
        root.addView(scroll, cardLp);
        setContentView(root);
        refreshStatus();
    }

    private View makeButton(String text, boolean primary, View.OnClickListener click) {
        TextView b = new TextView(this);
        b.setText(text);
        b.setGravity(Gravity.CENTER);
        b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        b.setTypeface(Typeface.DEFAULT_BOLD);
        b.setTextColor(primary ? Color.parseColor("#1A1408") : Color.parseColor("#F2ECFF"));
        b.setPadding(dp(16), dp(13), dp(16), dp(13));
        GradientDrawable bg = new GradientDrawable(
                GradientDrawable.Orientation.LEFT_RIGHT,
                primary
                        ? new int[]{Color.parseColor("#F3D29B"), Color.parseColor("#D9A85C")}
                        : new int[]{Color.argb(70, 255, 255, 255), Color.argb(40, 255, 255, 255)});
        bg.setCornerRadius(dp(16));
        if (!primary) bg.setStroke(Math.max(1, dp(1)), Color.argb(70, 255, 255, 255));
        b.setBackground(bg);
        b.setOnClickListener(click);
        b.setLayoutParams(new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        return b;
    }

    private void refreshStatus() {
        final int myGen = gen.get();
        new Thread(new Runnable() {
            @Override public void run() {
                // v4.0：主页打开就拉起守护进程常驻待命（后台做，点启动/音量键零等待）
                Bin.prewarmStandby(MainActivity.this);
                final String su = Bin.checkRoot();
                final String info = su != null ? Bin.info() : "";
                final int pid = Bin.parseDaemonPid(info);
                final String st = pid > 0 ? info.trim() : "";
                runOnUiThread(new Runnable() {
                    @Override public void run() {
                        if (myGen != gen.get()) return; // 已有启动/关闭结果，不覆盖
                        if (su == null) {
                            status.setText("未拿到 root 授权\n" + Bin.lastError);
                        } else if (pid > 0) {
                            status.setText("悬浮窗常驻待命 pid=" + pid
                                    + " · 单击音量键展开/收起，长按调音量\n"
                                    + "root 已授权（uid=0 · " + su + "）"
                                    + (st.isEmpty() ? "" : "\n" + st));
                        } else {
                            status.setText("悬浮窗未运行（常驻待命已关或启动失败）\n"
                                    + "root 已授权（uid=0 · " + su + "）"
                                    + "\n点「启动 Root 悬浮窗」，每一步结果会显示在这里");
                        }
                    }
                });
            }
        }).start();
    }

    private void startFloat() {
        final int myGen = gen.incrementAndGet();
        status.setText("正在启动…");
        new Thread(new Runnable() {
            @Override public void run() {
                final boolean ok = Bin.start(MainActivity.this);
                final String report = Bin.lastReport;
                runOnUiThread(new Runnable() {
                    @Override public void run() {
                        if (myGen != gen.get()) return;
                        Toast.makeText(MainActivity.this,
                                ok ? "Root 悬浮窗已启动" : "启动失败，看下面每一步结果",
                                Toast.LENGTH_SHORT).show();
                        status.setText((ok ? "✓ 启动成功\n" : "✗ 启动失败\n") + report);
                    }
                });
            }
        }).start();
    }

    private void closeFloat() {
        gen.incrementAndGet();
        new Thread(new Runnable() {
            @Override public void run() {
                Bin.setStandbyEnabled(false); // 关了就别被主页自动拉起，点启动恢复待命
                Bin.killOld();
                try { Thread.sleep(80); } catch (InterruptedException ignored) {}
                final boolean running = Bin.isRunning();
                runOnUiThread(new Runnable() {
                    @Override public void run() {
                        Toast.makeText(MainActivity.this,
                                running ? "关闭失败" : "悬浮窗已关闭",
                                Toast.LENGTH_SHORT).show();
                        refreshStatus();
                    }
                });
            }
        }).start();
    }

    private void hideSystemBars() {
        try {
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.R) {
                android.view.WindowInsetsController ctrl = getWindow().getInsetsController();
                if (ctrl != null) {
                    ctrl.hide(android.view.WindowInsets.Type.statusBars()
                            | android.view.WindowInsets.Type.navigationBars());
                    ctrl.setSystemBarsBehavior(
                            android.view.WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                }
            } else {
                getWindow().getDecorView().setSystemUiVisibility(
                        android.view.View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                                | android.view.View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                                | android.view.View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                                | android.view.View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                                | android.view.View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                                | android.view.View.SYSTEM_UI_FLAG_FULLSCREEN);
            }
        } catch (Throwable ignored) {}
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) hideSystemBars();
    }
}
