package org.ahlo.reboot;

import android.app.Activity;
import android.os.Bundle;
import android.view.Gravity;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.io.*;

/** One button: borrows the recovery partition and restarts into Windows. The work is in assets/win.sh. */
public class Main extends Activity {
    private static final String HASH = "af1f93fc190a9b79ae4ed8ea0212c65f31d0a2e670fb55ecb4b565c37fdc2791";
    private TextView text;
    private Button go, back;
    private boolean busy;

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        int pad = (int) (24 * getResources().getDisplayMetrics().density);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setGravity(Gravity.CENTER);
        box.setPadding(pad, pad, pad, pad);
        go = new Button(this);
        go.setText("Reboot to Windows");
        go.setTextSize(22);
        go.setOnClickListener(v -> run("go"));
        text = new TextView(this);
        text.setTextSize(16);
        text.setPadding(0, pad, 0, pad);
        text.setText("Unplug the charger first. You can plug it in again once Windows is up.");
        back = new Button(this);
        back.setText("Put Android's recovery back");
        back.setOnClickListener(v -> run("restore"));
        box.addView(go, new LinearLayout.LayoutParams(-1, 3 * pad));
        box.addView(text);
        box.addView(back, new LinearLayout.LayoutParams(-1, -2));
        setContentView(box);
    }

    private void run(String what) {
        if (busy) return;
        busy = true;
        go.setEnabled(false);
        back.setEnabled(false);
        text.setText("Working. Don't turn the phone off...");
        new Thread(() -> {
            String out;
            try {
                File script = unpack("win.sh"), image = unpack("uefi.img");
                Process p = new ProcessBuilder("su", "-c", "sh " + script + " " + what + " " + image + " " + HASH).redirectErrorStream(true).start();
                p.getOutputStream().close();
                out = new String(read(p.getInputStream()), "UTF-8").trim();
                int code = p.waitFor();
                if (out.isEmpty()) out = code == 0 ? "Done" : "No root. Allow this app in Magisk under Superuser.";
            } catch (Exception e) {
                out = "Could not get root: " + e.getMessage();
            }
            String show = out;
            runOnUiThread(() -> {
                text.setText(show);
                busy = false;
                go.setEnabled(true);
                back.setEnabled(true);
            });
        }).start();
    }

    private File unpack(String name) throws IOException {
        File f = new File(getFilesDir(), name);
        try (InputStream in = getAssets().open(name); FileOutputStream o = new FileOutputStream(f)) {
            byte[] b = new byte[65536];
            for (int n; (n = in.read(b)) > 0; ) o.write(b, 0, n);
            o.getFD().sync();
        }
        return f;
    }

    private static byte[] read(InputStream in) throws IOException {
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        byte[] b = new byte[4096];
        for (int n; (n = in.read(b)) > 0; ) o.write(b, 0, n);
        return o.toByteArray();
    }
}
