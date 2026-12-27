package com.flynncomm.fcmcpux.observatory;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.time.DateTimeException;
import java.time.LocalDate;
import java.time.LocalDateTime;
import java.time.LocalTime;
import java.time.ZoneOffset;
import java.time.format.DateTimeFormatter;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** Same bounded subset of solar FITS as tools/studio/callisto.py. */
final class Callisto {
    private static final String ROOT = "https://soleil.i4ds.ch/solarradio/data/2002-20yy_Callisto/";
    static final String BURST = "BIR_20240518_104500_01.fit.gz";
    private static final String FILE = "([A-Za-z0-9-]{1,20})_([0-9]{8})_([0-9]{6})_([0-9]{2})\\.fit\\.gz";
    private static final Pattern LINK = Pattern.compile("href=\""+FILE+"\"");
    private static final int BLOCK = 2880;
    // The lowest eight rows can be counters, gain and a broadband average
    // even when their MHz labels are unique (CALLISTO setup guide E.11).
    private static final int SPECTRAL_ROWS = 200-8;
    // Approximate local noon UTC and observing window, in minutes.
    private static final Map<String,int[]> STATIONS = new HashMap<>();
    static {
        STATIONS.put("NZ-WAIRAKEI-DLR 02", new int[]{15,240});
        STATIONS.put("TAIWAN-NCU 59", new int[]{235,240});
        STATIONS.put("INDIA-OOTY 01", new int[]{415,270});
        STATIONS.put("EGYPT-SpaceAgency 01", new int[]{595,240});
        STATIONS.put("HUMAIN 59", new int[]{700,180});
        STATIONS.put("BIR 01", new int[]{750,180});
        STATIONS.put("MEXICO-FCFM-UNACH 62", new int[]{1090,270});
        STATIONS.put("MEXART 59", new int[]{1125,270});
    }

    static List<String> candidates(String index, long now, LocalDate day) {
        String date = day.format(DateTimeFormatter.BASIC_ISO_DATE);
        Map<String,String> files = new HashMap<>();
        Map<String,Long> ranks = new HashMap<>();
        Matcher m = LINK.matcher(index);
        while (m.find()) {
            String site = m.group(1)+" "+m.group(4);
            int[] station = STATIONS.get(site);
            if (station==null || !date.equals(m.group(2))) continue;
            String time = m.group(3);
            LocalTime t;
            try {
                t = LocalTime.of(Integer.parseInt(time.substring(0,2)), Integer.parseInt(time.substring(2,4)),
                                 Integer.parseInt(time.substring(4)));
            } catch (DateTimeException invalid) {
                continue;
            }
            long start = day.atTime(t).toEpochSecond(ZoneOffset.UTC), age = now-start;
            int distance = Math.abs((t.toSecondOfDay()/60+7-station[0]+2160)%1440-720);
            if (age<900 || age>=4500 || distance>station[1]) continue;
            // Newest quarter-hour, then nearest noon, then newest file.
            long rank = -((start+450)/900)*10000000 + distance*10000L + age;
            if (rank<ranks.getOrDefault(site,Long.MAX_VALUE)) {
                ranks.put(site,rank);
                files.put(site,m.group().substring(6,m.group().length()-1));
            }
        }
        List<String> sites = new ArrayList<>(files.keySet()), names = new ArrayList<>();
        sites.sort((a,b) -> {
            int order = ranks.get(a).compareTo(ranks.get(b));
            return order!=0 ? order : files.get(a).compareTo(files.get(b));
        });
        for (String site : sites) names.add(files.get(site));
        return names;
    }

    static byte[] fetch(int kind, long now) throws IOException {
        if (kind==WeatherFeeds.BURST)
            return decode(kind, BURST, WeatherFeeds.fetchBytes(ROOT+"2024/05/18/"+BURST,800000));
        LocalDate today = LocalDate.ofEpochDay(now/86400);
        for (int back=0; back<=(now%86400<4500 ? 1 : 0); ++back) {
            LocalDate day = today.minusDays(back);
            String url = ROOT+day.toString().replace('-','/')+"/";
            List<String> names;
            try {
                names = candidates(WeatherFeeds.fetch(url,2000000),now,day);
            } catch (IOException missing) {
                continue; // At midnight the index may not exist yet.
            }
            for (int i=0; i<Math.min(3,names.size()); ++i) {
                String name = names.get(i);
                try {
                    return decode(kind,name,WeatherFeeds.fetchBytes(url+name,800000));
                } catch (IOException invalid) {
                    // A partial upload or unsupported observing mode affects only this site.
                }
            }
        }
        throw new IOException("No recent supported e-CALLISTO spectrum");
    }

    private static Map<String,String> header(ByteBuffer data) throws IOException {
        Map<String,String> h = new HashMap<>();
        for (int i=0; i<2*BLOCK/80 && data.remaining()>=80; ++i) {
            int pos = data.position();
            String card = new String(data.array(),pos,80,StandardCharsets.ISO_8859_1);
            data.position(pos+80);
            String key = card.substring(0,8).trim();
            if (key.equals("END")) {
                int next = (pos/BLOCK+1)*BLOCK;
                if (next>data.limit()) break;
                data.position(next);
                return h;
            }
            if (!card.startsWith("= ",8) || key.equals("COMMENT") || key.equals("HISTORY")) continue;
            String value = card.substring(10).trim();
            value = value.startsWith("'") ? value.substring(1).split("'",2)[0] : value.split("/",2)[0];
            if (h.put(key,value.trim())!=null) throw new IOException("Duplicate FITS card");
        }
        throw new IOException("Missing FITS END");
    }

