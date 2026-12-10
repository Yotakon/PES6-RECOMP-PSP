/* PES6PORT — "Buscar actualizaciones" (menu, Datos).
 *
 * Asks GitHub for the latest published release, compares its version with the
 * installed one and, when it is newer, offers to open the APK's download in the
 * browser. Android itself asks before installing; nothing is installed here.
 */
package com.pes6port;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.net.Uri;
import android.widget.Toast;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;

public final class Updater {
    private static final String REPO = "Yotakon/PES6-RECOMP-PSP";
    private static volatile boolean busy;

    private static String say(String en, String es) {
        return "es".equals(java.util.Locale.getDefault().getLanguage()) ? es : en;
    }

    public static void check(final Activity activity) {
        if (busy) return;
        busy = true;
        toast(activity, say("Looking for updates...", "Buscando actualizaciones..."));
        new Thread(() -> {
            try {
                final String mine = activity.getPackageManager().getPackageInfo(activity.getPackageName(), 0).versionName;
                final JSONObject r = new JSONObject(get("https://api.github.com/repos/" + REPO + "/releases/latest"));
                final String latest = r.getString("tag_name").replaceFirst("^v", "");
                if (compare(latest, mine) <= 0) {
                    show(activity, say("You have the latest version (", "Tienes la última versión (") + mine + ").", null, null);
                    return;
                }
                String url = r.getString("html_url");
                final JSONArray assets = r.getJSONArray("assets");
                for (int i = 0; i < assets.length(); i++) {
                    final JSONObject a = assets.getJSONObject(i);
                    if (a.getString("name").endsWith(".apk")) { url = a.getString("browser_download_url"); break; }
                }
                String notes = r.optString("body", "");
                final int rule = notes.indexOf("\n---");         /* below it: build details */
                if (rule >= 0) notes = notes.substring(0, rule);
                notes = notes.replace("## ", "").trim();
                show(activity, say("New version ", "Nueva versión ") + latest + say(" (you have ", " (tienes ") + mine + ")", notes, url);
            } catch (Exception e) {
                android.util.Log.w("pes6", "update check", e);
                show(activity, say("Could not check. Is there internet?", "No se pudo comprobar. ¿Hay internet?"), null, null);
            } finally {
                busy = false;
            }
        }).start();
    }

    /* "1.0.10" is newer than "1.0.9": number by number. */
    static int compare(String a, String b) {
        final String[] x = a.split("\\."), y = b.split("\\.");
        for (int i = 0; i < Math.max(x.length, y.length); i++) {
            final int m = i < x.length ? Integer.parseInt(x[i].trim()) : 0;
            final int n = i < y.length ? Integer.parseInt(y[i].trim()) : 0;
            if (m != n) return m < n ? -1 : 1;
        }
        return 0;
    }

    private static String get(String address) throws Exception {
        final HttpURLConnection c = (HttpURLConnection) new URL(address).openConnection();
        c.setConnectTimeout(8000);
        c.setReadTimeout(8000);
        c.setRequestProperty("User-Agent", "PES6-Recomp");
        c.setRequestProperty("Accept", "application/vnd.github+json");
        try (InputStream in = c.getInputStream()) {
            final ByteArrayOutputStream out = new ByteArrayOutputStream();
            final byte[] buf = new byte[8192];
            for (int n; (n = in.read(buf)) > 0; ) out.write(buf, 0, n);
            return out.toString("UTF-8");
        } finally {
            c.disconnect();
        }
    }

    private static void toast(final Activity activity, final String text) {
        activity.runOnUiThread(() -> Toast.makeText(activity, text, Toast.LENGTH_SHORT).show());
    }

    private static void show(final Activity activity, final String title, final String notes, final String url) {
        activity.runOnUiThread(() -> {
            if (activity.isFinishing()) return;
            final AlertDialog.Builder d = new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                    .setTitle(title);
            if (notes != null && !notes.isEmpty()) d.setMessage(notes);
            if (url == null) {
                d.setPositiveButton(android.R.string.ok, null);
            } else {
                d.setPositiveButton(say("Download", "Descargar"), (dialog, which) -> {
                    try {
                        activity.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
                    } catch (Exception e) {
                        toast(activity, say("No browser to download with.", "No hay navegador para descargar."));
                    }
                });
                d.setNegativeButton(android.R.string.cancel, null);
            }
            d.show();
        });
    }
}
