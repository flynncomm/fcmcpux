package com.flynncomm.fcmcpux.observatory;

import android.webkit.WebViewClient;
import com.flynncomm.fcmcpux.observatory.YouTubeDialog.Embed;
import com.flynncomm.fcmcpux.observatory.YouTubeDialog.Failure;
import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.nio.file.attribute.FileTime;
import java.time.LocalDate;
import java.util.Arrays;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import org.json.JSONException;

/** Offline host checks. No Android lifecycle, network or device required. */
public final class WeatherTest {
    private static String read(Path file) throws IOException {
        return new String(Files.readAllBytes(file), StandardCharsets.UTF_8);
    }

    private static void checkVideos() {
        String id = "aBCD_67-901";
        for (String url : new String[]{"https://www.youtube.com/watch?v="+id,
                "https://youtube.com/live/"+id+"?feature=share", "https://youtu.be/"+id+"?t=5"})
            if (!id.equals(MissionFeeds.youtubeId(url))) throw new AssertionError("Lost YouTube ID");
        for (String other : new String[]{"https://x.com/i/broadcasts/test123",
                "https://weibo.com/l/wblive/p/show/1022:12345", "http://www.youtube.com/watch?v="+id,
                "https://www.youtube.com.example.org/watch?v="+id, "https://youtu.be/short",
                "https://youtu.be/"+id+"1", "https://youtu.be/"+id+"/other", "https://youtu.be/aBCD_67-90'"})
            if (MissionFeeds.youtubeId(other)!=null) throw new AssertionError("Unexpected embedded video");
        String embed = "https://www.youtube.com/embed/"+id+"?playsinline=1";
        Embed player = new Embed(id);
        String page = player.html();
        int preview = page.indexOf("rel=preconnect href='https://i.ytimg.com'");
        int icons = page.indexOf("rel=preconnect href='https://www.gstatic.com' crossorigin");
        if (!player.url.equals(embed) || !page.contains("src='"+embed+"'") ||
                preview<0 || icons<0 || Math.max(preview,icons)>=page.indexOf("<iframe") ||
                !page.contains("rel=icon href='data:,'") ||
                page.contains("autoplay") || page.contains("enablejsapi"))
            throw new AssertionError("Expected a tap-to-play embed and parallel preview and icon connections");
        try {
            new Embed("aBCD_67-90'");
            throw new AssertionError("Accepted an invalid embed ID");
        } catch (IllegalArgumentException expected) {
            // Only a validated video ID can enter the player HTML.
        }
        for (int code : new int[]{WebViewClient.ERROR_HOST_LOOKUP, WebViewClient.ERROR_CONNECT,
                WebViewClient.ERROR_TIMEOUT, WebViewClient.ERROR_IO}) {
            if (Failure.forRequest(embed,embed,false,code)!=Failure.CONNECTION ||
                    Failure.forRequest(embed,"https://i.ytimg.com/thumbnail.jpg",false,code)!=null ||
                    Failure.forRequest(embed,"https://www.gstatic.com/icon",false,code)!=null)
                throw new AssertionError("Wrong video request failed: "+code);
        }
        if (Failure.forRequest(embed,"about:blank",true,WebViewClient.ERROR_UNKNOWN)!=Failure.PLAYER ||
                Failure.forRequest(embed,embed,false,WebViewClient.ERROR_FAILED_SSL_HANDSHAKE)!=Failure.SECURE ||
                !Failure.CONNECTION.retry || !Failure.PLAYER.retry || Failure.SIZE.retry || Failure.WEBVIEW.retry)
            throw new AssertionError("Wrong player recovery action");
        System.out.println("PASS: Android YouTube selection, preview, player failures and external webcast links");
    }

