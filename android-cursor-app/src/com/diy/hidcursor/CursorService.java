package com.diy.hidcursor;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.graphics.PixelFormat;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbDeviceConnection;
import android.hardware.usb.UsbManager;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.provider.Settings;
import android.view.Gravity;
import android.view.WindowManager;

import java.util.Map;

/**
 * 隐藏 Feature Report 光标通道的手机端：
 *  - 只枚举 stealth 触摸屏设备（默认 222A:0001），不 claim 任何接口、不走 vendor bulk；
 *  - 每 ~16 ms 用控制端点发 HID GET_REPORT(Feature, ID=0x20)（0xA1/0x01, wValue=0x0300|0x20），
 *    取回 9 字节：[0x20, flags, x lo, x hi, y lo, y hi, seq, 0xC5, ver]（首字节是 HID 自动补的 Report ID）；这次读取同时是板端 cursor_requested 的心跳；
 *  - 用前台服务 + TYPE_APPLICATION_OVERLAY 全屏透明层画箭头（FLAG_NOT_FOCUSABLE|NOT_TOUCHABLE, alpha .75）。
 * 板端 3 秒收不到轮询会自己把 cursor_enabled 关掉（和官方 APP 的 APP_CURSOR_ENABLE 心跳同一个机制）。
 */
public final class CursorService extends Service {
    static final int VID = 0x222A, PID = 0x0001;
    static final int REPORT_ID = 0x20;
    static final String ACTION_USB_PERM = "com.diy.hidcursor.USB_PERM";
    private static final String CHANNEL = "hidcursor";
    private static final int NOTIFY_ID = 7;
    private static final int REQUEST_TYPE_FEATURE = 3;
    private static final int GET_REPORT = 0x01;
    private static final int CTL_IN = 0xA1;           // bmRequestType: 设备→主机, 类, 接口

    private WindowManager wm;
    private CursorView view;
    private boolean added;
    private UsbManager usb;
    private UsbDeviceConnection conn;
    private volatile boolean running;
    private boolean loggedOk;
    private Thread worker;
    private final Handler main = new Handler(Looper.getMainLooper());

    private final BroadcastReceiver permReceiver = new BroadcastReceiver() {
        @Override public void onReceive(Context context, Intent intent) {
            if (ACTION_USB_PERM.equals(intent.getAction())) {
                synchronized (CursorService.this) { CursorService.this.notifyAll(); }
            }
        }
    };

