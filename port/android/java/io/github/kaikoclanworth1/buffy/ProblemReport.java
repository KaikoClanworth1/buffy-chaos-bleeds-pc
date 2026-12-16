// Buffy the Vampire Slayer: Chaos Bleeds - "Report a problem" on the phone, as
// the PC launcher's (launcher/report.c, launcher_report.inc): the same
// questions, and one zip, kept in the game folder's Reports. "Send report"
// sends it to the port's maker (PortsClient); "Share the zip" hands it to
// Android's share sheet instead. "Suggest an idea" has a title and the idea, and
// no files; "My reports" shows what was sent and the maker's answers. Nothing
// goes out before a Send button is pressed. The zip:
//
//   report.txt        the answers, the app's version, Android's version, the
//                     phone's model and chip
//   logs/             buffy_log.txt and the two runs before (the game writes
//                     them: android_main.c) - the end of each
//   settings.txt      buffy_settings.ini
//   mods.txt          the ticked mods and each mod's mod.ini, never its files
//   saves_check.txt   how many saves and each one's size - never a save, and
//                     not its name
//
// IP addresses become x.x.x.x. There are no screenshots here: the game's F4
// capture is the Windows build's.

package io.github.kaikoclanworth1.buffy;

import android.app.AlertDialog;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Spinner;
import android.widget.TextView;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.Arrays;
import java.util.Date;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

final class ProblemReport {
    // (the PC launcher's lists: report.c)
    static final String[] kKinds = {
        "The game crashed (closed by itself)", "The game froze or hung", "Graphics look wrong", "Sound or music",
        "Controller or touch controls", "Mods or texture packs", "Saves", "The launcher or installing", "Something else",
    };
    static final String[] kHappens = { "Every time", "Sometimes", "It happened once" };

    private static final Pattern kIp = Pattern.compile("(?<![\\d.])(?!127\\.)(?:\\d{1,3}\\.){3}\\d{1,3}(?![\\d]|\\.\\d)");

    private ProblemReport() {}

