package dev.yuhuiyu.glassroot;

import android.content.Context;
import android.content.SharedPreferences;
import android.content.res.AssetFileDescriptor;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.concurrent.TimeUnit;

/** Root 守护进程的释放与执行，MainActivity 与 UpdateReceiver 共用。
 *
 * v3.5 启动流程重写（哥哥真机：点了启动仍显示未运行、无卡点信息）：
 * 1) 旧版每一步都单独调一次 su（检测/拷贝/删除/启动/查 pid/读状态/读日志
 *    十几次），慢且主页的初始刷新线程会把启动失败详情覆盖回「未运行」。
 * 2) 旧版用 cp 从 App 私有目录拷 ELF，KernelSU 挂载命名空间下 root
 *    可能看不到该路径；改为把 ELF 字节经 su 的 stdin 直接写入目标文件。
 * 3) 启动前先同步跑 `yuhuiyu_root --selftest`，把执行权限/SELinux/链接器
 *    问题和渲染崩溃分开；自检失败自动试 linker64 直接加载。
 * 4) 启动+等待+查 pid+读状态+读日志在同一次 su 里完成，结果整段回主页显示。
 */
final class Bin {
    static final String DEST = "/data/local/tmp/yuhuiyu_root";
    static final String LOG = "/data/local/tmp/yuhuiyu_root.log";
    static final String STATUS = "/data/local/tmp/yuhuiyu_root.status";
    static final String VER = "/data/local/tmp/yuhuiyu_root.ver";

    private static final String[] SU_CANDIDATES = {
            "su",
            "/data/adb/ksu/bin/su",
            "/system/bin/su",
            "/system/xbin/su",
            "/data/adb/ap/bin/su",
            "/sbin/su",
            "/su/bin/su",
            "/data/adb/magisk/su",
    };

    private static String suPath;
    private static SharedPreferences prefs;
    // v4.0 常驻待命：守护进程主页打开就拉起并缓存状态，点启动零 su 直接返回；
    // 单击音量键在守护进程内部只切显示，根本不走启动流程。
    private static volatile boolean daemonReady;
    private static volatile int daemonPidCached;
    private static final Object START_LOCK = new Object();
    static String lastError = "";
    static String lastReport = "";

    /** v3.9 提速：su 路径/已部署版本持久化，冷开 App 不再逐个试 su。 */
    static void init(Context c) {
        if (prefs == null) {
            prefs = c.getApplicationContext()
                    .getSharedPreferences("bin", Context.MODE_PRIVATE);
            if (suPath == null) suPath = prefs.getString("su_path", null);
        }
    }

    private static void savePref(String k, String v) {
        if (prefs != null) prefs.edit().putString(k, v).apply();
    }

    /** 当前包内守护进程标识：versionCode:字节数，变了才重新部署。 */
    private static String deployKey(Context c) {
        long size = -1;
        try {
            AssetFileDescriptor afd = c.getAssets().openFd("yuhuiyu_root");
            size = afd.getLength();
            afd.close();
        } catch (Exception ignored) {}
        int vc = 0;
        try {
            vc = c.getPackageManager().getPackageInfo(c.getPackageName(), 0).versionCode;
        } catch (Exception ignored) {}
        return vc + ":" + size;
    }

    private Bin() {}

    static final class Result {
        final int code;
        final String out;
        final String err;
        Result(int code, String out, String err) {
            this.code = code; this.out = out; this.err = err;
        }
        boolean ok() { return code == 0; }
        String detail() {
            String s = (err != null && !err.trim().isEmpty()) ? err.trim()
                    : (out == null ? "" : out.trim());
            if (s.length() > 300) s = s.substring(0, 300);
            return "退出码 " + code + (s.isEmpty() ? "" : "：" + s);
        }
        String all() {
            StringBuilder sb = new StringBuilder();
            if (out != null && !out.trim().isEmpty()) sb.append(out.trim());
            if (err != null && !err.trim().isEmpty()) {
                if (sb.length() > 0) sb.append('\n');
                sb.append("[stderr] ").append(err.trim());
            }
            return sb.toString();
        }
    }

