// Buffy the Vampire Slayer: Chaos Bleeds - reports and suggestions sent to the
// port's maker, as the PC launcher's (launcher/launcher_ports.inc): one report
// (text, a zip) or an idea goes out, a receipt (an id and a secret) comes back,
// and with the receipt the app can ask for its state and answer a question.
//
// Nothing here is Android's, so it can be run and tested on a PC with a plain
// JDK: main() below, which only talks to a server on 127.0.0.1.

package io.github.kaikoclanworth1.buffy;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.UUID;

final class PortsClient {
    static final String kServer = "https://sho-ti.me/svr", kPort = "buffy-chaos-bleeds";
    static final int kZipMax = 15 << 20;

    private final String base_, version_;
    private final File receipts_;       // a line each: id, secret, kind, when, problem (tabs between)

    PortsClient(String base, String version, File receipts) {
        base_ = base;
        version_ = version;
        receipts_ = receipts;
    }

    // What was sent, and what came of it.
    static final class Receipt {
        String id = "", secret = "", kind = "report", when = "", problem = "";
        String state = "", question = "", note = "", version = "";
        boolean editable;

        boolean canAnswer() { return state.equals("needs_info") || state.equals("replied"); }

        // (a state this build does not know is treated as received)
        String says() {
            boolean idea = kind.equals("suggestion");
            switch (state) {
                case "": return "Sent.";
                case "looking": return "We're looking at it.";
                case "needs_info": return "We need more information: " + question;
                case "replied": return "Your answer was sent. The question was: " + question;
                case "fixed": return (idea ? "Done" : "Fixed") + (version.isEmpty() ? "." : " in " + version + ".") + tail();
                case "planned": return "Planned." + tail();
                case "not_planned": return "Not planned." + tail();
                case "done": case "duplicate": return "Closed." + tail();
                case "unknown": return "This report is no longer on the server.";
                default: return "We have it.";
            }
        }

        private String tail() { return note.isEmpty() ? "" : " " + note; }
    }

    // The server's "no", in words for the player.
    static final class Refused extends Exception {
        Refused(String why) { super(why); }
    }

    // Sends a report (zip may be null) or an idea; the receipt is kept.
    Receipt send(boolean idea, Map<String, String> fields, byte[] zip) throws Refused {
        if (zip != null && zip.length > kZipMax) throw new Refused("The logs are too large to send.");
        Map<String, String> f = new LinkedHashMap<>();
        f.put("app", "android");
        f.put("version", version_);
        f.put("kind", idea ? "suggestion" : "report");
        f.putAll(fields);
        Map<String, Object> a = multipart("", f, zip);
        Receipt r = new Receipt();
        r.id = str(a, "id");
        r.secret = str(a, "secret");
        r.kind = f.get("kind");
        r.problem = str(f, "problem");
        r.when = new java.text.SimpleDateFormat("yyyy-MM-dd HH:mm", java.util.Locale.US).format(new java.util.Date());
        try {
            keep(r);
        } catch (IOException e) {
            throw new Refused("It was sent, but its receipt could not be saved, so its answer can't be shown here.");
        }
        return r;
    }

    // An answer to the question, or more to a report that is still open.
    void answer(Receipt r, String text) throws Refused {
        Map<String, String> f = new LinkedHashMap<>();
        f.put("id", r.id);
        f.put("secret", r.secret);
        f.put(r.canAnswer() ? "text" : "what", text);
        multipart(r.canAnswer() ? "/reply" : "/edit", f, null);
    }

    // The receipts' states (the newest hundred: one call's limit).
    void ask(List<Receipt> list) throws Refused {
        if (list.isEmpty()) return;
        StringBuilder b = new StringBuilder("{\"reports\": [");
        for (int i = 0; i < list.size() && i < 100; i++) {
            Map<String, String> f = new LinkedHashMap<>();
            f.put("id", list.get(i).id);
            f.put("secret", list.get(i).secret);
            b.append(i > 0 ? ", " : "").append(json(f));
        }
        Map<String, Object> a = post("/status", "application/json", b.append("]}").toString().getBytes(StandardCharsets.UTF_8));
        Object rows = a.get("reports");
        if (!(rows instanceof List)) return;
        for (Object o : (List<?>) rows) {
            if (!(o instanceof Map)) continue;
            Map<?, ?> m = (Map<?, ?>) o;
            for (Receipt r : list) {
                if (!r.id.equals(str(m, "id"))) continue;
                r.state = str(m, "state");
                r.question = str(m, "question");
                r.note = str(m, "note");
                r.version = str(m, "version");
                r.editable = Boolean.TRUE.equals(m.get("editable"));
            }
        }
    }