    private static void checkLaunches(Path root, int minute) throws IOException {
        checkVideos();
        final int kind = WeatherFeeds.LAUNCHES, mask = 1<<kind;
        final long start = minute*60000L, period = 20*60_000L;
        String json = read(root.resolve(kind+".txt"));
        byte[] packet = Files.readAllBytes(root.resolve(kind+".bin"));
        LaunchSchedule.Source unexpected = (url,limit) -> { throw new AssertionError("Early LL2 request"); };
        LaunchSchedule.Source limited = (url,limit) -> {
            WeatherFeeds.checkStatus(url,429,"201");
            throw new AssertionError("Accepted a throttled response");
        };
        for (String line : Files.readAllLines(root.resolve("retries"))) {
            String[] fields = line.split("\t", -1);
            if (LaunchSchedule.retryAfter(fields[1],start)!=Long.parseLong(fields[0])*1000)
                throw new AssertionError("Retry-After mismatch: "+line);
        }
        for (String bad : new String[]{null,"","-1","later","9223372036854775807"})
            if (LaunchSchedule.retryAfter(bad,start)!=period) throw new AssertionError("Invalid retry header");
        try {
            WeatherFeeds.checkStatus(MissionFeeds.NETWORK,429,"3600");
            throw new AssertionError("DSN HTTP error lost");
        } catch (IOException e) {
            if (e instanceof LaunchSchedule.RateLimit) throw new AssertionError("DSN affected LL2");
        }

        Path cache = Files.createDirectory(root.resolve("schedule"));
        Path marker = cache.resolve("launches.attempt"), file = cache.resolve("launches.json");
        LaunchSchedule cold = LaunchSchedule.load(cache,true,limited,() -> start);
        if (!cold.limited || !cold.failed || cold.delay!=201000 || cold.packet!=null || Files.exists(file))
            throw new AssertionError("First use during a rate limit");
        Files.setLastModifiedTime(marker,FileTime.fromMillis(start));
        LaunchSchedule restart = LaunchSchedule.load(cache,true,unexpected,() -> start+200005);
        if (!restart.limited || !restart.failed || restart.delay!=995 || restart.packet!=null)
            throw new AssertionError("Restart lost the provider deadline");
        WeatherFeeds w = new WeatherFeeds(() -> {});
        try {
            w.complete(new WeatherFeeds.Result(restart,1000),false);
            if (!w.launchLimited || w.launchRetry(1000)!=1 || w.begin(mask,1994)!=0 ||
                    w.begin(mask,1995)!=mask || w.launchRetry(1996)!=-1 || w.begin(mask,1997)!=0)
                throw new AssertionError("Retry countdown and scheduler disagree");
            LaunchSchedule fresh = LaunchSchedule.load(cache,false,(url,limit) -> json,() -> start+201000);
            w.complete(new WeatherFeeds.Result(fresh,2000),fresh.packet!=null);
            if (w.failed!=0 || w.launchLimited || w.launchRetry(2001)!=0 || w.begin(mask,2000+period-1)!=0 ||
                    w.begin(mask,2000+period)!=mask) throw new AssertionError("Refresh after rate limit");
        } finally {
            w.close();
        }

        // The app can be updated with a valid 1.0.0 snapshot and an empty attempt file.
        Files.write(marker,new byte[0]);
        Files.setLastModifiedTime(marker,FileTime.fromMillis(start-1000));
        Files.setLastModifiedTime(file,FileTime.fromMillis(start));
        LaunchSchedule saved = LaunchSchedule.load(cache,true,unexpected,() -> start+period-1);
        if (saved.failed || saved.delay!=1 || !Arrays.equals(saved.packet,packet))
            throw new AssertionError("Cache read reset the schedule age or refresh clock");
        saved = LaunchSchedule.load(cache,true,unexpected,() -> start+period);
        if (saved.delay!=0 || !Arrays.equals(saved.packet,packet)) throw new AssertionError("Delayed cold preview");
        saved = LaunchSchedule.load(cache,false,limited,() -> start+period);
        if (!saved.limited || !saved.failed || !Arrays.equals(saved.packet,packet))
            throw new AssertionError("Rate limit erased the saved schedule");
        Files.setLastModifiedTime(marker,FileTime.fromMillis(start+period));
        saved = LaunchSchedule.load(cache,true,unexpected,() -> start+period+1000);
        if (!saved.limited || saved.delay!=200000 || !Arrays.equals(saved.packet,packet))
            throw new AssertionError("Cached retry after restart");
        saved = LaunchSchedule.load(cache,false,(url,limit) -> "{}",() -> start+period+201000);
        if (saved.limited || !saved.failed || saved.delay!=period || !read(file).equals(json) ||
                !Arrays.equals(saved.packet,packet)) throw new AssertionError("Invalid 200 replaced the cache");
        Files.delete(marker);
        saved = LaunchSchedule.load(cache,true,(url,limit) -> { throw new IOException("Offline"); },
                                    () -> start+86400001);
        if (saved.packet!=null || saved.limited || !saved.failed || saved.delay!=300000)
            throw new AssertionError("Expired schedule or wrong network retry");
        for (byte[] record : new byte[][]{new byte[0], new byte[7],
                ByteBuffer.allocate(9).putLong(86400001).put((byte)1).array()}) {
            Files.write(marker,record);
            Files.setLastModifiedTime(marker,FileTime.fromMillis(start+86400001));
            saved = LaunchSchedule.load(cache,true,unexpected,() -> start+86400001+299000);
            if (saved.packet!=null || saved.limited || !saved.failed || saved.delay!=1000)
                throw new AssertionError("Interrupted download lost the remaining retry delay");
        }
        Files.setLastModifiedTime(file,FileTime.fromMillis(start+60000));
        saved = LaunchSchedule.load(cache,true,(url,limit) -> json,() -> start);
        if (saved.failed || saved.delay!=period || !Arrays.equals(saved.packet,packet))
            throw new AssertionError("Future schedule or marker blocked recovery after a clock change");

        // Simulate closing and reopening four phones just before every refresh.
        int[] requests = {0};
        for (int phone=0; phone<4; ++phone) {
            Path dir = Files.createDirectory(root.resolve("phone"+phone));
            for (long t=0; t<3600000; t+=period) {
                final long now = start+t;
                LaunchSchedule result = LaunchSchedule.load(dir,false,(url,limit) -> {
                    if (!url.equals(MissionFeeds.LIBRARY+"2026-12-20T00%3A00%3A00Z") || limit!=6000000)
                        throw new AssertionError("Schedule query changed");
                    ++requests[0];
                    return json;
                },() -> now);
                if (result.delay!=period || result.failed || ByteBuffer.wrap(result.packet).getInt(1)!=now/60000)
                    throw new AssertionError("Unexpected schedule cadence or download timestamp");
                for (String name : new String[]{"launches.attempt","launches.json"})
                    Files.setLastModifiedTime(dir.resolve(name),FileTime.fromMillis(now));
                result = LaunchSchedule.load(dir,true,unexpected,() -> now+period-1);
                if (result.delay!=1 || result.failed) throw new AssertionError("Early refresh after restart");
            }
        }
        if (requests[0]!=12) throw new AssertionError("Shared request budget");
        System.out.println("PASS: 12 routine requests across four simulated phones in one hour, 429, restart and recovery");
    }

