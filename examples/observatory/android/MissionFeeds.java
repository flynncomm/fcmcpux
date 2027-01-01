package com.flynncomm.fcmcpux.observatory;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.text.Normalizer;
import java.time.Duration;
import java.time.Instant;
import java.time.LocalDate;
import java.time.format.DateTimeParseException;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.TreeMap;
import java.util.UUID;
import java.util.concurrent.Executor;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import javax.xml.parsers.DocumentBuilderFactory;
import javax.xml.parsers.ParserConfigurationException;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;
import org.w3c.dom.Element;
import org.w3c.dom.Node;
import org.xml.sax.SAXException;

/** Off-thread sources for Launch and DSN. See mission_data.h for the wire contract. */
final class MissionFeeds {
    static final String LIBRARY = "https://ll.thespacedevs.com/2.3.0/launches/?format=json"
            + "&ordering=net&mode=detailed&limit=32&net__gte=";
    static final String NETWORK = "https://eyes.nasa.gov/dsn/data/dsn.xml?r=";
    static final String RECENT = "https://celestrak.org/NORAD/elements/gp.php?GROUP=last-30-days&FORMAT=JSON";
    static final String IRIDIUM = "https://raw.githubusercontent.com/shahar603/Telemetry-Data/"
            + "b245d3b81aa36b7941ec10f3f4b508999d106a6d/Iridium%20NEXT%208/JSON/stage1%20raw.json";

    private static String value(JSONObject obj, String key) {
        return obj==null || obj.isNull(key) ? "" : obj.optString(key);
    }

    private static JSONObject child(JSONObject obj, String key) {
        return obj==null ? null : obj.optJSONObject(key);
    }

    private static String ascii(String text) {
        text = text.replace('‘','\'').replace('’','\'').replace('“','"').replace('”','"')
                .replace('–','-').replace('—','-');
        return Normalizer.normalize(text, Normalizer.Form.NFKD).replaceAll("[^\\x00-\\x7f]", "")
                .replaceAll("[^a-zA-Z0-9.+:/?!%#&'\"(),;=_ -]", " ").trim().replaceAll(" +", " ");
    }

    private static void field(ByteBuffer b, String text, int size) {
        String ascii = ascii(text);
        int end = b.position()+size;
        b.put(ascii.getBytes(StandardCharsets.US_ASCII),0,Math.min(size-1,ascii.length()));
        while (b.position()<end) b.put((byte)0);
    }

    private static int stamp(String s) throws IOException {
        if (s.isEmpty()) return 0;
        long seconds = Instant.parse(s).getEpochSecond();
        if (seconds<946684800L || seconds>=4102444800L) throw new IOException("Invalid launch UTC");
        return (int)seconds;
    }

    private static void events(ByteBuffer b, JSONArray rows) {
        TreeMap<Long,ArrayList<String>> plan = new TreeMap<>();
        for (int i=0; rows!=null && i<rows.length(); ++i) {
            JSONObject row = rows.optJSONObject(i);
            String name = ascii(value(child(row,"type"),"abbrev"));
            String time = value(row,"relative_time");
            if (name.isEmpty() || time.isEmpty() || time.contains(".")) continue;
            try {
                long t = Duration.parse(time).getSeconds();
                if (t>=-604800 && t<=604800) plan.computeIfAbsent(t,k -> new ArrayList<>()).add(name);
            } catch (DateTimeParseException ignored) {
                // Only whole-second offsets can be represented.
            }
        }
        int base = b.position(), count = 0;
        b.put((byte)0);
        for (long t : plan.keySet()) for (String label : plan.get(t)) {
            if (count==40) break;
            b.putInt((int)t+604800);
            field(b,label,32);
            ++count;
        }
        b.put(base,(byte)count);
    }

    private static final Pattern[] VIDEO = {
        Pattern.compile("https://(?:(?:www\\.)?youtube\\.com/(?:watch\\?v=|live/)|youtu\\.be/)([a-zA-Z0-9_-]{11})(?:[?&].*)?"),
        Pattern.compile("https://x\\.com/i/broadcasts/([a-zA-Z0-9]{1,39})(?:\\?.*)?"),
        Pattern.compile("https://weibo\\.com/l/wblive/p/show/1022:([0-9]{1,39})(?:\\?.*)?")
    };

