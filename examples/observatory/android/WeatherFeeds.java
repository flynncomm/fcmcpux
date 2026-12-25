package com.flynncomm.fcmcpux.observatory;

import android.os.SystemClock;
import android.util.Log;
import java.io.BufferedInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.URL;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.util.Arrays;
import java.util.concurrent.ConcurrentLinkedQueue;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.GZIPInputStream;
import javax.net.ssl.HttpsURLConnection;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** NOAA downloads for standalone rendering. Only the UI thread calls native code. */
final class WeatherFeeds {
    private static final String SWPC = "https://services.swpc.noaa.gov/";
    private static final String[] URLS = {
        SWPC + "json/ovation_aurora_latest.json",
        SWPC + "text/drap_global_frequencies.txt",
        "https://aviationweather.gov/data/cache/metars.cache.csv.gz",
        SWPC + "json/planetary_k_index_1m.json",
        SWPC + "products/noaa-scales.json",
        SWPC + "json/goes/primary/xrays-6-hour.json"
    };
    private static final int[] PERIOD = {300,120,300,120,120,120};
    private final long[] due = new long[URLS.length];
    private final ExecutorService pool = Executors.newFixedThreadPool(3);
    final ConcurrentLinkedQueue<Result> ready = new ConcurrentLinkedQueue<>();
    int failed;

    static final class Result {
        final int kind;
        final byte[] packet;
        Result(int k, byte[] data) { kind = k; packet = data; }
    }

    void request(int mask) {
        long now = SystemClock.elapsedRealtime();
        for (int i=0; i<due.length; ++i) {
            if ((mask & (1<<i)) == 0 || now < due[i]) continue;
            due[i] = Long.MAX_VALUE;
            final int kind = i;
            pool.execute(() -> {
                byte[] packet = null;
                try {
                    packet = decode(kind, fetch(URLS[kind]));
                } catch (IOException | JSONException | RuntimeException e) {
                    Log.w("Observatory", "Weather product " + kind + ": " + e);
                }
                ready.add(new Result(kind, packet));
            });
        }
    }

    void complete(int kind, boolean ok) {
        if (ok) failed &= ~(1<<kind);
        else failed |= 1<<kind;
        due[kind] = SystemClock.elapsedRealtime() + (ok ? PERIOD[kind] : 60)*1000L;
    }

    void close() { pool.shutdownNow(); }

    private static String fetch(String url) throws IOException {
        HttpsURLConnection c = (HttpsURLConnection)new URL(url).openConnection();
        c.setConnectTimeout(10000);
        c.setReadTimeout(10000);
        c.setUseCaches(false);
        c.setInstanceFollowRedirects(false);
        c.setRequestProperty("User-Agent", "FCMCPUx-Observatory/0.3 (flynncomm.com)");
        try {
            if (c.getResponseCode() != 200) throw new IOException("HTTP " + c.getResponseCode());
            try (BufferedInputStream stream = new BufferedInputStream(c.getInputStream())) {
                stream.mark(2);
                boolean gzip = stream.read() == 31 && stream.read() == 139;
                stream.reset();
                try (InputStream in = gzip ? new GZIPInputStream(stream) : stream) {
                    ByteArrayOutputStream bytes = new ByteArrayOutputStream();
                    byte[] block = new byte[16384];
                    int n;
                    while ((n = in.read(block)) != -1) {
                        if (bytes.size()+n > 2000000) throw new IOException("Oversize NOAA product");
                        bytes.write(block,0,n);
                    }
                    return bytes.toString("UTF-8");
                }
            }
        } finally {
            c.disconnect();
        }
    }

    private static int minute(String value) {
        String text = value.replace(' ', 'T');
        if (text.endsWith("Z")) text = text.substring(0,text.length()-1);
        return Math.toIntExact(LocalDateTime.parse(text).toEpochSecond(ZoneOffset.UTC)/60);
    }

