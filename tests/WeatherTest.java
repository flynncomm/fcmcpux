package com.flynncomm.fcmcpux.observatory;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.util.Arrays;
import org.json.JSONException;

/** Offline host checks. No Android lifecycle, network or device required. */
public final class WeatherTest {
    private static String read(Path file) throws IOException {
        return new String(Files.readAllBytes(file), StandardCharsets.UTF_8);
    }

    public static void main(String[] args) throws Exception {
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
        WeatherFeeds w = new WeatherFeeds();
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