    static String youtubeId(String url) {
        Matcher match = VIDEO[0].matcher(url);
        return match.matches() ? match.group(1) : null;
    }

    private static byte[] line(String text, int limit) {
        String s = ascii(text);
        if (s.length()>limit) s = s.substring(0,limit-3)+"...";
        return (s+"\0").getBytes(StandardCharsets.US_ASCII);
    }

    private static void details(ByteBuffer b, JSONObject mission, JSONArray urls, JSONArray notes, int now) {
        int base = b.position();
        b.put((byte)0);
        HashSet<String> seen = new HashSet<>();
        for (int i=0; urls!=null && i<urls.length() && seen.size()<3; ++i) {
            JSONObject video = urls.optJSONObject(i);
            for (int j=0; j<VIDEO.length; ++j) {
                Matcher m = VIDEO[j].matcher(value(video,"url"));
                if (!m.matches() || !seen.add(j+":"+m.group(1))) continue;
                b.put((byte)(j+1));
                int end = b.position()+40;
                b.put(m.group(1).getBytes(StandardCharsets.US_ASCII));
                while (b.position()<end) b.put((byte)0);
                field(b,value(video,"title"),64);
                break;
            }
        }
        b.put(base,(byte)seen.size());
        int end = b.position()+1800;
        b.put(line(value(mission,"description"),1280));
        int count = 0, index = b.position();
        b.put((byte)0);
        for (int i=0; notes!=null && i<notes.length() && count<25; ++i) {
            JSONObject item = notes.optJSONObject(i);
            int at;
            try {
                at = stamp(value(item,"created_on"));
            } catch (IOException | DateTimeParseException invalid) {
                continue;
            }
            byte[] report = line(value(item,"comment"),200);
            if (at==0 || Integer.toUnsignedLong(at)>(now+6)*60L || report.length==1) continue;
            if (b.position()+4+report.length>end) break;
            b.putInt(at).put(report);
            ++count;
        }
        b.put(index,(byte)count);
    }

    private static int launches(ByteBuffer b, String text, int now) throws JSONException, IOException {
        JSONArray rows = new JSONObject(text).getJSONArray("results");
        if (rows.length()<1 || rows.length()>32) throw new IOException("Launch count");
        b.put((byte)(0x80 | rows.length()));
        HashSet<UUID> seen = new HashSet<>();
        for (int i=0; i<rows.length(); ++i) {
            JSONObject row = rows.getJSONObject(i);
            UUID key = UUID.fromString(row.getString("id"));
            int status = row.getJSONObject("status").getInt("id");
            int net = stamp(row.getString("net")), start = stamp(value(row,"window_start"));
            int end = stamp(value(row,"window_end")), edited = stamp(row.getString("last_updated"));
            if (!seen.add(key) || status<1 || status>9 || net==0 || edited==0 ||
                    Integer.toUnsignedLong(edited)>(now+6)*60L ||
                    (start!=0 && end!=0 && Integer.compareUnsigned(end,start)<0))
                throw new IOException("Invalid launch");
            JSONArray notes = row.optJSONArray("updates"), urls = row.optJSONArray("vid_urls");
            JSONObject note = notes==null ? null : notes.optJSONObject(0);
            int reported = stamp(value(note,"created_on"));
            if (Integer.toUnsignedLong(reported)>(now+6)*60L) throw new IOException("Future launch report");
            int cast = row.optBoolean("webcast_live") ? 2 : urls!=null && urls.length()>0 ? 1 : 0;
            JSONObject pad = child(row,"pad"), precision = child(row,"net_precision");
            int a = -1, c = -1;
            if (pad!=null && !pad.isNull("latitude") && !pad.isNull("longitude")) {
                double lat = pad.getDouble("latitude"), lon = pad.getDouble("longitude");
                if (!(lat>=-90 && lat<=90 && lon>=-180 && lon<=180)) throw new IOException("Launch site");
                a = (int)Math.round(lat*1e5)+9000000;
                c = (int)Math.round(lon*1e5)+18000000;
            }
            b.putLong(key.getMostSignificantBits()).putLong(key.getLeastSignificantBits());
            b.putInt(net).putInt(start).putInt(end).putInt(edited).putInt(reported);
            b.put((byte)status).put((byte)(precision==null ? 255 : precision.optInt("id",255)));
            b.put((byte)cast).putInt(a).putInt(c);
            String id = value(row,"launch_designator");
            field(b,id.matches("[0-9]{4}-[0-9]{3}") ? id : "",9);
            String[] parts = row.getString("name").split(" \\| ",2);
            JSONObject mission = child(row,"mission"), agency = child(row,"launch_service_provider");
            String name = parts.length==2 && !parts[1].isEmpty() ? parts[1] : value(mission,"name");
            name = ascii(name.isEmpty() ? parts[0] : name);
            field(b,name.isEmpty() ? "UNNAMED MISSION" : name,64);
            field(b,parts[0],32);
            String provider = value(agency,"abbrev");
            field(b,provider.isEmpty() ? value(agency,"name") : provider,24);
            field(b,value(child(mission,"orbit"),"abbrev"),12);
            field(b,value(child(pad,"country"),"alpha_3_code"),4);
            field(b,value(child(pad,"location"),"name"),64);
            field(b,value(pad,"name"),48);
            field(b,value(note,"comment"),112);
            events(b,row.optJSONArray("timeline"));
            details(b,mission,urls,notes,now);
        }
        return now;
    }

