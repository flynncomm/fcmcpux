package com.flynncomm.fcmcpux.observatory;

import android.os.SystemClock;
import android.util.Log;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.URL;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.util.Arrays;
import java.util.List;
import java.util.TreeMap;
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

/** Observatory downloads. Only the UI thread calls native code. */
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
    static final int[] NORAD = {25544,39084,49260,20580,43013,44506,51850,60133,36516};
    static final int GP = URLS.length;
    static final int WIND = GP+NORAD.length, IMF = WIND+1, FLARES = IMF+1;
    static final int SPECTRUM = FLARES+1, BURST = SPECTRUM+1;
    static final int LAUNCHES = BURST+1, DSN = LAUNCHES+1, FLEET = DSN+1, BOOSTER = FLEET+1;
    static final int ORBIT_MASK = ((1<<NORAD.length)-1)<<GP;
    private static final String[] SCOPE = {
        SWPC + "json/rtsw/rtsw_wind_1m.json",
        SWPC + "json/rtsw/rtsw_mag_1m.json",
        SWPC + "json/goes/primary/xray-flares-7-day.json"
    };
    private static final int REFRESH = 6*3600;
    private final long[] due = new long[BOOSTER+1];
    Path cache;
    private final ExecutorService pool = Executors.newFixedThreadPool(3);
    private final MissionFeeds.Ranges ranges = new MissionFeeds.Ranges(pool);
    private final Runnable wake;
    final ConcurrentLinkedQueue<Result> ready = new ConcurrentLinkedQueue<>();
    int failed;
    boolean launchLimited;

    WeatherFeeds(Runnable wake) { this.wake = wake; }

    static final class Result {
        final int kind;
        final byte[] packet;
        final long finished;
        final boolean failed;
        final LaunchSchedule schedule;
        Result(int k, byte[] data, long when) { this(k, data, when, false); }
        Result(int k, byte[] data, long when, boolean error) {
            kind = k; packet = data; finished = when; failed = error; schedule = null;
        }
        Result(LaunchSchedule launch, long when) {
            kind = LAUNCHES; packet = launch.packet; finished = when; failed = launch.failed; schedule = launch;
        }
    }

    // A product is either scheduled, in flight, or awaiting UI-thread validation.
    int begin(int mask, long now) {
        int start = 0;
        for (int i=0; i<due.length; ++i) {
            if ((mask & (1<<i)) == 0 || now < due[i]) continue;
            due[i] = Long.MAX_VALUE;
            start |= 1<<i;
        }
        return start;
    }

    void request(int mask) {
        boolean firstLaunch = due[LAUNCHES]==0;
        int start = begin(mask, SystemClock.elapsedRealtime());
        for (int i=0; i<due.length; ++i) {
            if ((start & (1<<i)) == 0) continue;
            final int kind = i;
            pool.execute(() -> {
                byte[] packet = null;
                try {
                    if (kind==LAUNCHES) {
                        LaunchSchedule launch = LaunchSchedule.load(cache,firstLaunch,WeatherFeeds::fetch,
                                                                    System::currentTimeMillis);
                        if (launch.error!=null) Log.w("Observatory", "Product launches: "+launch.error);
                        ready.add(new Result(launch,SystemClock.elapsedRealtime()));
                        wake.run();
                        return;
                    }
                    if ((kind >= GP && kind < WIND) || kind==FLEET) {
                        ready.add(orbit(kind));
                        wake.run();
                        return;
                    }
                    if (kind==SPECTRUM || kind==BURST) {
                        packet = Callisto.fetch(kind, System.currentTimeMillis()/1000);
                    } else if (kind==DSN || kind==BOOSTER) {
                        long ms = System.currentTimeMillis();
                        String url = kind==DSN ? MissionFeeds.NETWORK+(ms/5000*5000) : MissionFeeds.IRIDIUM;
                        packet = MissionFeeds.decode(kind,fetch(url,kind==DSN ? 65536 : 500000),
                                                     (int)(ms/60000),ranges);
                    } else {
                        String url = kind>=WIND ? SCOPE[kind-WIND] : URLS[kind];
                        String text = fetch(url, kind==WIND || kind==IMF ? 6000000 : 2000000);
                        packet = decode(kind, text, (int)(System.currentTimeMillis()/60000));
                    }
                } catch (IOException | JSONException | RuntimeException e) {
                    Log.w("Observatory", "Product " + kind + ": " + e);
                }
                ready.add(new Result(kind, packet, SystemClock.elapsedRealtime()));
                wake.run();
            });
        }
    }

    void complete(Result result, boolean ok) {
        int kind = result.kind;
        if (ok && !result.failed) failed &= ~(1<<kind);
        else failed |= 1<<kind;
        if (kind==LAUNCHES) {
            launchLimited = result.schedule!=null && result.schedule.limited;
            due[kind] = result.finished + (result.schedule==null ? LaunchSchedule.RETRY : result.schedule.delay);
            return;
        }
        int period = kind<GP ? PERIOD[kind] : kind<WIND || kind==FLEET ? REFRESH :
                kind==SPECTRUM ? 900 : kind==DSN ? 5 : 120;
        due[kind] = ok && (kind==BURST || kind==BOOSTER) ? Long.MAX_VALUE :
                result.finished + (ok || (kind>=GP && kind<WIND) || kind==FLEET ? period : 60)*1000L;
    }

    // The countdown uses the same monotonic deadline as begin(), even if
    // the phone sleeps or the user changes the wall clock while waiting.
    int launchRetry(long now) {
        if ((failed & (1<<LAUNCHES))==0) return 0;
        long next = due[LAUNCHES];
        if (next==Long.MAX_VALUE || next<=now) return -1;
        return (int)((next-now+999)/1000);
    }

    static Result cachedOrbit(int kind, byte[] saved, long last, long downloaded, long now, long elapsed) {
        if (last<=0 || last>now || now-last>=REFRESH*1000L) return null;
        // Translate the original attempt into the elapsed clock used by complete().
        return new Result(kind, saved, elapsed-(now-last), saved==null || downloaded<last);
    }

    // Only request the selected object, and throttle attempts across app restarts.
    // A failed refresh leaves the previous validated JSON available offline.
    Result orbit(int kind) throws IOException {
        boolean single = kind>=GP && kind<WIND;
        String name = single ? Integer.toString(NORAD[kind-GP]) : "fleet";
        int limit = single ? 16384 : 2000000;
        Path path = cache.resolve(name+".json"), attempt = cache.resolve(name+".attempt");
        long now = System.currentTimeMillis();
        byte[] saved = null;
        try {
            if (Files.exists(path) && Files.size(path)<=limit) {
                saved = decode(kind, new String(Files.readAllBytes(path), StandardCharsets.UTF_8),
                               (int)(path.toFile().lastModified()/60000));
                if (ByteBuffer.wrap(saved).getInt(1)>now/60000+5) saved = null;
            }
        } catch (IOException | JSONException | RuntimeException ignored) {
            saved = null;
        }
        long last = attempt.toFile().lastModified();
        Result cached = cachedOrbit(kind,saved,last,path.toFile().lastModified(),now,SystemClock.elapsedRealtime());
        if (cached!=null) return cached;
        try {
            Files.write(attempt, new byte[0]);
            String url = single ? "https://celestrak.org/NORAD/elements/gp.php?CATNR="+name+"&FORMAT=JSON" :
                    MissionFeeds.RECENT;
            String text = fetch(url,limit);
            byte[] packet = decode(kind, text);
            ByteBuffer b = ByteBuffer.wrap(packet);
            if (b.getInt(1)>now/60000+5 ||
                    (single && saved!=null && b.getDouble(9)<ByteBuffer.wrap(saved).getDouble(9)))
                throw new IOException("Regressed or future orbit epoch");
            Path tmp = cache.resolve(name+".new");
            Files.write(tmp, text.getBytes(StandardCharsets.UTF_8));
            Files.move(tmp, path, StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
            return new Result(kind, packet, SystemClock.elapsedRealtime());
        } catch (IOException | JSONException | RuntimeException e) {
            Log.w("Observatory", "Product "+name+": "+e);
            return new Result(kind, saved, SystemClock.elapsedRealtime(), true);
        }
    }

    void close() { pool.shutdownNow(); }

    static String fetch(String url, int limit) throws IOException {
        return new String(fetchBytes(url, limit), StandardCharsets.UTF_8);
    }

    private static byte[] bounded(InputStream in, int limit) throws IOException {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        byte[] block = new byte[16384];
        int n;
        while ((n=in.read(block))!=-1) {
            if (bytes.size()+n>limit) throw new IOException("Oversize response");
            bytes.write(block,0,n);
        }
        return bytes.toByteArray();
    }

    static byte[] product(InputStream in, int limit) throws IOException {
        // Apply the limit to the archive member as well as the expanded FITS.
        byte[] data = bounded(in,limit);
        if (data.length<2 || data[0]!=31 || (data[1]&255)!=139) return data;
        try (InputStream gzip = new GZIPInputStream(new ByteArrayInputStream(data))) {
            return bounded(gzip,limit);
        }
    }

    static void checkStatus(String url, int status, String retryAfter) throws IOException {
        if (status==429 && url.startsWith(MissionFeeds.LIBRARY)) throw new LaunchSchedule.RateLimit(retryAfter);
        if (status!=200) throw new IOException("HTTP " + status);
    }

    static byte[] fetchBytes(String url, int limit) throws IOException {
        HttpsURLConnection c = (HttpsURLConnection)new URL(url).openConnection();
        c.setConnectTimeout(10000);
        c.setReadTimeout(url.startsWith(MissionFeeds.LIBRARY) ? 45000 : 10000);
        c.setUseCaches(false);
        c.setInstanceFollowRedirects(false);
        c.setRequestProperty("Cache-Control", "no-store");
        c.setRequestProperty("User-Agent", "FCMCPUx-Observatory/0.3.2 (https://github.com/flynncomm-llc/fcmcpux)");
        try {
            checkStatus(url,c.getResponseCode(),c.getHeaderField("Retry-After"));
            try (InputStream stream = c.getInputStream()) {
                return product(stream,limit);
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
        return decode(kind, text, (int)(System.currentTimeMillis()/60000));
    }

    static byte[] decode(int kind, String text, int now) throws JSONException, IOException {
        if (kind>=LAUNCHES) return MissionFeeds.decode(kind,text,now,null);
        if (kind>=GP && kind<WIND) {
            JSONArray list = new JSONArray(text);
            if (list.length()!=1) throw new IOException("Expected one satellite");
            return elements(kind,NORAD[kind-GP],list.getJSONObject(0));
        }
        ByteBuffer out = ByteBuffer.allocate(5 + 8192*16);
        out.put((byte)kind).putInt(0);
        int at;
        switch (kind) {
        case 0:
            JSONObject ovation = new JSONObject(text);
            at = minute(ovation.getString("Observation Time"));
            int forecast = minute(ovation.getString("Forecast Time"));
            if (forecast < at || forecast > at + 180) throw new IOException("Invalid OVATION time");
            out.putInt(forecast);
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
                        contaminated(sample, "electron_contaminaton") ||
                        contaminated(sample, "electron_contamination"))) continue;
                Object value = sample.opt(xray ? "flux" : "estimated_kp");
                if (!(value instanceof Number)) continue;
                double v = ((Number)value).doubleValue();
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
            if (kind==WIND || kind==IMF) at = solarWind(kind, text, out);
            else if (kind==FLARES) {
                flares(text, now, out);
                at = now;
            } else throw new IOException("Unknown product");
        }
        if (at <= 0) throw new IOException("No valid NOAA readings");
        out.putInt(1,at);
        return Arrays.copyOf(out.array(),out.position());
    }

    // SWPC has used both spellings. A present flag must explicitly be false.
    private static boolean contaminated(JSONObject row, String key) {
        return row.has(key) && !Boolean.FALSE.equals(row.opt(key));
    }

    private static int solarWind(int kind, String text, ByteBuffer out) throws JSONException, IOException {
        JSONArray rows = new JSONArray(text);
        TreeMap<Integer,Integer> series = new TreeMap<>();
        for (int i=0; i<rows.length(); ++i) {
            JSONObject row = rows.getJSONObject(i);
            if (!Boolean.TRUE.equals(row.opt("active")) || !(row.opt("overall_quality") instanceof Number)
                    || row.getDouble("overall_quality")!=0) continue;
            Object value = row.opt(kind==WIND ? "proton_speed" : "bz_gsm");
            if (!(value instanceof Number)) continue;
            double v = ((Number)value).doubleValue();
            int sample;
            if (kind==WIND && v>=.1 && v<=4000) sample = (int)Math.floor(v*10+.5);
            else if (kind==IMF && v>=-300 && v<=300) sample = (int)Math.floor(v*100+.5)+30000;
            else continue;
            series.put(minute(row.getString("time_tag")), sample);
        }
        if (series.isEmpty()) throw new IOException("No valid primary solar wind data");
        int at = series.lastKey();
        for (int i=0; i<360; ++i) out.putShort(series.getOrDefault(at-359+i,65535).shortValue());
        return at;
    }

    private static void flares(String text, int now, ByteBuffer out) throws JSONException, IOException {
        JSONArray rows = new JSONArray(text);
        Pattern level = Pattern.compile("([ABCMX])([0-9]{1,3})\\.([0-9])");
        TreeMap<Integer,String> peaks = new TreeMap<>();
        for (int i=0; i<rows.length(); ++i) {
            JSONObject row = rows.getJSONObject(i);
            if (row.get("max_time")==JSONObject.NULL && row.get("max_class")==JSONObject.NULL) continue;
            int t = minute(row.getString("max_time"));
            String value = row.getString("max_class");
            if (!level.matcher(value).matches() || t<=0 || t>now+5)
                throw new IOException("Invalid GOES flare peak");
            peaks.put(t,value);
        }
        while (peaks.size()>256) peaks.pollFirstEntry();
        for (int t : peaks.keySet()) {
            String value = peaks.get(t);
            int tenths = Integer.parseInt(value.substring(1).replace(".",""));
            out.putInt(t).put((byte)value.charAt(0)).putShort((short)tenths);
        }
    }

    static byte[] elements(int kind, int catalog, JSONObject item) throws JSONException, IOException {
        if (!(item.get("NORAD_CAT_ID") instanceof Number) || item.getDouble("NORAD_CAT_ID")!=catalog ||
                !item.optString("MEAN_ELEMENT_THEORY","SGP4").equals("SGP4") ||
                !item.optString("REF_FRAME","TEME").equals("TEME") ||
                !item.optString("CENTER_NAME","EARTH").equals("EARTH") ||
                !item.optString("TIME_SYSTEM","UTC").equals("UTC"))
            throw new IOException("Wrong orbital solution");
        LocalDateTime date = LocalDateTime.parse(item.getString("EPOCH").replaceFirst("Z$", ""));
        double epoch = date.toEpochSecond(ZoneOffset.UTC)+date.getNano()/1e9;
        String[] fields = {"MEAN_MOTION","ECCENTRICITY","INCLINATION","RA_OF_ASC_NODE",
                           "ARG_OF_PERICENTER","MEAN_ANOMALY","BSTAR"};
        double[] v = new double[fields.length];
        ByteBuffer out = ByteBuffer.allocate(73);
        out.put((byte)kind).putInt((int)(epoch/60)).putInt(catalog).putDouble(epoch);
        for (int i=0; i<fields.length; ++i) {
            if (!(item.get(fields[i]) instanceof Number)) throw new IOException("Expected GP number");
            v[i] = item.getDouble(fields[i]);
            out.putDouble(v[i]);
        }
        if (!(date.getYear()>=2000 && date.getYear()<2100 &&
                v[0]>=.95 && v[0]<=16.5 && v[1]>=0 && v[1]<.02 && v[2]>=0 && v[2]<=120 &&
                v[3]>=0 && v[3]<360 && v[4]>=0 && v[4]<360 && v[5]>=0 && v[5]<360 && Math.abs(v[6])<.1))
            throw new IOException("Invalid GP elements");
        return out.array();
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
        String[] rows = text.split("\\r?\\n");
        if (rows.length == 0) throw new IOException("Missing METAR header");
        List<String> fields = Arrays.asList(rows[0].trim().split(",", -1));
        int id = fields.indexOf("station_id"), time = fields.indexOf("observation_time");
        int latitude = fields.indexOf("latitude"), longitude = fields.indexOf("longitude");
        int temperature = fields.indexOf("temp_c"), speed = fields.indexOf("wind_speed_kt");
        int gusts = fields.indexOf("wind_gust_kt"), wx = fields.indexOf("wx_string");
        if (id<0 || time<0 || latitude<0 || longitude<0 || temperature<0 || speed<0 || gusts<0 || wx<0)
            throw new IOException("Unknown METAR columns");
        int latest = 0;
        for (int i=1; i<rows.length; ++i) {
            // Only raw_text (the first column) can contain quoted commas.
            String[] f = rows[i].split(",",-1);
            int j = f.length-fields.size();
            if (j<0 || (j>0 && (!fields.get(0).equals("raw_text") ||
                    !f[0].startsWith("\"") || !f[j].endsWith("\"")))) continue;
            if (!f[j+id].matches("[A-Z0-9]{4}")) continue;
            try {
                int at = minute(f[j+time]);
                double lat = Double.parseDouble(f[j+latitude]), lon = Double.parseDouble(f[j+longitude]);
                if (!(lat>=-90 && lat<=90 && lon>=-180 && lon<=180)) continue;
                if (f[j+temperature].isEmpty() && f[j+speed].isEmpty() && f[j+wx].isEmpty()) continue;
                byte temp = reading(f[j+temperature],100), wind = reading(f[j+speed],0), gust = reading(f[j+gusts],0);
                if (out.remaining()<16) throw new IOException("Too many METAR stations");
                out.put(f[j+id].getBytes(StandardCharsets.US_ASCII)).putInt(at);
                out.putShort((short)(Math.round(lat*100)+9000)).putShort((short)(Math.round(lon*100)+18000));
                out.put(temp).put(wind).put(gust).put((byte)condition(f[j+wx]));
                latest = Math.max(at,latest);
            } catch (NumberFormatException | java.time.DateTimeException missing) {
                // Skip individual stations with incomplete metadata.
            }
        }
        return latest;
    }
}