    private static Thread drain(final InputStream in, final ByteArrayOutputStream buf) {
        Thread t = new Thread(new Runnable() {
            @Override public void run() {
                try {
                    byte[] b = new byte[4096];
                    int n;
                    while ((n = in.read(b)) > 0) buf.write(b, 0, n);
                } catch (Exception ignored) {}
            }
        });
        t.setDaemon(true);
        t.start();
        return t;
    }

    private static Result execSu(String su, String cmd, long timeoutSec) {
        return execSuStdin(su, cmd, null, timeoutSec);
    }

    /** 用指定 su 执行命令，可选把文件字节喂给 stdin（写 ELF 用），带超时。 */
    private static Result execSuStdin(String su, String cmd, final File stdinFile,
                                      long timeoutSec) {
        try {
            final Process p = Runtime.getRuntime().exec(new String[]{su, "-c", cmd});
            ByteArrayOutputStream outBuf = new ByteArrayOutputStream();
            ByteArrayOutputStream errBuf = new ByteArrayOutputStream();
            Thread t1 = drain(p.getInputStream(), outBuf);
            Thread t2 = drain(p.getErrorStream(), errBuf);
            Thread tw = null;
            if (stdinFile != null) {
                tw = new Thread(new Runnable() {
                    @Override public void run() {
                        try {
                            FileInputStream in = new FileInputStream(stdinFile);
                            OutputStream os = p.getOutputStream();
                            byte[] b = new byte[65536];
                            int n;
                            while ((n = in.read(b)) > 0) os.write(b, 0, n);
                            os.flush();
                            os.close();
                            in.close();
                        } catch (Exception ignored) {}
                    }
                });
                tw.setDaemon(true);
                tw.start();
            } else {
                try { p.getOutputStream().close(); } catch (Exception ignored) {}
            }
            boolean done = p.waitFor(timeoutSec, TimeUnit.SECONDS);
            if (!done) {
                p.destroyForcibly();
                return new Result(-2, outBuf.toString("UTF-8"),
                        "执行超时（" + timeoutSec + " 秒），su=" + su);
            }
            t1.join(500);
            t2.join(500);
            if (tw != null) tw.join(500);
            return new Result(p.exitValue(),
                    outBuf.toString("UTF-8"), errBuf.toString("UTF-8"));
        } catch (Exception e) {
            return new Result(-1, "", su + " 启动失败：" + e.getMessage());
        }
    }

    /**
     * 检测 root：逐个候选 su 执行 id，必须 uid=0。
     * 已验证过的 su 直接复用，不再每次重复执行（旧版每次查状态都调 su，
     * 一轮启动十几次 su，又慢又容易和刷新线程打架）。命令真失败时清缓存。
     */
    private static boolean suVerified;

    static synchronized String checkRoot() {
        if (suPath != null && suVerified) return suPath;
        StringBuilder sb = new StringBuilder();
        // 缓存的 su 排第一，命中就不用逐个试（预热线程里验，点击时零等待）
        java.util.List<String> order = new java.util.ArrayList<String>();
        if (suPath != null) order.add(suPath);
        for (String su : SU_CANDIDATES) if (!order.contains(su)) order.add(su);
        for (String su : order) {
            Result r = execSu(su, "id", 15);
            String out = r.out == null ? "" : r.out.trim();
            if (r.ok() && out.contains("uid=0")) {
                suPath = su;
                suVerified = true;
                savePref("su_path", su);
                lastError = "";
                return su;
            }
            if (sb.length() > 0) sb.append("；");
            sb.append(su).append("→").append(r.detail());
        }
        lastError = sb.toString();
        return null;
    }

    static Result su(String cmd) {
        String su = checkRoot();
        if (su == null) return new Result(-3, "", "未拿到 root：" + lastError);
        Result r = execSu(su, cmd, 25);
        if (!r.ok()) lastError = r.detail();
        return r;
    }