    private static int fleet(ByteBuffer b, String text, int now) throws IOException, JSONException {
        JSONArray rows = new JSONArray(text);
        TreeMap<Integer,byte[]> recent = new TreeMap<>();
        for (int i=0; i<rows.length(); ++i) {
            try {
                JSONObject row = rows.getJSONObject(i);
                String id = row.getString("OBJECT_ID");
                int catalog = row.getInt("NORAD_CAT_ID");
                if (!id.matches("[0-9]{4}-[0-9]{3}[A-Z]{1,4}") || catalog<1 || catalog>=1000000000) continue;
                byte[] gp = WeatherFeeds.elements(WeatherFeeds.FLEET,catalog,row);
                if (ByteBuffer.wrap(gp).getInt(1)>now+5) continue;
                ByteBuffer object = ByteBuffer.allocate(109);
                object.put(gp,5,68);
                field(object,id,13);
                String name = ascii(value(row,"OBJECT_NAME"));
                field(object,name.isEmpty() ? id : name,28);
                recent.put(catalog,object.array());
            } catch (IOException | JSONException | DateTimeParseException ignored) {
                // Recent launches may include eccentric or otherwise unsupported orbits.
            }
        }
        if (recent.isEmpty()) throw new IOException("No supported objects");
        while (recent.size()>1024) recent.pollFirstEntry();
        for (byte[] object : recent.values()) b.put(object);
        return now;
    }

    private static int booster(ByteBuffer b, String text) throws JSONException, IOException {
        JSONObject raw = new JSONObject(text);
        JSONArray time = raw.getJSONArray("time"), height = raw.getJSONArray("altitude");
        JSONArray speed = raw.getJSONArray("velocity");
        if (time.length()!=12593 || height.length()!=12593 || speed.length()!=12593 ||
                time.getDouble(0)!=0 || time.getDouble(12592)!=426.967)
            throw new IOException("Incomplete Iridium NEXT 8 webcast");
        int[] nearest = new int[427];
        Arrays.fill(nearest,101);
        int start = b.position();
        for (int i=0; i<427; ++i) b.putInt(-1);
        double last = -1;
        for (int j=0; j<time.length(); ++j) {
            double t = time.getDouble(j), h = height.getDouble(j), v = speed.getDouble(j);
            if (!(t>last && t<=426.967 && h>=0 && h<=120 && v>=0 && v<=2500))
                throw new IOException("Invalid booster sample");
            last = t;
            int ms = (int)Math.round(t*1000), i = (ms+500)/1000;
            if (i<427 && Math.abs(ms-i*1000)<nearest[i]) {
                nearest[i] = Math.abs(ms-i*1000);
                b.putShort(start+4*i,(short)Math.round(h*10));
                b.putShort(start+4*i+2,(short)Math.round(v*10));
            }
        }
        int valid = 0;
        for (int distance : nearest) if (distance<=100) ++valid;
        if (valid<400) throw new IOException("Insufficient booster coverage");
        return 25787011;
    }