    // ── receipts ──

    // Newest first.
    List<Receipt> receipts() {
        List<Receipt> out = new ArrayList<>();
        try {
            for (String line : Files.readAllLines(receipts_.toPath(), StandardCharsets.UTF_8)) {
                String[] p = line.split("\t", 5);
                if (p.length < 5) continue;
                Receipt r = new Receipt();
                r.id = p[0]; r.secret = p[1]; r.kind = p[2]; r.when = p[3]; r.problem = p[4];
                out.add(r);
            }
        } catch (IOException e) {       // (none yet)
        }
        Collections.reverse(out);
        return out;
    }

    private void keep(Receipt r) throws IOException {
        String old = receipts_.isFile() ? new String(Files.readAllBytes(receipts_.toPath()), StandardCharsets.UTF_8) : "";
        File tmp = new File(receipts_.getPath() + ".new");      // (whole or not at all)
        Files.write(tmp.toPath(), (old + r.id + "\t" + r.secret + "\t" + r.kind + "\t" + r.when + "\t"
            + r.problem.replaceAll("\\s+", " ") + "\n").getBytes(StandardCharsets.UTF_8));
        Files.move(tmp.toPath(), receipts_.toPath(), StandardCopyOption.REPLACE_EXISTING);
    }

    // ── HTTP ──

    private Map<String, Object> multipart(String route, Map<String, String> fields, byte[] zip) throws Refused {
        String edge = "----buffy" + UUID.randomUUID().toString().replace("-", "");
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        part(b, edge, "report", json(fields).getBytes(StandardCharsets.UTF_8));
        if (zip != null) part(b, edge, "zip", zip);
        put(b, ("--" + edge + "--\r\n").getBytes(StandardCharsets.US_ASCII));
        return post(route, "multipart/form-data; boundary=" + edge, b.toByteArray());
    }

    private static void part(ByteArrayOutputStream b, String edge, String name, byte[] data) {
        put(b, ("--" + edge + "\r\nContent-Disposition: form-data; name=\"" + name + "\"; filename=\"" + name
            + "\"\r\n\r\n").getBytes(StandardCharsets.US_ASCII));
        put(b, data);
        put(b, "\r\n".getBytes(StandardCharsets.US_ASCII));
    }

    private static void put(ByteArrayOutputStream b, byte[] d) { b.write(d, 0, d.length); }

    private Map<String, Object> post(String route, String type, byte[] body) throws Refused {
        int status;
        String text = "";
        HttpURLConnection c = null;
        try {
            c = (HttpURLConnection) new URL(base_ + "/api/reports" + route + "?port=" + kPort).openConnection();
            c.setConnectTimeout(15000);
            c.setReadTimeout(120000);
            c.setDoOutput(true);
            c.setRequestMethod("POST");
            c.setRequestProperty("Content-Type", type);
            c.setRequestProperty("User-Agent", "BuffyAndroid/" + version_);
            c.setFixedLengthStreamingMode(body.length);
            try (OutputStream out = c.getOutputStream()) { out.write(body); }
            status = c.getResponseCode();
            try (InputStream in = status >= 400 ? c.getErrorStream() : c.getInputStream()) {
                if (in != null) {
                    ByteArrayOutputStream b = new ByteArrayOutputStream();
                    byte[] d = new byte[8192];
                    int n;
                    while ((n = in.read(d)) > 0 && b.size() < (4 << 20)) b.write(d, 0, n);
                    text = new String(b.toByteArray(), StandardCharsets.UTF_8);
                }
            }
        } catch (IOException e) {
            throw new Refused("No connection to the report server. Check your internet and try again.");
        } finally {
            if (c != null) c.disconnect();
        }
        Object o = null;
        try {
            o = new Json(text).value();
        } catch (RuntimeException e) {  // (a proxy's page, or cut short)
        }
        if (o instanceof Map) {
            @SuppressWarnings("unchecked") Map<String, Object> m = (Map<String, Object>) o;
            if (status == 200 && Boolean.TRUE.equals(m.get("ok"))) return m;
            if (!str(m, "error").isEmpty()) throw new Refused(str(m, "error"));
        }
        throw new Refused(status == 413 ? "The report is too large for the server."
            : "The report server had a problem (" + status + "). Please try again later.");
    }

