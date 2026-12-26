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

    public static void main(String[] args) throws Exception {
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
        for (int i = 0; i < 6; ++i) {
            byte[] packet = WeatherFeeds.decode(i, read(root.resolve(i + ".txt")));
            if (!Arrays.equals(packet, Files.readAllBytes(root.resolve(i + ".bin"))))
                throw new AssertionError("Different weather bytes for product " + i);
            String bad = read(root.resolve(i + ".bad"));
            try {
                WeatherFeeds.decode(i, bad);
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
        } finally {
            w.close();
        }
        System.out.println("PASS: six byte-identical Java/Python products, invalid data and refresh timing");
    }
}