    static double[] distances(String json, int target, long midnight) throws JSONException, IOException {
        JSONObject obj = new JSONObject(json);
        String text = obj.getString("result");
        if (!obj.getJSONObject("signature").getString("version").equals("1.2") || obj.has("error") ||
                !text.contains("JDUT") || !text.contains("KM-S") ||
                !Pattern.compile("Target body name:[^\\n]*\\(-"+target+"\\)").matcher(text).find() ||
                !Pattern.compile("Center body name:\\s*Earth \\(399\\)").matcher(text).find())
            throw new IOException("Unexpected Horizons solution");
        int a = text.indexOf("$$SOE"), z = text.indexOf("$$EOE");
        if (a<0 || z<a+5) throw new IOException("Missing range table");
        String[] rows = text.substring(a+5,z).trim().split("\n");
        if (rows.length!=145) throw new IOException("Incomplete Horizons day");
        double[] km = new double[145];
        for (int i=0; i<rows.length; ++i) {
            String[] fields = rows[i].split(",");
            double jd = Double.parseDouble(fields[0]);
            km[i] = Double.parseDouble(fields[3]);
            if (!(Math.abs(jd-2440587.5-(midnight+i*600)/86400.0)<1e-7 && km[i]>0 && km[i]<1e11))
                throw new IOException("Unexpected Horizons epoch or range");
        }
        return km;
    }

    static final class Ranges {
        private long midnight, retry;
        private final Map<Integer,double[]> tables = new HashMap<>();
        private final Map<Integer,Long> failed = new HashMap<>();
        private final Executor executor;
        private boolean pending;

        Ranges(Executor executor) { this.executor = executor; }

        // A slow Horizons response must not hold up the antenna snapshot.
        // Only one lookup is in flight. A late result cannot cross UTC days.
        private void load(long seconds, int target) {
            long day = seconds/86400;
            if (midnight!=day*86400) { midnight=day*86400; tables.clear(); failed.clear(); }
            if (pending || seconds<retry || target<1 || target>999 || tables.containsKey(target) ||
                    tables.size()>=64 || seconds<failed.getOrDefault(target,0L)) return;
            pending = true;
            retry = seconds+1;
            executor.execute(() -> lookup(day,seconds,target));
        }

        private void lookup(long day, long seconds, int target) {
            String url = "https://ssd.jpl.nasa.gov/api/horizons.api?format=json&COMMAND=%27-"+target
                    + "%27&CENTER=%27500@399%27&OBJ_DATA=NO&EPHEM_TYPE=VECTORS&VEC_TABLE=6&CSV_FORMAT=YES"
                    + "&TIME_TYPE=UT&START_TIME="+LocalDate.ofEpochDay(day)
                    + "&STOP_TIME="+LocalDate.ofEpochDay(day+1)+"&STEP_SIZE=144";
            double[] km = null;
            try {
                km = distances(WeatherFeeds.fetch(url,100000),target,day*86400);
            } catch (IOException | JSONException | RuntimeException unavailable) {
                // Some spacecraft codes have no trajectory in Horizons.
            }
            synchronized (this) {
                pending = false;
                if (midnight!=day*86400) return;
                if (km!=null) tables.put(target,km);
                else {
                    retry = seconds+60;
                    failed.put(target,seconds+3600);
                }
            }
        }

        private double range(long seconds, int target) {
            double[] a = tables.get(target);
            if (a==null) return 0;
            int i = (int)(seconds-midnight)/600;
            return a[i]+(a[i+1]-a[i])*(seconds%600)/600;
        }

        synchronized void apply(ByteBuffer b, long seconds, ArrayList<Integer> targets) {
            for (int id : targets) load(seconds,id);
            for (int i=0; i<targets.size(); ++i) b.putDouble(10+114*i+40,range(seconds,targets.get(i)));
        }
    }

    private static int angle(String s, int limit) throws IOException {
        if (s.isEmpty()) return 65535;
        double x = Double.parseDouble(s);
        if (!(x>=0 && x<=limit)) throw new IOException("Invalid dish angle");
        return (int)Math.round(x*10);
    }

    private static double number(Element e, String key, double missing) {
        String value = e.getAttribute(key);
        // DSN Now can report a missing reading as "NaN" on an active link.
        return value.isEmpty() || value.equals("NaN") ? missing : Double.parseDouble(value);
    }