    private static void checkRadio(Path root, int minute) throws IOException {
        String name = "TAIWAN-NCU_20261225_022003_59.fit.gz";
        List<String> names = Callisto.candidates(read(root.resolve("index")), minute*60L+30,
                                                 LocalDate.of(2026,12,25));
        if (!names.equals(Arrays.asList(name,"NZ-WAIRAKEI-DLR_20261225_022003_02.fit.gz")))
            throw new AssertionError("Different station selection: "+names);
        byte[] gzip = Files.readAllBytes(root.resolve("burst.fit.gz"));
        byte[] image = Files.readAllBytes(root.resolve("burst.fit"));
        if (!Arrays.equals(image, WeatherFeeds.product(new ByteArrayInputStream(gzip),800000)))
            throw new AssertionError("FITS decompression");
        for (byte[] data : new byte[][]{image, gzip, Arrays.copyOf(gzip,gzip.length-3)}) {
            try {
                WeatherFeeds.product(new ByteArrayInputStream(data),data.length<gzip.length ? 800000 : image.length-1);
                throw new AssertionError("Accepted an oversized or truncated FITS product");
            } catch (IOException expected) {
                // Check both limits independently, including the gzip trailer.
            }
        }
        for (int i=WeatherFeeds.SPECTRUM; i<=WeatherFeeds.BURST; ++i) {
            boolean burst = i==WeatherFeeds.BURST;
            byte[] data = Files.readAllBytes(root.resolve(burst ? "burst.fit" : "recent.fit"));
            byte[] packet = Callisto.decode(i,burst ? Callisto.BURST : name,data);
            if (!Arrays.equals(packet, Files.readAllBytes(root.resolve(i+".bin"))))
                throw new AssertionError("Different solar radio bytes for "+i);
        }
        for (int i=0; Files.exists(root.resolve("bad"+i+".fit")); ++i) {
            byte[] data = Files.readAllBytes(root.resolve("bad"+i+".fit"));
            try {
                Callisto.decode(WeatherFeeds.SPECTRUM,name,data);
                throw new AssertionError("Accepted invalid FITS "+i);
            } catch (IOException expected) {
                // Truncated, malformed or unsupported.
            }
        }
    }

