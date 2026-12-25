package com.flynncomm.fcmcpux.observatory;

import java.io.IOException;
import java.net.URLEncoder;
import java.util.ArrayList;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** Manual lookups only. The native scene receives the chosen coordinates. */
final class Places {
    final double lat, lon;
    final String label;

    private Places(double lat, double lon, String label) {
        this.lat = lat;
        this.lon = lon;
        this.label = label;
    }

    private static final String NUMBER = "([+-]?(?:\\d+\\.?\\d*|\\.\\d+))";
    private static final Pattern PAIR = Pattern.compile(NUMBER + "(?:\\s*,\\s*|\\s+)" + NUMBER);

    static Places coordinates(String value) {
        Matcher m = PAIR.matcher(value.trim().replace('−','-'));
        if (!m.matches()) return null;
        double lat = Double.parseDouble(m.group(1)), lon = Double.parseDouble(m.group(2));
        return Math.abs(lat)<=90 && Math.abs(lon)<=180 ? new Places(lat,lon,"") : null;
    }

    private static String field(JSONObject p, String key) {
        if (!(p.opt(key) instanceof String)) return "";
        String s = p.optString(key).trim().replaceAll("\\s+", " ");
        return s.substring(0, Math.min(s.length(),96));
    }

    static List<Places> results(String text) throws JSONException {
        JSONArray features = new JSONObject(text).getJSONArray("features");
        List<Places> matches = new ArrayList<>();
        for (int i=0; i<features.length() && matches.size()<4; ++i) {
            JSONObject f = features.optJSONObject(i);
            if (f == null) continue;
            JSONObject g = f.optJSONObject("geometry"), p = f.optJSONObject("properties");
            if (g == null || p == null || !"Point".equals(g.optString("type"))) continue;
            JSONArray xy = g.optJSONArray("coordinates");
            if (xy == null || xy.length()!=2 || !(xy.opt(0) instanceof Number)
                    || !(xy.opt(1) instanceof Number)) continue;
            double lon = xy.getDouble(0), lat = xy.getDouble(1);
            if (!(Math.abs(lat)<=90 && Math.abs(lon)<=180)) continue;
            LinkedHashSet<String> parts = new LinkedHashSet<>();
            parts.add(field(p,"name"));
            parts.add((field(p,"housenumber")+" "+field(p,"street")).trim());
            String city = field(p,"city");
            parts.add(city.isEmpty() ? field(p,"county") : city);
            parts.add(field(p,"state"));
            parts.add(field(p,"postcode"));
            parts.add(field(p,"country"));
            parts.remove("");
            if (!parts.isEmpty()) matches.add(new Places(lat,lon,String.join(", ",parts)));
        }
        return matches;
    }

    static List<Places> search(String query) throws JSONException, IOException {
        String url = "https://photon.komoot.io/api/?q=" + URLEncoder.encode(query,"UTF-8")
                + "&limit=4&lang=en";
        return results(WeatherFeeds.fetch(url, 65536));
    }

    @Override public String toString() {
        return String.format(Locale.ROOT,"%s\n%.6f, %.6f",label,lat,lon);
    }
}
