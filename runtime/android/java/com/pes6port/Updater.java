/* PES6PORT — "Actualizar" (main menu).
 *
 * Asks GitHub for the latest published release, compares its version with the
 * installed one and, when it is newer, the menu offers to open the APK's download in the
 * browser. Android itself asks before installing; nothing is installed here.
 */
package com.pes6port;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;

public final class Updater {
    private static final String REPO = "Yotakon/PES6-RECOMP-PSP";
    private static volatile boolean busy;
    private static volatile String answer;      /* for the menu: kind, title, notes */
    private static volatile String link;

    private static String say(String en, String es) {
        return "es".equals(java.util.Locale.getDefault().getLanguage()) ? es : en;
    }

    /* `beta`: the newest of all releases, pre-releases included; else the newest stable one. */
    public static void check(final Activity activity, final boolean beta) {
        answer = null;
        if (busy) return;
        busy = true;
        new Thread(() -> {
            try {
                final String mine = activity.getPackageManager().getPackageInfo(activity.getPackageName(), 0).versionName;
                final String api = "https://api.github.com/repos/" + REPO + "/releases";
                final JSONObject r = beta ? newest(new JSONArray(get(api + "?per_page=30")))
                                          : new JSONObject(get(api + "/latest"));
                final String latest = r.getString("tag_name").replaceFirst("^v", "");
                if (compare(latest, mine) <= 0) {
                    tell(say("You have the latest version (", "Tienes la última versión (") + mine + ").", null, null);
                    return;
                }
                String url = r.getString("html_url");
                final JSONArray assets = r.getJSONArray("assets");
                for (int i = 0; i < assets.length(); i++) {
                    final JSONObject a = assets.getJSONObject(i);
                    if (a.getString("name").endsWith(".apk")) { url = a.getString("browser_download_url"); break; }
                }
                final String what = r.optBoolean("prerelease") ? say("New beta ", "Nueva beta ")
                                                               : say("New version ", "Nueva versión ");
                tell(what + latest + say(" (you have ", " (tienes ") + mine + ")", changes(r.optString("body", "")), url);
            } catch (Exception e) {
                android.util.Log.w("pes6", "update check", e);
                tell(say("Could not check. Is there internet?", "No se pudo comprobar. ¿Hay internet?"), null, null);
            } finally {
                busy = false;
            }
        }).start();
    }

    private static JSONObject newest(JSONArray all) throws Exception {
        JSONObject best = null;
        String top = null;
        for (int i = 0; i < all.length(); i++) {
            final JSONObject r = all.getJSONObject(i);
            final String v = r.getString("tag_name").replaceFirst("^v", "");
            if (r.optBoolean("draft") || !v.matches("\\d+(\\.\\d+)*(-beta)?")) continue;
            if (top == null || compare(v, top) > 0) { best = r; top = v; }
        }
        if (best == null) throw new Exception("no releases");
        return best;
    }

    /* The release's notes for the player: its changes, one "- " item each, without headings, build
     * details, the developer's lower-case area prefixes ("ge: ") or the tools' lines. */
    static String changes(String body) {
        final StringBuilder out = new StringBuilder();
        for (String line : body.split("\r?\n")) {
            if (line.startsWith("---")) break;
            if (!line.startsWith("- ")) continue;
            String t = line.substring(2).trim();
            if (t.startsWith("Herramienta:") || t.startsWith("tools/")) continue;
            t = t.replaceFirst("^[a-z][a-z0-9_./]{0,14}: ", "");
            if (t.isEmpty()) continue;
            if (out.length() > 0) out.append('\n');
            out.append("- ").append(Character.toUpperCase(t.charAt(0))).append(t.substring(1));
        }
        return out.toString();
    }

    private static String baseVersion(String v) {
        return v.replaceFirst("-(alfa|alpha|beta)$", "");
    }

    /* alfa < beta < estable; las alfas son pruebas manuales, beta/estable las publicadas. */
    private static int channelRank(String v) {
        if (v.endsWith("-alfa") || v.endsWith("-alpha")) return 0;
        if (v.endsWith("-beta")) return 1;
        return 2;
    }

    /* "1.0.10" is newer than "1.0.9": number by number, then channel (alfa < beta < estable). */
    static int compare(String a, String b) {
        final String[] x = baseVersion(a).split("\\."), y = baseVersion(b).split("\\.");
        for (int i = 0; i < Math.max(x.length, y.length); i++) {
            final int m = i < x.length ? Integer.parseInt(x[i].trim()) : 0;
            final int n = i < y.length ? Integer.parseInt(y[i].trim()) : 0;
            if (m != n) return m < n ? -1 : 1;
        }
        final int ra = channelRank(a), rb = channelRank(b);
        return ra == rb ? 0 : ra < rb ? -1 : 1;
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

    private static void tell(String title, String notes, String url) {
        link = url;
        answer = (url == null ? "0" : "1") + '\u0001' + title + '\u0001' + (notes == null ? "" : notes);
    }

    /* The menu asks once a frame while it waits (main.c). */
    public static String take() {
        final String a = answer;
        answer = null;
        return a;
    }

    public static boolean download(Activity activity) {
        try {
            activity.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(link)));
            return true;
        } catch (Exception e) {
            android.util.Log.w("pes6", "update download", e);
            return false;
        }
    }
}