    static File extract(Context c) {
        init(c);
        File f = new File(c.getFilesDir(), "yuhuiyu_root");
        // v3.9：同版本已释放过就不重写 3.2MB（预热时做，点击启动不付这笔）
        String key = deployKey(c);
        if (f.isFile() && f.length() > 0 && prefs != null
                && key.equals(prefs.getString("extracted_key", ""))
                && key.endsWith(":" + f.length())) {
            return f;
        }
        try {
            InputStream in = c.getAssets().open("yuhuiyu_root");
            FileOutputStream out = new FileOutputStream(f);
            byte[] buf = new byte[65536];
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
            out.close();
            in.close();
            savePref("extracted_key", deployKey(c));
            return f;
        } catch (Exception e) {
            lastError = "释放守护进程文件失败：" + e.getMessage();
            return null;
        }
    }

    // pidof 先行（快），拿不到再扫 /proc comm 兜底
    private static final String PID_SCRIPT =
            "p=$(pidof yuhuiyu_root 2>/dev/null); "
            + "if [ -n \"$p\" ]; then echo $p; else "
            + "for d in /proc/[0-9]*; do c=$(cat $d/comm 2>/dev/null); "
            + "if [ \"$c\" = yuhuiyu_root ]; then echo ${d#/proc/}; fi; done; fi";

    private static final String KILL_SCRIPT =
            "p=$(pidof yuhuiyu_root 2>/dev/null); "
            + "if [ -n \"$p\" ]; then kill -9 $p 2>/dev/null; echo killed_old=$p; else "
            + "for d in /proc/[0-9]*; do cc=$(cat $d/comm 2>/dev/null); "
            + "if [ \"$cc\" = yuhuiyu_root ]; then kill -9 ${d#/proc/}; "
            + "echo killed_old=${d#/proc/}; fi; done; fi; ";

    /** 主页刷新一次 su 拿齐 pid+状态+日志，并同步常驻缓存（死了就清缓存）。 */
    static String info() {
        Result r = su("echo daemon_pid=$( " + PID_SCRIPT + " ); "
                + "echo ==status==; cat " + STATUS + " 2>/dev/null; "
                + "echo ==log==; tail -n 6 " + LOG + " 2>/dev/null");
        String out = (r.out == null) ? "" : r.out;
        int pid = parseDaemonPid(out);
        daemonReady = pid > 0;
        daemonPidCached = pid > 0 ? pid : 0;
        return out;
    }

    static boolean standbyEnabled() {
        return prefs == null || prefs.getBoolean("standby_enabled", true);
    }

    static void setStandbyEnabled(boolean on) {
        if (prefs != null) prefs.edit().putBoolean("standby_enabled", on).apply();
    }

    static int parseDaemonPid(String text) {
        return parseIntAfter(text, "daemon_pid=");
    }

    /** 开主页就后台预热：验 su + 释放 ELF 缓存。 */
    static void prewarm(Context c) {
        init(c);
        checkRoot();
        extract(c);
    }

    /**
     * v4.0：主页打开就把守护进程拉起常驻待命（在后台线程调用）。
     * 部署/自检/字体纹理初始化全在这时付完，之后点「启动」零 su、
     * 单击音量键只在守护进程内切显示，都是立即响应。
     * 用户点过「关闭」则不自动拉起，点「启动」恢复待命。
     */
    static void prewarmStandby(Context c) {
        init(c);
        if (checkRoot() == null) return;
        extract(c);
        if (standbyEnabled() && !daemonReady) start(c);
    }

    static int pid() {
        Result r = su(PID_SCRIPT);
        if (!r.ok() || r.out == null) return -1;
        for (String tok : r.out.trim().split("\\s+")) {
            try {
                int v = Integer.parseInt(tok);
                if (v > 0) return v;
            } catch (Exception ignored) {}
        }
        return -1;
    }

    static boolean isRunning() { return pid() > 0; }

    static boolean killOld() {
      synchronized (START_LOCK) {
        daemonReady = false;
        daemonPidCached = 0;
        Result r = su("for d in /proc/[0-9]*; do c=$(cat $d/comm 2>/dev/null); "
                + "if [ \"$c\" = yuhuiyu_root ]; then kill -9 ${d#/proc/}; "
                + "echo killed ${d#/proc/}; fi; done; exit 0");
        return r.ok();
      }
    }