    // The window: the questions, then Create report.
    static void open(LauncherActivity a) {
        LinearLayout form = new LinearLayout(a);
        form.setOrientation(LinearLayout.VERTICAL);
        form.setPadding(a.dp(20), a.dp(8), a.dp(20), a.dp(8));
        form.addView(a.text("Tell us what went wrong, in English. If you can, play until it happens once more first: the newest "
            + "log is the one that counts.", 14, LauncherActivity.kDim));
        Spinner kind = spinner(a, form, "What kind of problem?", kKinds);
        Spinner happens = spinner(a, form, "Does it happen again?", kHappens);
        EditText what = edit(a, form, "What happened?");
        EditText before = edit(a, form, "What were you doing just before? (level, character, mods)");
        EditText contact = contact(a, form);
        TextView note = a.text("Send report sends the port's maker your answers, the game's logs of the last three runs, "
            + "your settings, the list of your mods, how many saves you have and their sizes, your phone's model and its "
            + "Android version. Never a save or a save's name. Share the zip sends nothing by itself: you choose where "
            + "it goes.", 13, LauncherActivity.kDim);
        note.setPadding(0, a.dp(12), 0, 0);
        form.addView(note);
        ScrollView scroll = new ScrollView(a);
        scroll.addView(form);
        AlertDialog d = new AlertDialog.Builder(a, AlertDialog.THEME_DEVICE_DEFAULT_DARK)
            .setTitle("Report a problem")
            .setView(scroll)
            .setPositiveButton("Send report", null)
            .setNeutralButton("Share the zip", null)
            .setNegativeButton("Cancel", null)
            .create();
        d.setOnShowListener(x -> {
          d.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            if (empty(what, "Please say what happened first.")) return;
            String k = kKinds[kind.getSelectedItemPosition()], h = kHappens[happens.getSelectedItemPosition()];
            String w = words(what), b = words(before);
            Map<String, String> f = fields(k, w, words(contact));
            f.put("happens", h);
            if (!b.isEmpty()) f.put("before", b);
            send(a, d, false, f, () -> make(a, k, h, w, b));
          });
          d.getButton(AlertDialog.BUTTON_NEUTRAL).setOnClickListener(v -> {
            String w = what.getText().toString().trim();
            if (w.isEmpty()) {              // (the one answer a report needs)
                what.setError("Please say what happened first.");
                what.requestFocus();
                return;
            }
            d.dismiss();
            String k = kKinds[kind.getSelectedItemPosition()], h = kHappens[happens.getSelectedItemPosition()];
            String b = before.getText().toString().trim();
            final File[] made = {null};
            a.status("Making the report…");
            a.background(() -> made[0] = make(a, k, h, w, b), () -> {
                if (made[0] == null) {
                    a.status("The report could not be written.");
                    return;
                }
                a.status("Report saved in the game folder: Reports/" + made[0].getName() + ". Nothing was sent.");
                share(a, made[0]);
            });
          });
        });
        d.show();
    }

    // Suggest an idea: a title and the idea, no files.
    static void openIdea(LauncherActivity a) {
        LinearLayout form = new LinearLayout(a);
        form.setOrientation(LinearLayout.VERTICAL);
        form.setPadding(a.dp(20), a.dp(8), a.dp(20), a.dp(8));
        form.addView(a.text("Something you would like the port to have or do better? Please write in English, without "
            + "web addresses.", 14, LauncherActivity.kDim));
        EditText title = line(a, form, "The idea in a few words", 80);
        EditText idea = edit(a, form, "The idea");
        EditText contact = contact(a, form);
        form.addView(a.text("Send idea sends what you wrote here, the app's version, your phone's model and its Android "
            + "version.", 13, LauncherActivity.kDim));
        ScrollView scroll = new ScrollView(a);
        scroll.addView(form);
        AlertDialog d = new AlertDialog.Builder(a, AlertDialog.THEME_DEVICE_DEFAULT_DARK)
            .setTitle("Suggest an idea").setView(scroll)
            .setPositiveButton("Send idea", null).setNegativeButton("Cancel", null).create();
        d.setOnShowListener(x -> d.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            if (empty(title, "Please give the idea a title first.") || empty(idea, "Please describe the idea first.")) return;
            send(a, d, true, fields(words(title), words(idea), words(contact)), null);
        }));
        d.show();
    }

    // My reports: what was sent from this phone, and what came of it.
    static void openMine(LauncherActivity a) {
        List<PortsClient.Receipt> list = client(a).receipts();
        if (list.isEmpty()) {
            a.status("Nothing was sent from this phone yet.");
            return;
        }
        a.status("Looking for answers…");
        final String[] why = {null};
        a.background(() -> {
            try {
                client(a).ask(list);
            } catch (PortsClient.Refused e) {
                why[0] = e.getMessage();
            }
        }, () -> {
            if (a.isFinishing() || a.isDestroyed()) return;
            a.status(why[0] != null ? why[0] : "");
            LinearLayout col = new LinearLayout(a);
            col.setOrientation(LinearLayout.VERTICAL);
            col.setPadding(a.dp(20), a.dp(8), a.dp(20), a.dp(8));
            ScrollView scroll = new ScrollView(a);
            scroll.addView(col);
            AlertDialog d = new AlertDialog.Builder(a, AlertDialog.THEME_DEVICE_DEFAULT_DARK)
                .setTitle("My reports").setView(scroll).setNegativeButton("Close", null).create();
            for (PortsClient.Receipt r : list) {
                TextView head = a.text(r.problem, 15, LauncherActivity.kText);
                head.setPadding(0, a.dp(14), 0, 0);
                col.addView(head);
                col.addView(a.text(r.when + (r.kind.equals("suggestion") ? ", an idea" : "") + ". " + r.says(), 14,
                    LauncherActivity.kDim));
                if (!r.canAnswer() && !r.editable) continue;
                Button b = a.button(r.canAnswer() ? "Answer" : "Add something", LauncherActivity.kBand);
                b.setOnClickListener(v -> {
                    d.dismiss();
                    openAnswer(a, r);
                });
                col.addView(b, a.fullWidth(6));
            }
            d.show();
        });
    }

    private static void openAnswer(LauncherActivity a, PortsClient.Receipt r) {
        LinearLayout form = new LinearLayout(a);
        form.setOrientation(LinearLayout.VERTICAL);
        form.setPadding(a.dp(20), a.dp(8), a.dp(20), a.dp(8));
        form.addView(a.text(r.says(), 14, LauncherActivity.kDim));
        EditText text = edit(a, form, r.canAnswer() ? "Your answer" : "Something to add?");
        AlertDialog d = new AlertDialog.Builder(a, AlertDialog.THEME_DEVICE_DEFAULT_DARK)
            .setTitle(r.problem).setView(form)
            .setPositiveButton("Send", null).setNegativeButton("Cancel", null).create();
        d.setOnShowListener(x -> d.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            if (empty(text, "Please write something first.")) return;
            String t = words(text);
            final String[] why = {null};
            busy(d, true, "Sending…");
            a.background(() -> {
                try {
                    client(a).answer(r, t);
                } catch (PortsClient.Refused e) {
                    why[0] = e.getMessage();
                }
            }, () -> finish(a, d, why[0], "Sent. Thank you!"));
        }));
        d.show();
    }

    // ── sending ──

    private interface Zip { File make(); }

    // (the receipts are the app's own: not in the shared game folder)
    private static PortsClient client(LauncherActivity a) {
        return new PortsClient(PortsClient.kServer, a.versionName(), new File(a.getFilesDir(), "reports_sent.txt"));
    }

    private static Map<String, String> fields(String problem, String what, String contact) {
        Map<String, String> f = new LinkedHashMap<>();
        f.put("platform", "android");
        f.put("os", "Android " + Build.VERSION.RELEASE + " (API " + Build.VERSION.SDK_INT + "), " + Build.MANUFACTURER
            + " " + Build.MODEL);
        f.put("problem", problem);
        f.put("what", what);
        if (!contact.isEmpty()) f.put("contact", contact);
        return f;
    }

    // The window stays, with what was written, until it is sent.
    private static void send(LauncherActivity a, AlertDialog d, boolean idea, Map<String, String> f, Zip zip) {
        final String[] why = {null};
        busy(d, true, "Sending…");
        a.background(() -> {
            File z = zip != null ? zip.make() : null;
            try {
                if (zip != null && z == null) throw new PortsClient.Refused("The report could not be written.");
                byte[] data = z != null ? java.nio.file.Files.readAllBytes(z.toPath()) : null;
                client(a).send(idea, f, data);
            } catch (PortsClient.Refused e) {
                why[0] = e.getMessage();
            } catch (IOException e) {
                why[0] = "The report could not be read back.";
            }
            if (why[0] != null && z != null) z.delete();
        }, () -> finish(a, d, why[0], "Sent. Thank you! My reports shows the answer when there is one."));
    }

    private static void busy(AlertDialog d, boolean on, String title) {
        d.setCancelable(!on);
        for (int b : new int[] {AlertDialog.BUTTON_POSITIVE, AlertDialog.BUTTON_NEUTRAL, AlertDialog.BUTTON_NEGATIVE})
            if (d.getButton(b) != null) d.getButton(b).setEnabled(!on);
        d.setTitle(title);
    }

    private static void finish(LauncherActivity a, AlertDialog d, String why, String done) {
        if (a.isFinishing() || a.isDestroyed()) return;
        a.status(why != null ? why : done);
        if (why == null) {
            d.dismiss();
            return;
        }
        busy(d, false, why);                // (the server's words, where the player looks)
        d.getButton(AlertDialog.BUTTON_POSITIVE).setText("Try again");
    }

    private static String words(EditText e) { return e.getText().toString().trim(); }

    private static boolean empty(EditText e, String ask) {
        if (!words(e).isEmpty()) return false;
        e.setError(ask);
        e.requestFocus();
        return true;
    }

    private static EditText contact(LauncherActivity a, LinearLayout form) {
        return line(a, form, "Contact (optional): a Discord name. Only the port's maker sees it.", 60);
    }

    private static EditText line(LauncherActivity a, LinearLayout form, String label, int max) {
        EditText e = edit(a, form, label);
        e.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_SENTENCES);
        e.setMinLines(1);
        e.setMaxLines(1);
        e.setFilters(new android.text.InputFilter[] {new android.text.InputFilter.LengthFilter(max)});
        return e;
    }

    private static Spinner spinner(LauncherActivity a, LinearLayout form, String label, String[] items) {
        TextView t = a.text(label, 14, LauncherActivity.kText);
        t.setPadding(0, a.dp(14), 0, 0);
        form.addView(t);
        Spinner s = new Spinner(a, Spinner.MODE_DROPDOWN);
        ArrayAdapter<String> ad = new ArrayAdapter<>(a, android.R.layout.simple_spinner_item, items);
        ad.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        s.setAdapter(ad);
        form.addView(s, a.fullWidth(2));
        return s;
    }

    private static EditText edit(LauncherActivity a, LinearLayout form, String label) {
        TextView t = a.text(label, 14, LauncherActivity.kText);
        t.setPadding(0, a.dp(14), 0, 0);
        form.addView(t);
        EditText e = new EditText(a);
        e.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_MULTI_LINE | InputType.TYPE_TEXT_FLAG_CAP_SENTENCES);
        e.setMinLines(3);
        e.setMaxLines(6);
        e.setGravity(Gravity.TOP | Gravity.START);
        e.setTextColor(LauncherActivity.kText);
        e.setFilters(new android.text.InputFilter[] {new android.text.InputFilter.LengthFilter(1500)});
        form.addView(e, a.fullWidth(2));
        return e;
    }

    // The zip, in the game folder's Reports; null if it could not be written.
    static File make(LauncherActivity a, String kind, String happens, String what, String before) {
        File game = InstallActivity.gameFolder(), dir = new File(game, "Reports");
        dir.mkdirs();
        File zip = new File(dir, "Buffy-report-" + new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new Date()) + ".zip");
        try (ZipOutputStream z = new ZipOutputStream(new FileOutputStream(zip))) {
            String nl = "\r\n";
            StringBuilder r = new StringBuilder();
            r.append("Buffy the Vampire Slayer: Chaos Bleeds -- problem report (Android)").append(nl).append(nl);
            r.append("What kind of problem: ").append(kind).append(nl);
            r.append("Does it happen again: ").append(happens).append(nl).append(nl);
            r.append("What happened:").append(nl).append(what).append(nl).append(nl);
            r.append("Just before:").append(nl).append(before.isEmpty() ? "(not said)" : before).append(nl).append(nl);
            r.append("app version: ").append(a.versionName()).append(nl);
            r.append("system: Android ").append(Build.VERSION.RELEASE).append(" (API ").append(Build.VERSION.SDK_INT)
                .append("), ").append(Build.MANUFACTURER).append(' ').append(Build.MODEL).append(", ")
                .append(Build.VERSION.SDK_INT >= 31 ? Build.SOC_MODEL : Build.HARDWARE).append(nl);
            r.append("made: ").append(new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US).format(new Date())).append(nl);
            r.append("contents: the game's logs of this run and the two before (logs/), settings.txt "
                + "(buffy_settings.ini), mods.txt (the ticked mods and each mod's mod.ini, not its files), "
                + "saves_check.txt (how many saves and their sizes -- no save, no save name). IP addresses are "
                + "x.x.x.x.").append(nl);
            add(z, "report.txt", r.toString().getBytes(StandardCharsets.UTF_8));

            textFile(z, new File(game, "buffy_log.txt"), "logs/buffy_log.txt", 4 << 20);
            textFile(z, new File(game, "buffy_log_previous.txt"), "logs/buffy_log_previous.txt", 4 << 20);
            textFile(z, new File(game, "buffy_log_previous2.txt"), "logs/buffy_log_previous2.txt", 2 << 20);
            textFile(z, LauncherActivity.settingsFile(), "settings.txt", 256 << 10);

            StringBuilder m = new StringBuilder("Ticked mods, in order (mods/.launcher/enabled.txt):" + nl);
            byte[] en = tail(ModsPage.enabledFile(), 64 << 10);
            m.append(en != null ? new String(en, StandardCharsets.ISO_8859_1) : "(none)" + nl);
            File[] mods = ModsPage.modsDir().listFiles(f -> f.isDirectory() && !f.getName().startsWith("."));
            if (mods != null) {
                Arrays.sort(mods);
                for (File mod : mods) {
                    byte[] ini = tail(new File(mod, "mod.ini"), 16 << 10);
                    if (ini == null || m.length() > (256 << 10)) continue;
                    m.append(nl).append("==== mods/").append(mod.getName()).append("/mod.ini (").append(ini.length)
                        .append(" bytes)").append(nl).append(new String(ini, StandardCharsets.ISO_8859_1)).append(nl);
                }
            }
            add(z, "mods.txt", redact(m.toString()).getBytes(StandardCharsets.ISO_8859_1));

            StringBuilder s = new StringBuilder("Saves in SaveData (sizes only; no save and no save name is in this report):" + nl);
            File[] saves = SavesPage.saves().listFiles(f -> f.isFile() && f.getName().endsWith(".sav"));
            SimpleDateFormat when = new SimpleDateFormat("yyyy-MM-dd HH:mm", Locale.US);
            if (saves == null || saves.length == 0) s.append("(none)").append(nl);
            else for (int i = 0; i < saves.length && i < 200; i++)
                s.append("save ").append(i + 1).append(": ").append(saves[i].length()).append(" bytes, written ")
                    .append(when.format(new Date(saves[i].lastModified()))).append(nl);
            add(z, "saves_check.txt", s.toString().getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            zip.delete();
            return null;
        }
        return zip;
    }

    private static void add(ZipOutputStream z, String name, byte[] data) throws IOException {
        z.putNextEntry(new ZipEntry(name));
        z.write(data);
        z.closeEntry();
    }

    // The file's end (max bytes at most), or null.
    private static byte[] tail(File f, int max) {
        if (!f.isFile()) return null;
        try (RandomAccessFile in = new RandomAccessFile(f, "r")) {
            long n = in.length();
            if (n > max) in.seek(n - max);
            byte[] b = new byte[(int) Math.min(n, max)];
            in.readFully(b);
            return b;
        } catch (IOException e) {
            return null;
        }
    }

    private static void textFile(ZipOutputStream z, File f, String name, int max) throws IOException {
        byte[] b = tail(f, max);
        if (b != null) add(z, name, redact(new String(b, StandardCharsets.ISO_8859_1)).getBytes(StandardCharsets.ISO_8859_1));
    }

    // A line said over and over goes after 20 in a row (with a note of how
    // many), and IP addresses become x.x.x.x (not on lines with "ersion":
    // driver versions look like them).
    static String redact(String text) {
        StringBuilder out = new StringBuilder(text.length());
        String prev = null;
        int run = 0, dropped = 0;
        for (String line : text.split("\n", -1)) {
            boolean same = prev != null && !line.isEmpty() && line.equals(prev);
            if (same && ++run > 20) {
                dropped++;
            } else {
                if (dropped > 0) out.append("(report: the line above ").append(dropped).append(" more times)\n");
                dropped = 0;
                if (!same) run = 0;
                out.append(line.contains("ersion") ? line : kIp.matcher(line).replaceAll("x.x.x.x")).append('\n');
            }
            prev = line;
        }
        if (dropped > 0) out.append("(report: the line above ").append(dropped).append(" more times)\n");
        else if (out.length() > 0) out.setLength(out.length() - 1);     // (the split's last piece had no newline)
        return out.toString();
    }

    // The share sheet, with a copy in the app's cache (what FilesProvider serves).
    private static void share(LauncherActivity a, File zip) {
        File copy = new File(a.getCacheDir(), zip.getName());
        try (InputStream in = new FileInputStream(zip); OutputStream out = new FileOutputStream(copy)) {
            byte[] b = new byte[1 << 16];
            int n;
            while ((n = in.read(b)) > 0) out.write(b, 0, n);
        } catch (IOException e) {
            return;                         // (the zip is still in Reports, as the status line says)
        }
        Uri uri = Uri.parse("content://" + a.getPackageName() + ".files/cache/" + Uri.encode(copy.getName()));
        Intent send = new Intent(Intent.ACTION_SEND);
        send.setType("application/zip");
        send.putExtra(Intent.EXTRA_STREAM, uri);
        send.putExtra(Intent.EXTRA_SUBJECT, "Buffy: Chaos Bleeds problem report");
        send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        a.startActivity(Intent.createChooser(send, "Send the report"));
    }
}
