package com.diy.hidcursor;

import android.Manifest;
import android.app.Activity;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.Settings;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

/** 极简界面：授悬浮窗 → 启动/停止光标服务。USB 授权弹窗由 CursorService 首次轮询时触发。 */
public final class MainActivity extends Activity {
    private TextView status;

    @Override protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        int pad = (int) (20 * getResources().getDisplayMetrics().density);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(pad, pad, pad, pad);

        TextView title = new TextView(this);
        title.setText("HID 光标（隐藏 Feature Report 通道）");
        title.setTextSize(20);
        box.addView(title);

        status = new TextView(this);
        status.setTextSize(16);
        box.addView(status);

        Button overlay = new Button(this);
        overlay.setText("1. 授予悬浮窗权限");
        overlay.setOnClickListener(v -> startActivity(new Intent(Settings.ACTION_MANAGE_OVERLAY_PERMISSION,
                Uri.parse("package:" + getPackageName()))));
        box.addView(overlay);

        Button start = new Button(this);
        start.setText("2. 启动光标服务");
        start.setOnClickListener(v -> {
            if (!Settings.canDrawOverlays(this)) { status.setText("悬浮窗权限还没授。"); return; }
            startForegroundService(new Intent(this, CursorService.class));
            status.setText("已启动：插上板子后首次会弹 USB 授权，请选「确定」。");
        });
        box.addView(start);

        Button stop = new Button(this);
        stop.setText("停止光标服务");
        stop.setOnClickListener(v -> stopService(new Intent(this, CursorService.class)));
        box.addView(stop);

        setContentView(box);
        if (Build.VERSION.SDK_INT >= 33
                && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, 1);
        }
    }

    @Override protected void onResume() {
        super.onResume();
        if (status == null) return;
        StringBuilder s = new StringBuilder();
        s.append(Settings.canDrawOverlays(this) ? "悬浮窗权限：已授权。" : "悬浮窗权限：未授权 → 点「1」去开。");
        s.append("\n用法：启动后按呼出键（默认 ` 或你设的键）显示箭头；光标位置/点击由板端决定。");
        try {
            android.hardware.usb.UsbManager um = (android.hardware.usb.UsbManager) getSystemService(USB_SERVICE);
            android.hardware.usb.UsbDevice found = null;
            for (android.hardware.usb.UsbDevice d : um.getDeviceList().values())
                if (d.getVendorId() == 0x222A && d.getProductId() == 0x0001) found = d;
            if (found == null) s.append("\nUSB：没看到 222A:0001 设备（板子插好了吗？只有 1 个 HID 接口的 stealth 固件才对）");
            else s.append("\nUSB：看到 ").append(found.getDeviceName())
                    .append(um.hasPermission(found) ? "（已授权）" : "（未授权，启动服务后会弹系统授权窗）");
        } catch (Throwable t) { s.append("\nUSB 查询失败：").append(t); }
        status.setText(s.toString());
    }
}