    // ── JSON ──

    static String str(Map<?, ?> m, String key) {
        Object v = m.get(key);
        return v == null ? "" : v.toString();
    }

    static String json(Map<String, String> fields) {
        StringBuilder b = new StringBuilder("{");
        for (Map.Entry<String, String> e : fields.entrySet()) {
            b.append(b.length() > 1 ? ", " : "").append('"').append(e.getKey()).append("\": \"");
            for (char ch : e.getValue().toCharArray()) {
                if (ch == '"' || ch == '\\') b.append('\\').append(ch);
                else if (ch < 32) b.append(String.format("\\u%04x", (int) ch));
                else b.append(ch);
            }
            b.append('"');
        }
        return b.append('}').toString();
    }

    // Reads one value: Map, List, String, Double, Boolean or null. Throws on anything broken.
    private static final class Json {
        private final String s;
        private int i;

        Json(String text) { s = text; }

        private char next() {
            while (Character.isWhitespace(s.charAt(i))) i++;
            return s.charAt(i);
        }

        Object value() {
            char c = next();
            if (c == '{') {
                Map<String, Object> m = new LinkedHashMap<>();
                i++;
                if (next() == '}') { i++; return m; }
                for (;;) {
                    next();
                    String k = string();
                    if (next() != ':') throw new IllegalArgumentException();
                    i++;
                    m.put(k, value());
                    if (next() == '}') { i++; return m; }
                    if (s.charAt(i++) != ',') throw new IllegalArgumentException();
                }
            }
            if (c == '[') {
                List<Object> l = new ArrayList<>();
                i++;
                if (next() == ']') { i++; return l; }
                for (;;) {
                    l.add(value());
                    if (next() == ']') { i++; return l; }
                    if (s.charAt(i++) != ',') throw new IllegalArgumentException();
                }
            }
            if (c == '"') return string();
            int b = i;
            while (i < s.length() && ",}] \t\r\n".indexOf(s.charAt(i)) < 0) i++;
            String w = s.substring(b, i);
            if (w.equals("true")) return Boolean.TRUE;
            if (w.equals("false")) return Boolean.FALSE;
            if (w.equals("null")) return null;
            return Double.valueOf(w);
        }

        private String string() {
            if (s.charAt(i++) != '"') throw new IllegalArgumentException();
            StringBuilder b = new StringBuilder();
            for (;;) {
                char c = s.charAt(i++);
                if (c == '"') return b.toString();
                if (c != '\\') { b.append(c); continue; }
                c = s.charAt(i++);
                if (c == 'u') { b.append((char) Integer.parseInt(s.substring(i, i + 4), 16)); i += 4; }
                else b.append(c == 'n' ? '\n' : c == 'r' ? '\r' : c == 't' ? '\t' : c == 'b' ? '\b' : c == 'f' ? '\f' : c);
            }
        }
    }

    // (tests, on a PC) PortsClient <http://127.0.0.1:port/base> <receipts file> send|idea|status|answer [...]
    public static void main(String[] a) throws Exception {
        if (!a[0].startsWith("http://127.0.0.1:")) throw new IllegalArgumentException("only a test server on this PC");
        PortsClient p = new PortsClient(a[0], "0.0.0-test", new File(a[1]));
        try {
            if (a[2].equals("send") || a[2].equals("idea")) {
                Map<String, String> f = new LinkedHashMap<>();
                f.put("platform", "android");
                f.put("os", "16");
                f.put("problem", a[3]);
                f.put("what", a[4]);
                if (a[2].equals("send")) f.put("happens", "Sometimes");
                byte[] zip = a.length > 5 ? Files.readAllBytes(new File(a[5]).toPath()) : null;
                System.out.println("sent " + p.send(a[2].equals("idea"), f, zip).id);
            } else {
                List<Receipt> l = p.receipts();
                p.ask(l);
                for (Receipt r : l) {
                    if (a[2].equals("status")) System.out.println(r.id + " | " + r.problem + " | " + r.says() + " | " + r.editable);
                    else if (r.id.equals(a[3])) { p.answer(r, a[4]); System.out.println("answered"); }
                }
            }
        } catch (Refused e) {
            System.out.println("refused: " + e.getMessage());
        }
    }
}