    private static int network(ByteBuffer b, String text, Ranges ranges) throws IOException {
        if (text.length()>65536 || text.contains("<!")) throw new IOException("Invalid DSN XML");
        Element root;
        try {
            DocumentBuilderFactory factory = DocumentBuilderFactory.newInstance();
            factory.setExpandEntityReferences(false);
            root = factory.newDocumentBuilder().parse(
                    new ByteArrayInputStream(text.getBytes(StandardCharsets.UTF_8))).getDocumentElement();
        } catch (SAXException | ParserConfigurationException error) {
            throw new IOException(error);
        }
        Node stamp = root.getElementsByTagName("timestamp").item(0);
        if (!root.getTagName().equals("dsn") || stamp==null) throw new IOException("Missing DSN root or time");
        long seconds = Long.parseLong(stamp.getTextContent().trim())/1000;
        if (seconds<946684800L || seconds>=4102444800L) throw new IOException("Invalid DSN timestamp");
        b.putInt((int)seconds).put((byte)255);
        int station = -1, seen = 0;
        HashSet<Integer> dishes = new HashSet<>();
        ArrayList<Integer> targets = new ArrayList<>();
        for (Node node=root.getFirstChild(); node!=null; node=node.getNextSibling()) {
            if (node.getNodeName().equals("station")) {
                station = Arrays.asList("gdscc","mdscc","cdscc").indexOf(((Element)node).getAttribute("name"));
                if (station<0) throw new IOException("Unknown DSN station");
                seen |= 1<<station;
            }
            if (!node.getNodeName().equals("dish")) continue;
            Element dish = (Element)node;
            String name = dish.getAttribute("name");
            if (station<0 || !name.matches("DSS[1-9][0-9]")) throw new IOException("Invalid dish");
            int id = Integer.parseInt(name.substring(3));
            if (!dishes.add(id)) throw new IOException("Duplicate dish");
            String wind = dish.getAttribute("windSpeed");
            int speed = wind.matches("[0-9]{1,3}(?:\\.[0-9]+)?") ? (int)Math.round(10*Double.parseDouble(wind)) : 65535;
            String activity = dish.getAttribute("activity");
            int az = angle(dish.getAttribute("azimuthAngle"),360);
            int el = angle(dish.getAttribute("elevationAngle"),90);
            int before = b.position();
            for (Node signal=node.getFirstChild(); signal!=null; signal=signal.getNextSibling()) {
                int dir = signal.getNodeName().equals("downSignal") ? 1 : signal.getNodeName().equals("upSignal") ? 2 : 0;
                if (dir==0) continue;
                Element s = (Element)signal;
                if (!s.getAttribute("active").equals("true")) continue;
                double rate = number(s,"dataRate",-1), power = number(s,"power",-1000);
                if (!(rate>=-1 && rate<=1e12 && power>=-1000 && power<=10000) || ascii(s.getAttribute("spacecraft")).isEmpty())
                    throw new IOException("Invalid DSN link");
                b.put((byte)station).put((byte)id).put((byte)dir).putShort((short)az).putShort((short)el);
                field(b,s.getAttribute("spacecraft"),12);
                field(b,s.getAttribute("band"),5);
                b.putDouble(rate).putDouble(power).putDouble(0);
                b.putShort((short)speed);
                field(b,activity,64);
                targets.add(-(int)number(s,"spacecraftID",0));
            }
            if (b.position()==before) {
                b.put((byte)station).put((byte)id).put((byte)0).putShort((short)az).putShort((short)el);
                b.put(new byte[17]).putDouble(-1).putDouble(-1000).putDouble(0);
                b.putShort((short)speed);
                field(b,activity,64);
                targets.add(0);
            }
        }
        if (seen!=7 || targets.isEmpty() || targets.size()>96) throw new IOException("Incomplete DSN snapshot");
        if (ranges!=null) ranges.apply(b,seconds,targets);
        return (int)(seconds/60);
    }

    static byte[] decode(int kind, String text, int now, Ranges ranges) throws IOException, JSONException {
        ByteBuffer b = ByteBuffer.allocate(5+8192*16);
        b.put((byte)kind).putInt(0);
        int at;
        if (kind==WeatherFeeds.LAUNCHES) at=launches(b,text,now);
        else if (kind==WeatherFeeds.DSN) at=network(b,text,ranges);
        else if (kind==WeatherFeeds.FLEET) at=fleet(b,text,now);
        else if (kind==WeatherFeeds.BOOSTER) at=booster(b,text);
        else throw new IOException("Unknown flight product");
        b.putInt(1,at);
        return Arrays.copyOf(b.array(),b.position());
    }
}