    static String statusText() {
        Result r = su("cat " + STATUS + " 2>/dev/null; echo ---LOG---; "
                + "tail -n 6 " + LOG + " 2>/dev/null");
        return (r.out == null) ? "" : r.out.trim();
    }

    static String logTail() {
        Result r = su("tail -n 10 " + LOG + " 2>/dev/null");
        String s = r.out == null ? "" : r.out.trim();
        if (s.length() > 600) s = s.substring(s.length() - 600);
        return s;
    }

    private static int parseIntAfter(String text, String key) {
        if (text == null) return -999;
        int i = text.indexOf(key);
        if (i < 0) return -999;
        i += key.length();
        int j = i;
        if (j < text.length() && text.charAt(j) == '-') j++;
        while (j < text.length() && Character.isDigit(text.charAt(j))) j++;
        try { return Integer.parseInt(text.substring(i, j)); }
        catch (Exception e) { return -999; }
    }

    // 出帧轮询：20ms 查一次状态文件，出帧立刻返回（旧版固定 sleep 2 秒）
    private static final String POLL_FRAMES =
            "i=0; while [ $i -lt 200 ]; do "
            + "if grep -q '^frames=[1-9]' " + STATUS + " 2>/dev/null; then break; fi; "
            + "sleep 0.02; i=$((i+1)); done; ";

    private static String launchScript(String exe, String key) {
        return "rm -f " + STATUS + "; "
                + "setsid " + exe + " >>" + LOG + " 2>&1 </dev/null & "
                + "dp=$!; echo -1000 > /proc/$dp/oom_score_adj 2>/dev/null; "
                + "echo launch_shell_pid=$dp; " + POLL_FRAMES
                + "echo daemon_pid=$( " + PID_SCRIPT + " ); "
                + "echo ==status==; cat " + STATUS + " 2>&1; "
                + "echo ==log==; tail -n 15 " + LOG + " 2>&1";
    }

    /**
     * 启动守护进程，返回 true=已出帧。
     * v3.9 提速（旧版：重写 ELF + 自检 + 固定等 2 秒，点一下几秒才有反应）：
     * 快速路（同版本已部署过）：一次 su —— 已在跑直接报已运行；
     * 没跑就直接拉起 + 50ms 轮询出帧，不传 ELF、不自检、不固定等待。
     * 慢速路（首次/升级/文件丢了）：完整部署+自检，成功后记版本标记，
     * 之后都走快速路。耗时写进报告，可核验。
     */
    static boolean start(Context c) {
        synchronized (START_LOCK) { return startLocked(c); }
    }