    private static void checkPacing() {
        FrameClock clock = new FrameClock();
        long now = 1_000_000_000L;
        if (clock.paced(now, false)) throw new AssertionError("Deferred first frame");
        clock.advance(now, false);
        // Switch rates without restarting the clock. Include early refreshes
        // and a missed beat: the next interval starts at the actual draw.
        for (int hz : new int[]{60, 90, 120, 60}) {
            int slots = hz / 30;
            for (long period : new long[]{1_000_000_000L / hz, 981_450_000L / hz}) {
                for (int i = 1; i <= slots; ++i) {
                    now += period;
                    if (!clock.paced(now, false) || clock.onBeat(now, hz) != (i == slots))
                        throw new AssertionError("Wrong refresh at " + hz + " Hz: " + i);
                }
                clock.advance(now, false);
                now += (slots + 1) * period;
                if (!clock.onBeat(now, hz)) throw new AssertionError("Missed beat");
                float elapsed = clock.advance(now, false);
                if (Math.abs(elapsed - (slots + 1) * period * 1e-9) > .000001)
                    throw new AssertionError("Lost elapsed time");
                clock.delayMillis(false);
            }
        }
        if (clock.onBeat(now + 16_666_667L, Float.NaN) || !clock.onBeat(now + 33_333_333L, 0))
            throw new AssertionError("Invalid refresh rate fallback");
        now += 16_666_667L;
        if (!clock.due(now) || clock.paced(now, true)) throw new AssertionError("Deferred touch");
        clock.advance(now, true);
        if (clock.paced(now + 250_000_000L, false) || !clock.paced(now + 250_000_001L, false))
            throw new AssertionError("Touch grace period");
        clock.reset();
        clock.advance(now, false);
        if (!clock.paced(now + 33_333_333L, false) || clock.paced(now + 800_000_000L, false))
            throw new AssertionError("Pacing after reset or idle");
        if (FrameClock.untilSecond(89, 89250)!=750 || FrameClock.untilSecond(89, 90001)!=0 ||
                FrameClock.untilSecond(89, 1000)!=1000)
            throw new AssertionError("Retained UTC tick and wall clock jumps");
        System.out.println("PASS: Android refresh pacing, overruns, touch bypass and idle wake-up");
    }