    // The canonical formats and the final integrity checks live in weather.h.
    static byte[] decode(int kind, String text) throws JSONException, IOException {
        ByteBuffer out = ByteBuffer.allocate(5 + 8192*16);
        out.put((byte)kind).putInt(0);
        int at;
        switch (kind) {
        case 0:
            JSONObject ovation = new JSONObject(text);
            at = minute(ovation.getString("Observation Time"));
            out.putInt(minute(ovation.getString("Forecast Time")));
            JSONArray points = ovation.getJSONArray("coordinates");
            byte[] oval = new byte[360*181];
            if (points.length()!=oval.length) throw new IOException("Incomplete OVATION grid");
            Arrays.fill(oval,(byte)-1);
            for (int i=0; i<points.length(); ++i) {
                JSONArray point = points.getJSONArray(i);
                int x = point.getInt(0), y = point.getInt(1), v = point.getInt(2);
                int k = (90-y)*360+x;
                if (x<0 || x>=360 || y < -90 || y>90 || v<0 || v>100 || oval[k]!=-1)
                    throw new IOException("Invalid OVATION cell");
                oval[k] = (byte)v;
            }
            out.put(oval);
            break;
        case 1:
            Matcher stamp = Pattern.compile("Product Valid At\\s*:\\s*([0-9-]+ [0-9:]+) UTC").matcher(text);
            if (!stamp.find()) throw new IOException("Missing D-RAP time");
            at = minute(stamp.group(1));
            int row = -1;
            for (String line : text.split("\n")) {
                if (line.startsWith("#") || line.startsWith("--") || line.trim().isEmpty()) continue;
                String[] cells = line.trim().split("\\s+");
                if (row < 0) {
                    if (cells.length!=90) throw new IOException("D-RAP width");
                    for (int i=0; i<90; ++i)
                        if (Integer.parseInt(cells[i])!=4*i-178) throw new IOException("D-RAP longitude");
                } else {
                    if (cells.length!=92 || !cells[1].equals("|") || Integer.parseInt(cells[0])!=89-2*row)
                        throw new IOException("D-RAP row");
                    for (int i=2; i<92; ++i) {
                        double v = Double.parseDouble(cells[i]);
                        if (!(v>=0 && v<=100)) throw new IOException("D-RAP frequency");
                        out.putShort((short)Math.round(v*10));
                    }
                }
                ++row;
            }
            if (row!=90) throw new IOException("D-RAP height");
            break;
        case 2:
            at = surface(text,out);
            break;
        case 3:
        case 5:
            boolean xray = kind==5;
            JSONArray samples = new JSONArray(text);
            int[] history = new int[360];
            int missing = xray ? 0 : 255;
            Arrays.fill(history,missing);
            at = 0;
            for (int i=0; i<samples.length(); ++i) {
                JSONObject sample = samples.getJSONObject(i);
                if (xray && (!"0.1-0.8nm".equals(sample.getString("energy")) ||
                        sample.optBoolean("electron_contaminaton") ||
                        sample.optBoolean("electron_contamination"))) continue;
                double v = sample.optDouble(xray ? "flux" : "estimated_kp");
                if (!(xray ? v>=1e-9 && v<=1 : v>=0 && v<=9)) continue;
                int t = minute(sample.getString("time_tag"));
                if (t>at) {
                    int shift = Math.min(360,t-at);
                    System.arraycopy(history,shift,history,0,360-shift);
                    Arrays.fill(history,360-shift,360,missing);
                    at = t;
                }
                if (t>at-360) history[359+t-at] = (int)Math.round(v*(xray ? 1e9 : 3));
            }
            for (int n : history) {
                if (xray) out.putInt(n);
                else out.put((byte)n);
            }
            break;
        case 4:
            JSONObject current = new JSONObject(text).getJSONObject("0");
            at = minute(current.getString("DateStamp")+"T"+current.getString("TimeStamp"));
            for (String key : new String[]{"G","S","R"}) {
                String level = current.getJSONObject(key).getString("Scale");
                if (!level.matches("[0-5]")) throw new IOException("NOAA scale");
                out.put((byte)Integer.parseInt(level));
            }
            break;
        default:
            throw new IOException("Unknown product");
        }
        out.putInt(1,at);
        return Arrays.copyOf(out.array(),out.position());
    }

    private static int condition(String wx) {
        if (wx.contains("TS")) return 3;
        if (wx.contains("SN") || wx.contains("SG") || wx.contains("PL") || wx.contains("IC") ||
                wx.contains("FZRA") || wx.contains("FZDZ")) return 2;
        if (wx.contains("RA") || wx.contains("DZ")) return 1;
        return wx.contains("FG") || wx.contains("BR") ? 4 : 0;
    }

    private static byte reading(String text, int offset) {
        if (text.isEmpty()) return -1;
        double v = Double.parseDouble(text);
        long n = Math.round(v)+offset;
        return Double.isFinite(v) && n>=0 && n<255 ? (byte)n : -1;
    }

    private static int surface(String text, ByteBuffer out) throws IOException {
        String[] rows = text.split("\n");
        String[] fields = rows[0].trim().split(",");
        if (fields.length<22 || !fields[1].equals("station_id") || !fields[2].equals("observation_time")
                || !fields[3].equals("latitude") || !fields[4].equals("longitude")
                || !fields[5].equals("temp_c") || !fields[8].equals("wind_speed_kt")
                || !fields[9].equals("wind_gust_kt") || !fields[21].equals("wx_string"))
            throw new IOException("Unknown METAR columns");
        int latest = 0;
        for (int i=1; i<rows.length; ++i) {
            // Only raw_text (the first column) can contain quoted commas.
            String[] f = rows[i].split(",",-1);
            int j = f.length-fields.length;
            if (j<0 || !f[j+1].matches("[A-Z0-9]{4}")) continue;
            try {
                int at = minute(f[j+2]);
                double lat = Double.parseDouble(f[j+3]), lon = Double.parseDouble(f[j+4]);
                if (!(lat>=-90 && lat<=90 && lon>=-180 && lon<=180)) continue;
                if (f[j+5].isEmpty() && f[j+8].isEmpty() && f[j+21].isEmpty()) continue;
                byte temp = reading(f[j+5],100), wind = reading(f[j+8],0), gust = reading(f[j+9],0);
                out.put(f[j+1].getBytes(StandardCharsets.US_ASCII)).putInt(at);
                out.putShort((short)(Math.round(lat*100)+9000)).putShort((short)(Math.round(lon*100)+18000));
                out.put(temp).put(wind).put(gust).put((byte)condition(f[j+21]));
                latest = Math.max(at,latest);
            } catch (NumberFormatException | java.time.DateTimeException missing) {
                // Skip individual stations with incomplete metadata.
            }
        }
        return latest;
    }
}
