package com.flynncomm.fcmcpux.observatory;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import org.json.JSONException;

/** Offline host checks. No Android lifecycle, network or device required. */
public final class WeatherTest {
    private static String read(Path file) throws IOException {
        return new String(Files.readAllBytes(file), StandardCharsets.UTF_8);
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

    public static void main(String[] args) throws Exception {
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
        for (int i = 0; i <= WeatherFeeds.FLARES; ++i) {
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
        } finally {
            w.close();
        }
        System.out.println("PASS: byte-identical Java/Python NOAA and orbit products, invalid data and refresh timing");
    }
}