    @Override public void onCreate() {
        super.onCreate();
        usb = (UsbManager) getSystemService(Context.USB_SERVICE);
        IntentFilter f = new IntentFilter(ACTION_USB_PERM);
        if (Build.VERSION.SDK_INT >= 33) registerReceiver(permReceiver, f, Context.RECEIVER_NOT_EXPORTED);
        else registerReceiver(permReceiver, f);
    }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        android.util.Log.i("HidCursor", "onStartCommand overlay=" + Settings.canDrawOverlays(this));
        try {
            Notification n = notification();
            if (Build.VERSION.SDK_INT >= 29) startForeground(NOTIFY_ID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE);
            else startForeground(NOTIFY_ID, n);
        } catch (Throwable t) {
            // Android 14+：connectedDevice 前台服务缺运行时前提会 SecurityException → 服务直接崩、连 USB 授权弹窗都不会出现
            android.util.Log.e("HidCursor", "startForeground failed: " + t);
            stopSelf();
            return START_NOT_STICKY;
        }
        if (!Settings.canDrawOverlays(this)) {
            android.util.Log.w("HidCursor", "no overlay permission -> stop");
            stopSelf();
            return START_NOT_STICKY;
        }
        if (!running) {
            try { addOverlay(); } catch (Throwable t) { android.util.Log.e("HidCursor", "addOverlay failed: " + t); }
            running = true;
            worker = new Thread(this::pollLoop, "hid-cursor");
            worker.setDaemon(true);
            worker.start();
            android.util.Log.i("HidCursor", "service started");
        }
        return START_STICKY;
    }

    private Notification notification() {
        NotificationManager nm = (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
        nm.createNotificationChannel(new NotificationChannel(CHANNEL, "HID 光标", NotificationManager.IMPORTANCE_LOW));
        PendingIntent open = PendingIntent.getActivity(this, 1,
                new Intent(this, MainActivity.class), PendingIntent.FLAG_IMMUTABLE);
        return new Notification.Builder(this, CHANNEL)
                .setContentTitle("HID 光标运行中")
                .setContentText("隐藏 Feature Report 通道（无厂商接口）")
                .setSmallIcon(android.R.drawable.ic_menu_mylocation)
                .setContentIntent(open)
                .build();
    }

    private void addOverlay() {
        wm = (WindowManager) getSystemService(Context.WINDOW_SERVICE);
        view = new CursorView(this);
        WindowManager.LayoutParams lp = new WindowManager.LayoutParams(
                WindowManager.LayoutParams.MATCH_PARENT, WindowManager.LayoutParams.MATCH_PARENT,
                WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE
                        | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN | WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS
                        | WindowManager.LayoutParams.FLAG_HARDWARE_ACCELERATED,
                PixelFormat.TRANSLUCENT);
        lp.gravity = Gravity.TOP | Gravity.START;
        lp.alpha = .75f;                              // 不超过 0.8，Android 12 以上触控才能穿过去到游戏
        if (Build.VERSION.SDK_INT >= 28) lp.layoutInDisplayCutoutMode =
                WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
        wm.addView(view, lp);
        added = true;
    }

    private UsbDevice findDevice() {
        for (Map.Entry<String, UsbDevice> e : usb.getDeviceList().entrySet()) {
            UsbDevice d = e.getValue();
            if (d.getVendorId() == VID && d.getProductId() == PID) return d;
        }
        return null;
    }

    private void pollLoop() {
        int fails = 0;
        while (running) {
            try {
                if (conn == null) {
                    UsbDevice dev = findDevice();
                    if (dev == null) { hide(); sleep(400); continue; }
                    if (!usb.hasPermission(dev)) { askPermission(dev); sleep(700); continue; }
                    UsbDeviceConnection c = usb.openDevice(dev);
                    if (c == null) { sleep(500); continue; }
                    conn = c;
                    fails = 0;
                    android.util.Log.i("HidCursor", "USB opened " + dev.getDeviceName());
                }
                // HID 規定：GET_REPORT(Feature, ReportID≠0) 的回應第 0 個字節是 Report ID 本身
                // （TinyUSB 在呼叫 tud_hid_get_report_cb 之前自動補上），後面才是我們的 8 字節資料 → 一共 9 字節。
                byte[] buf = new byte[9];
                int n = conn.controlTransfer(CTL_IN, GET_REPORT, (REQUEST_TYPE_FEATURE << 8) | REPORT_ID,
                        0, buf, buf.length, 100);
                if (n == 9 && (buf[0] & 0xff) == REPORT_ID && (buf[7] & 0xff) == 0xC5 && (buf[8] & 0xff) == 1) {
                    if (fails == 0 && !loggedOk) {
                        loggedOk = true;
                        android.util.Log.i("HidCursor", "GET_REPORT ok flags=" + (buf[1] & 0xff)
                                + " x=" + ((buf[2] & 0xff) | ((buf[3] & 0xff) << 8))
                                + " y=" + ((buf[4] & 0xff) | ((buf[5] & 0xff) << 8)));
                    }
                    fails = 0;
                    int flags = buf[1] & 0xff;
                    int x = (buf[2] & 0xff) | ((buf[3] & 0xff) << 8);
                    int y = (buf[4] & 0xff) | ((buf[5] & 0xff) << 8);
                    final int mf = flags, mx = x, my = y;
                    main.post(() -> { if (view != null) view.state(mf, mx, my); });
                    sleep(16);
                } else {
                    if (fails == 0) android.util.Log.w("HidCursor", "GET_REPORT bad reply n=" + n
                            + " b0=" + (buf[0] & 0xff) + " b7=" + (buf[7] & 0xff) + " b8=" + (buf[8] & 0xff));
                    if (++fails > 20) { closeConn(); hide(); }   // 板子拔了 / 切了模式：重新枚举
                    sleep(40);
                }
            } catch (Throwable t) {
                closeConn();
                sleep(300);
            }
        }
    }

    private void askPermission(UsbDevice dev) {
        Intent i = new Intent(ACTION_USB_PERM).setPackage(getPackageName());
        int flags = PendingIntent.FLAG_UPDATE_CURRENT;
        if (Build.VERSION.SDK_INT >= 31) flags |= PendingIntent.FLAG_MUTABLE;
        PendingIntent pi = PendingIntent.getBroadcast(this, 2, i, flags);
        usb.requestPermission(dev, pi);
    }

    private void closeConn() {
        UsbDeviceConnection c = conn;
        conn = null;
        if (c != null) try { c.close(); } catch (Throwable ignored) {}
    }

    private void hide() {
        main.post(() -> { if (view != null) view.hide(); });
    }

    private static void sleep(long ms) {
        try { Thread.sleep(ms); } catch (InterruptedException ignored) {}
    }

    @Override public void onDestroy() {
        running = false;
        Thread t = worker;
        worker = null;
        if (t != null) t.interrupt();
        closeConn();
        try { unregisterReceiver(permReceiver); } catch (Throwable ignored) {}
        if (added && wm != null && view != null) try { wm.removeView(view); } catch (Throwable ignored) {}
        added = false;
        view = null;
        super.onDestroy();
    }

    @Override public IBinder onBind(Intent intent) { return null; }
}