    private static void expect(Map<String,String> h, String... pairs) throws IOException {
        for (int i=0; i<pairs.length; i+=2)
            if (!pairs[i+1].equals(h.get(pairs[i]))) throw new IOException("Unsupported FITS "+pairs[i]);
    }

    static byte[] decode(int kind, String name, byte[] data) throws IOException {
        try {
            return parse(kind,name,ByteBuffer.wrap(data));
        } catch (NumberFormatException | DateTimeException invalid) {
            throw new IOException("Invalid FITS value",invalid);
        }
    }

    private static byte[] parse(int kind, String name, ByteBuffer data) throws IOException {
        Matcher m = Pattern.compile(FILE).matcher(name);
        if (!m.matches() || !STATIONS.containsKey(m.group(1)+" "+m.group(4)) ||
                (kind==WeatherFeeds.BURST && !BURST.equals(name))) throw new IOException("Unknown receiver");
        Map<String,String> h = header(data);
        int image = data.position(), n = Integer.parseInt(h.getOrDefault("NAXIS1","0"));
        expect(h,"SIMPLE","T","BITPIX","8","NAXIS","2","NAXIS2","200","OBJECT","Sun",
               "INSTRUME",m.group(1),"BUNIT","digits","CTYPE1","Time [UT]","CTYPE2","Frequency [MHz]");
        if (n<3480 || n>3600 || h.containsKey("BLANK") ||
                Double.parseDouble(h.getOrDefault("CDELT1","0"))!=.25 ||
                Double.parseDouble(h.getOrDefault("BSCALE","1"))!=1 ||
                Double.parseDouble(h.getOrDefault("BZERO","0"))!=0)
            throw new IOException("Unsupported CALLISTO image");
        String date = h.getOrDefault("DATE-OBS",""), time = h.getOrDefault("TIME-OBS","");
        if (!date.matches("[0-9]{4}/[0-9]{2}/[0-9]{2}") || !time.matches("[0-9]{2}:[0-9]{2}:[0-9]{2}\\.[0-9]{3}") ||
                !date.replace("/","").equals(m.group(2)) || !time.substring(0,8).replace(":","").equals(m.group(3)))
            throw new IOException("Wrong CALLISTO time");
        long start = LocalDateTime.parse(date.replace('/','-')+"T"+time).toInstant(ZoneOffset.UTC).toEpochMilli();
        int table = image+(n*200+BLOCK-1)/BLOCK*BLOCK;
        if (table>data.limit()) throw new IOException("Incomplete FITS image");
        data.position(table);
        Map<String,String> a = header(data);
        expect(a,"XTENSION","BINTABLE","BITPIX","8","NAXIS","2","NAXIS1",String.valueOf((n+200)*8),
               "NAXIS2","1","PCOUNT","0","GCOUNT","1","TFIELDS","2","TTYPE1","TIME","TTYPE2","FREQUENCY",
               "TFORM1",n+"D8.3","TFORM2","200D8.3");
        for (int i=1; i<=2; ++i)
            if (Double.parseDouble(a.getOrDefault("TSCAL"+i,"1"))!=1 ||
                    Double.parseDouble(a.getOrDefault("TZERO"+i,"0"))!=0)
                throw new IOException("Scaled FITS axes");
        if (data.remaining()!=((n+200)*8+BLOCK-1)/BLOCK*BLOCK) throw new IOException("Incomplete FITS axes");
        for (int i=0; i<n; ++i)
            if (data.getDouble()!=i*.25) throw new IOException("Irregular FITS time");
        int[] khz = new int[200];
        for (int j=0; j<200; ++j) {
            double f = data.getDouble();
            khz[j] = (int)(f*1000+.5);
            if (!(f>=1 && f<=2000) || (j>0 && khz[j]>khz[j-1])) throw new IOException("Invalid MHz");
        }
        int bins = n/12, count = 0;
        ByteBuffer out = ByteBuffer.allocate(40+SPECTRAL_ROWS*(5+2*bins));
        out.put((byte)kind).putInt((int)((start+bins*3000-250)/60000)).putLong(start).putShort((short)bins);
        out.put((byte)0).put((m.group(1)+" "+m.group(4)).getBytes(StandardCharsets.US_ASCII));
        out.position(40);
        int[] histogram = new int[256];
        for (int j=SPECTRAL_ROWS-1; j>=0; --j) {
            if ((j>0 && khz[j]==khz[j-1]) || (j<199 && khz[j]==khz[j+1])) continue;
            int pos = out.position(), valid = 0, complete = 0;
            out.putInt(khz[j]).put((byte)0);
            Arrays.fill(histogram,0);
            for (int t=0; t<bins; ++t) {
                int peak = 0, offset = 0;
                boolean gap = false;
                for (int k=0; k<12; ++k) {
                    int sample = data.get(image+n*j+t*12+k)&255;
                    if (sample==0 || sample==255) { gap=true; continue; }
                    ++histogram[sample];
                    ++valid;
                    if (sample>peak) { peak=sample; offset=k; }
                }
                if (!gap) ++complete;
                out.put((byte)(gap?0:peak)).put((byte)(gap?0:offset));
            }
            if (complete==0) { out.position(pos); continue; }
            int median = 1, rank = (valid-1)/2;
            while (rank>=histogram[median]) rank -= histogram[median++];
            out.put(pos+4,(byte)median);
            ++count;
        }
        if (count<32) throw new IOException("Too few valid radio channels");
        out.put(15,(byte)count);
        return Arrays.copyOf(out.array(),out.position());
    }
}
