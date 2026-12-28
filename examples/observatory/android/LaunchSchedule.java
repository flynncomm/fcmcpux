package com.flynncomm.fcmcpux.observatory;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.time.DateTimeException;
import java.time.LocalDate;
import java.time.ZonedDateTime;
import java.time.format.DateTimeFormatter;
import java.time.format.ResolverStyle;
import java.util.function.LongSupplier;
import org.json.JSONException;

/** A validated Launch Library snapshot and the remaining delay before another request. */
final class LaunchSchedule {
    // Four phones behind one address: 12 routine requests per hour out of 15.
    static final long PERIOD = 20*60_000L, RETRY = 5*60_000L;
    private static final long DAY = 86_400_000L;
    private static final int LIMIT = 6_000_000;
    final byte[] packet;
    final long delay;
    final boolean failed, limited;
    final Exception error;

    private LaunchSchedule(byte[] packet, long delay, boolean failed, boolean limited, Exception error) {
        this.packet = packet;
        this.delay = delay;
        this.failed = failed;
        this.limited = limited;
        this.error = error;
    }

    interface Source {
        String fetch(String url, int limit) throws IOException;
    }

    static final class RateLimit extends IOException {
        final String after;

        RateLimit(String after) {
            super("HTTP 429");
            this.after = after;
        }
    }

    // Retry-After can be delta seconds or an HTTP date. Bound malformed or
    // extreme responses so a phone cannot spin or get stuck indefinitely.
    static long retryAfter(String value, long now) {
        if (value == null) return PERIOD;
        value = value.trim();
        try {
            long ms;
            if (value.matches("[0-9]+")) {
                ms = Math.multiplyExact(Long.parseLong(value),1000L);
            } else {
                // Match Studio's date fields. The default RFC parser accepts
                // short years and silently moves invalid dates to month end.
                if (!value.matches("(?i)(?:[a-z]{3}, )?[0-9]{1,2} [a-z]{3} [1-9][0-9]{3} "+
                        "[0-9]{2}:[0-9]{2}(?::[0-9]{2})? (?:GMT|[+-][0-9]{2}(?:[0-9]{2})?)")) return PERIOD;
                ms = ZonedDateTime.parse(value, DateTimeFormatter.RFC_1123_DATE_TIME
                        .withResolverStyle(ResolverStyle.STRICT)).toInstant().toEpochMilli()-now;
            }
            return Math.min(DAY, Math.max(60_000L, ms));
        } catch (NumberFormatException | ArithmeticException | DateTimeException invalid) {
            return PERIOD;
        }
    }

    private static byte[] cached(Path file, long downloaded, long now) {
        if (downloaded<=0 || downloaded>now || now-downloaded>DAY) return null;
        try {
            if (Files.size(file)<=LIMIT)
                return WeatherFeeds.decode(WeatherFeeds.LAUNCHES,
                        new String(Files.readAllBytes(file),StandardCharsets.UTF_8), (int)(downloaded/60000));
        } catch (IOException | JSONException | RuntimeException invalid) {
            // A damaged snapshot cannot replace or prevent a new download.
        }
        return null;
    }

    // Activity recreation can overlap an old worker. Serialize only the
    // schedule, leaving the other feeds and the UI thread independent.
    static synchronized LaunchSchedule load(Path cache, boolean first, Source source, LongSupplier clock) {
        Path path = cache.resolve("launches.json"), attempt = cache.resolve("launches.attempt");
        long now = clock.getAsLong(), downloaded = path.toFile().lastModified();
        byte[] saved = cached(path,downloaded,now);
        long last = attempt.toFile().lastModified();
        if (saved!=null && now-downloaded<PERIOD)
            return new LaunchSchedule(saved, PERIOD-(now-downloaded), last>downloaded && last<=now, false, null);
        if (last>0 && last<=now && (saved==null || last>downloaded)) {
            // 1.0.0 and interrupted downloads leave an empty attempt marker.
            long delay = RETRY;
            boolean limited = false;
            try {
                if (Files.size(attempt)==9) {
                    ByteBuffer record = ByteBuffer.wrap(Files.readAllBytes(attempt));
                    long wait = record.getLong();
                    if (wait>=60_000 && wait<=DAY) {
                        delay = wait;
                        limited = record.get()==1;
                    }
                }
            } catch (IOException | RuntimeException ignored) {
                // Preserve the ordinary retry interval on a partial write.
            }
            if (now-last<delay) return new LaunchSchedule(saved, delay-(now-last), true, limited, null);
        }

        // On a cold start, draw an older schedule before waiting on HTTPS.
        // A zero delay makes the next active frame start the refresh.
        if (first && saved!=null) return new LaunchSchedule(saved,0,false,false,null);
        long delay = RETRY;
        try {
            Files.write(attempt, new byte[0]);
            String url = MissionFeeds.LIBRARY+LocalDate.ofEpochDay(now/DAY-5)+"T00%3A00%3A00Z";
            String text = source.fetch(url,LIMIT);
            // A 200 response uses quota even if its contents fail validation.
            delay = PERIOD;
            byte[] packet = WeatherFeeds.decode(WeatherFeeds.LAUNCHES,text,(int)(clock.getAsLong()/60000));
            Path tmp = cache.resolve("launches.new");
            Files.write(tmp,text.getBytes(StandardCharsets.UTF_8));
            Files.move(tmp,path,StandardCopyOption.ATOMIC_MOVE,StandardCopyOption.REPLACE_EXISTING);
            return new LaunchSchedule(packet, PERIOD, false, false, null);
        } catch (IOException | JSONException | RuntimeException error) {
            boolean limited = error instanceof RateLimit;
            if (limited) delay = retryAfter(((RateLimit)error).after,clock.getAsLong());
            try {
                Files.write(attempt, ByteBuffer.allocate(9).putLong(delay).put((byte)(limited ? 1 : 0)).array());
            } catch (IOException | RuntimeException ignored) {
                // Still enforce the in-memory delay and show the last valid snapshot.
            }
            return new LaunchSchedule(saved, delay, true, limited, error);
        }
    }
}