    private static void checkViewport() {
        int[][] screens = {{2340,1080}, {2400,1080}, {2520,1080}, {2640,1080}, {2856,1280}};
        for (int[] size : screens) {
            int w = size[0], h = size[1];
            Viewport view = new Viewport(w,h,0,0,0,Viewport.AUTO,false);
            if (view.bufferWidth != w || view.bufferHeight != h || view.width != w || view.height != h)
                throw new AssertionError("Full-size window " + w);
            Viewport low = new Viewport(w,h,0,0,0,Viewport.AUTO,true);
            if (low.bufferHeight != 720 || low.height != h || low.width != w)
                throw new AssertionError("Power saver changed controls");
            for (int x : new int[]{65,195,357,472,645,845,1060}) {
                float pixel = w/2f+(x-600)*h/540f;
                if (Math.abs(view.x(pixel)-x)>1 || Math.abs(low.x(pixel)-x)>1)
                    throw new AssertionError("Touch alignment " + w);
            }
        }
        Viewport wide = new Viewport(2640,1080,0,0,0,Viewport.ECONOMY,false);
        if (wide.bufferHeight!=720 || wide.x(0)!=-60 || wide.x(2639)!=1259)
            throw new AssertionError("Lost the extra sky on a wide screen");
        Contacts edges = new Contacts();
        edges.set(wide.x(0),270,true);
        edges.set(wide.x(0),270,false);
        if (edges.sample()!=0xffc4010e || edges.sample()!=0x7fc4010e || edges.pending())
            throw new AssertionError("Negative chart position changed the press bit");
        for (int side : new int[]{-1,1}) {
            Viewport moto = new Viewport(2400,1080,side>0?117:0,side<0?117:0,0,Viewport.FULL,true);
            if (moto.bufferWidth!=2400 || moto.bufferHeight!=1080 || moto.shift!=37*side ||
                    moto.x(944+moto.shift)!=472 || moto.y(1010)!=505)
                throw new AssertionError("Landscape camera alignment");
        }
        for (int w=340; w<=4150; w+=13) for (int h=220; h<=1820; h+=27) {
            Viewport v = new Viewport(w,h,74,0,0,Viewport.AUTO,false);
            int bw = v.bufferWidth, bh = v.bufferHeight;
            if (v.width>w || v.height>h || bh<540 || bh>1440 ||
                    bw*540<1170*bh-270 || bw*540>1440*bh+270 ||
                    Math.abs(v.shift)>Math.round(20*bh/540f) || Math.abs(v.y(v.height/2f)-270)>1)
                throw new AssertionError("Invalid resized surface " + w + " × " + h);
        }
        System.out.println("PASS: Android cutouts, resize, touch, native and reduced display sizes");
    }

