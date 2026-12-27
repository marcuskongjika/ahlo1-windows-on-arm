package org.ahlo.reboot;

import android.app.PendingIntent;
import android.content.Intent;
import android.os.Build;
import android.service.quicksettings.TileService;

/** Quick Settings tile. Only opens the app, so a wrong tap can't restart the phone. */
public class Tile extends TileService {
    @Override public void onStartListening() {
        getQsTile().setState(android.service.quicksettings.Tile.STATE_INACTIVE);
        getQsTile().updateTile();
    }

    @Override public void onClick() {
        Intent i = new Intent(this, Main.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        if (Build.VERSION.SDK_INT >= 34) {
            startActivityAndCollapse(PendingIntent.getActivity(this, 0, i, PendingIntent.FLAG_IMMUTABLE));
        } else {
            startActivityAndCollapse(i);
        }
    }
}