    private static boolean startLocked(Context c) {
        long t0 = System.currentTimeMillis();
        init(c);
        setStandbyEnabled(true); // 点启动 = 恢复常驻待命
        if (daemonReady && daemonPidCached > 0) {
            long ms = System.currentTimeMillis() - t0;
            lastReport = "✓ 守护进程已常驻待命 pid=" + daemonPidCached
                    + "，单击音量键立即展开/收起，长按调音量\n启动耗时 " + ms
                    + "ms（常驻缓存，零 su、零初始化）";
            lastError = "";
            return true;
        }
        StringBuilder rep = new StringBuilder();
        String su = checkRoot();
        if (su == null) {
            lastReport = "✗ root 检测失败\n" + lastError;
            return false;
        }
        String key = deployKey(c);
        boolean deployed = prefs != null
                && key.equals(prefs.getString("deployed_key", ""));

        if (deployed) {
            // 一次 su：校验文件还在且版本对 → 已运行直接返回 / 没运行直接拉起
            String fast =
                    "p=$(pidof yuhuiyu_root 2>/dev/null); "
                    + "if [ -n \"$p\" ]; then echo already_running=1; "
                    + "echo daemon_pid=$p; exit 0; fi; "
                    + "ver=$(cat " + VER + " 2>/dev/null); "
                    + "if [ ! -x " + DEST + " ] || [ \"$ver\" != \"" + key + "\" ]; then "
                    + "echo need_deploy=1; exit 0; fi; "
                    + launchScript(DEST, key);
            Result r = execSu(su, fast, 15);
            String out = r.out == null ? "" : r.out;
            if (!out.contains("need_deploy=1")) {
                long ms = System.currentTimeMillis() - t0;
                int dpid = parseIntAfter(out, "daemon_pid=");
                long frames = parseIntAfter(out, "frames=");
                if (out.contains("already_running=1") && dpid > 0) {
                    daemonReady = true; daemonPidCached = dpid;
                    lastReport = "✓ 悬浮窗已在运行 pid=" + dpid
                            + "（不用重启，单击音量键展开/收起）\n启动耗时 " + ms + "ms";
                    lastError = "";
                    return true;
                }
                if (dpid > 0 && frames > 0) {
                    daemonReady = true; daemonPidCached = dpid;
                    lastReport = "✓ 已启动 pid=" + dpid + " frames=" + frames
                            + "，单击音量键展开/收起，长按调音量\n启动耗时 " + ms + "ms";
                    lastError = "";
                    return true;
                }
                rep.append("快速启动没出帧，转完整部署重试\n").append(r.all()).append('\n');
            } else {
                rep.append("守护进程文件不在/版本对不上，完整部署\n");
            }
        }

        // ---- 慢速路：完整部署（首次/升级） ----
        File f = extract(c);
        if (f == null) {
            lastReport = rep + "✗ " + lastError;
            return false;
        }
        rep.append("✓ 释放守护进程 ").append(f.length()).append(" 字节\n");

        String prep = KILL_SCRIPT
                + "cat > " + DEST + ".tmp && mv " + DEST + ".tmp " + DEST
                + " && chmod 755 " + DEST
                + " && (chcon u:object_r:shell_data_file:s0 " + DEST + " 2>/dev/null; true)"
                + " && echo \"" + key + "\" > " + VER
                + " && rm -f " + STATUS + " " + LOG
                + " && echo ==selftest== && " + DEST + " --selftest; echo selftest_exit=$?";
        Result r1 = execSuStdin(su, prep, f, 30);
        rep.append(r1.all()).append('\n');
        int selftest = parseIntAfter(r1.out, "selftest_exit=");
        boolean useLinker = false;
        if (selftest != 0) {
            Result r2 = execSu(su, "echo ==linker64-selftest==; "
                    + "/system/bin/linker64 " + DEST + " --selftest; "
                    + "echo linker_selftest_exit=$?", 20);
            rep.append(r2.all()).append('\n');
            if (parseIntAfter(r2.out, "linker_selftest_exit=") == 0) {
                useLinker = true;
                rep.append("→ 直接执行被拦，改用 linker64 加载\n");
            } else {
                lastReport = rep + "✗ 守护进程无法执行（自检两条路都失败，"
                        + "看上面退出码/stderr）";
                lastError = "守护进程无法执行";
                return false;
            }
        } else {
            rep.append("✓ 自检通过\n");
        }

        String exe = useLinker ? "/system/bin/linker64 " + DEST : DEST;
        Result r3 = execSu(su, launchScript(exe, key), 15);
        rep.append(r3.all()).append('\n');
        int dpid = parseIntAfter(r3.out, "daemon_pid=");
        long frames = parseIntAfter(r3.out, "frames=");
        long ms = System.currentTimeMillis() - t0;
        if (dpid > 0 && frames > 0) {
            daemonReady = true; daemonPidCached = dpid;
            if (!useLinker) savePref("deployed_key", key);
            rep.append("✓ 已启动 pid=").append(dpid)
               .append(" frames=").append(frames)
               .append("，单击音量键展开/收起，长按调音量\n启动耗时 ")
               .append(ms).append("ms（首次部署，下次点开更快）");
            lastReport = rep.toString();
            lastError = "";
            return true;
        }
        if (dpid > 0) {
            lastReport = rep + "✗ 进程在（pid=" + dpid
                    + "）但 4 秒没出帧，看上面 stage 卡在哪一步";
            lastError = "进程在但没出帧";
            return false;
        }
        lastReport = rep + "✗ 守护进程启动后退出，看上面 log 最后几行";
        lastError = "守护进程启动后退出";
        return false;
    }
}