    public static void main(String[] args) throws Exception {
        checkViewport();
        checkPacing();
        FrameClock clock = new FrameClock();
        long now = 1000000000L;
        if (!clock.due(now) || clock.advance(now, false) != 0 || clock.delayMillis(false) != 0)
            throw new AssertionError("Initial frame");
        if (clock.due(now + 8000000L) || !clock.due(now + 16000000L))
            throw new AssertionError("Active frame pacing");
        clock.advance(now += 800000000L, false);
        if (clock.delayMillis(true) != 500) throw new AssertionError("Retained frame still on vsync");
        if (Math.abs(clock.advance(now += 500000000L, false) - .5f) > .001f || clock.delayMillis(true) != 500)
            throw new AssertionError("Idle clock lost elapsed time");
        if (!clock.due(now += 20000000L)) throw new AssertionError("Waiting on idle timer after input");
        clock.advance(now, true);
        if (clock.delayMillis(true) != 0) throw new AssertionError("Touch did not wake");
        clock.advance(now += 800000000L, false);
        if (clock.delayMillis(false) != 0) throw new AssertionError("Redraw did not wake");
        clock.reset();
        if (clock.advance(now + 5000000000L, false) != 0) throw new AssertionError("Counted paused time");
        System.out.println("PASS: Android active and idle scheduling, touch wake-up and pause");
        Contacts contacts = new Contacts();
        contacts.set(10, 20, true);
        contacts.set(12, 26, false);
        contacts.set(15, 30, true);
        contacts.cancel();
        if (contacts.sample() != (0x800a0014) || contacts.sample() != 0x000c001a || contacts.pending())
            throw new AssertionError("Lost completed tap");
        contacts.set(1199, 539, true);
        if (contacts.sample() >= 0) throw new AssertionError("Lost press");
        contacts.cancel();
        if (contacts.sample() != Contacts.CANCEL || contacts.sample() != 0)
            throw new AssertionError("Cancellation became a release");
        for (int i = 0; i < 24; ++i) {
            contacts.set(i, 0, true);
            contacts.set(i, 1, false);
        }
        for (int i = 0; i < 8; ++i)
            if (contacts.sample() != (0x80000000 | i<<16) || contacts.sample() != (i<<16 | 1))
                throw new AssertionError("Lost gesture edge");
        if (contacts.pending() || contacts.sample() < 0) throw new AssertionError("Stuck press");
        System.out.println("PASS: Android short taps, cancellation and bounded input queue");
        Path root = Paths.get(args[0]);
        Places pair = Places.coordinates("  +34.1182, -118.3003  ");
        if (pair == null || pair.lat != 34.1182 || pair.lon != -118.3003 ||
                Places.coordinates("−90 180") == null || Places.coordinates("-.5,+.5") == null)
            throw new AssertionError("Latitude/longitude parser");
        for (String bad : new String[]{"91,1", "+0,-181", "null", "12", "1,2,3", "1e1,1", "NaN 0"})
            if (Places.coordinates(bad) != null) throw new AssertionError("Accepted invalid coordinates");
        List<Places> matches = Places.results(read(root.resolve("places.json")));
        if (matches.size() != 2 || matches.get(0).lat != 34.1182187 ||
                matches.get(0).lon != -118.3002933 || !matches.get(0).label.equals(
                "Griffith Observatory, 2800 East Observatory Road, Los Angeles, California") ||
                !matches.get(1).label.equals("Pole, Antarctica") || matches.get(1).lon != 180 ||
                matches.get(1).lat != -90 || !Places.results("{\"features\":[]}").isEmpty())
            throw new AssertionError("Invalid GeoJSON points or address labels");
        String point = "{\"geometry\":{\"type\":\"Point\",\"coordinates\":[0,0]},"
                + "\"properties\":{\"name\":\"Café\"}}";
        List<Places> many = Places.results("{\"features\":["
                + String.join(",", Collections.nCopies(6, point)) + "]}");
        if (many.size() != 4 || !many.get(0).toString().equals("Café\n0.000000, 0.000000"))
            throw new AssertionError("Place result limit or coordinates");
        try {
            Places.results("{\"features\":{}}");
            throw new AssertionError("Accepted a malformed place list");
        } catch (JSONException expected) {
            // Non-array provider response.
        }
        System.out.println("PASS: Android offline coordinate parsing and address matches");
        int minute = Integer.parseInt(args[1]);
        checkRadio(root,minute);
        checkLaunches(root,minute);
        double[] km = MissionFeeds.distances(read(root.resolve("horizons.json")),98,minute/1440*86400L);
        if (km.length!=145 || km[0]!=10000000 || km[144]!=10001440) throw new AssertionError("Horizons day");
        ArrayList<Runnable> lookups = new ArrayList<>();
        MissionFeeds.Ranges ranges = new MissionFeeds.Ranges(lookups::add);
        String xml = read(root.resolve(WeatherFeeds.DSN+".txt"));
        for (int j=0; j<2; ++j)
            if (!Arrays.equals(MissionFeeds.decode(WeatherFeeds.DSN,xml,minute,ranges),
                               Files.readAllBytes(root.resolve(WeatherFeeds.DSN+".bin"))))
                throw new AssertionError("DSN report lost during background lookup");
        if (lookups.size()!=1) throw new AssertionError("Concurrent Horizons requests");
        for (int i = 0; i <= WeatherFeeds.BOOSTER; ++i) {
            if (i==WeatherFeeds.SPECTRUM || i==WeatherFeeds.BURST) continue;
            byte[] packet = WeatherFeeds.decode(i, read(root.resolve(i + ".txt")), minute);
            if (!Arrays.equals(packet, Files.readAllBytes(root.resolve(i + ".bin"))))
                throw new AssertionError("Different weather bytes for product " + i);
            String bad = read(root.resolve(i + ".bad"));
            try {
                WeatherFeeds.decode(i, bad, minute);
                throw new AssertionError("Accepted invalid product " + i);
            } catch (IOException | JSONException expected) {
                // Invalid shape, missing data or unavailable reading.
            }
        }
        WeatherFeeds w = new WeatherFeeds(() -> {});
        try {
            if (w.begin(3, 10) != 3 || w.begin(3, 20) != 0) throw new AssertionError("In flight");
            w.complete(new WeatherFeeds.Result(0, new byte[1], 30000), true);
            w.complete(new WeatherFeeds.Result(1, null, 50000), false);
            if (w.failed != 2 || w.begin(3, 109999) != 0 || w.begin(3, 110000) != 2)
                throw new AssertionError("Independent retry");
            if (w.begin(0, 3600000) != 0 || w.begin(3, 3600000) != 1)
                throw new AssertionError("Expired while inactive");
            int kind = WeatherFeeds.GP+WeatherFeeds.NORAD.length-1;
            int mask = 1<<kind;
            if (w.begin(mask, 20)!=mask || w.begin(mask, 21)!=0)
                throw new AssertionError("Duplicate GP request");
            w.complete(new WeatherFeeds.Result(kind, new byte[73], 1000, true), true);
            if ((w.failed&mask)==0 || w.begin(mask, 21600999)!=0 || w.begin(mask, 21601000)!=mask)
                throw new AssertionError("Failed GP refresh must preserve the retry interval");
            for (int product : new int[]{kind, WeatherFeeds.FLEET}) {
                int bit = 1<<product;
                WeatherFeeds.Result cached = WeatherFeeds.cachedOrbit(product,new byte[73],50,51,21600049,1000);
                w.complete(cached,true);
                if (w.begin(bit,1000)!=0 || w.begin(bit,1001)!=bit || (w.failed&bit)!=0 ||
                        WeatherFeeds.cachedOrbit(product,null,50,0,21600050,1000)!=null ||
                        WeatherFeeds.cachedOrbit(product,null,51,0,50,1000)!=null)
                    throw new AssertionError("Orbit cache restart changed the remaining delay");
            }
            int wind = 1<<WeatherFeeds.WIND, mag = 1<<WeatherFeeds.IMF, flares = 1<<WeatherFeeds.FLARES;
            int scope = wind | mag | flares;
            if ((WeatherFeeds.ORBIT_MASK&scope)!=0 || (WeatherFeeds.ORBIT_MASK&mask)==0 ||
                    w.begin(scope, 10)!=scope || w.begin(scope, 11)!=0)
                throw new AssertionError("Scope product mask");
            w.complete(new WeatherFeeds.Result(WeatherFeeds.IMF, null, 1000),false);
            w.complete(new WeatherFeeds.Result(WeatherFeeds.WIND, new byte[1], 1000),true);
            if (w.begin(scope, 60999)!=0 || w.begin(scope, 61000)!=mag || w.begin(scope, 121000)!=wind)
                throw new AssertionError("Independent retries for L1 products");
            if (WeatherFeeds.decode(WeatherFeeds.FLARES,"[]",minute).length!=5)
                throw new AssertionError("Empty flare list");
            int recent = 1<<WeatherFeeds.SPECTRUM, radio = recent | 1<<WeatherFeeds.BURST;
            if (w.begin(radio,10)!=radio || w.begin(radio,11)!=0)
                throw new AssertionError("Duplicate radio request");
            w.complete(new WeatherFeeds.Result(WeatherFeeds.SPECTRUM, new byte[1], 1000),true);
            w.complete(new WeatherFeeds.Result(WeatherFeeds.BURST, new byte[1], 1000),true);
            if (w.begin(radio,900999)!=0 || w.begin(radio,901000)!=recent || w.begin(radio,90000000)!=0)
                throw new AssertionError("Recent radio refresh or repeated archive download");
            int launches=1<<WeatherFeeds.LAUNCHES, network=1<<WeatherFeeds.DSN;
            if (w.begin(launches|network,10)!=(launches|network)) throw new AssertionError("Mission mask");
            w.complete(new WeatherFeeds.Result(WeatherFeeds.DSN,new byte[1],1000),true);
            w.complete(new WeatherFeeds.Result(WeatherFeeds.LAUNCHES,null,1000),false);
            if (w.begin(launches|network,5999)!=0 || w.begin(launches|network,6000)!=network ||
                    w.begin(launches,300999)!=0 || w.begin(launches,301000)!=launches)
                throw new AssertionError("Launch Library retry or DSN cadence");
        } finally {
            w.close();
        }
        System.out.println("PASS: 24 matching Java/Python products, Horizons, invalid data and refresh timing");
    }
}
