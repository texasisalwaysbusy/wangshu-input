package org.wangshu.ime;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;
import java.util.Arrays;
import java.util.Map;

/**
 * Cross-process codec fixture for synthetic settings. Run in a new private
 * directory. No Android services, user profile or clipboard are opened.
 */
public final class PortableSettingsExchange {
    private static final Path BASE = Path.of("exchange").toAbsolutePath().normalize();

    private static void check(boolean ok) {
        if (!ok) throw new AssertionError("Unexpected portable settings");
    }

    private static byte[] fixture(int n) throws IOException {
        return SettingsBackup.encode(key -> {
            switch (key.name) {
                case "voiceOutputMode": return n / 8;
                case "builtinPredictions": return (n & 1) != 0;
                case "cursorPredictions": return (n & 2) != 0;
                case "numericPredictions": return (n & 4) != 0;
                // Independent of the portable vector, including for the return leg.
                case "voiceRightAction": return 1;
                case "numberSymbols": return "α\nΣ\n≤";
                case "phraseChinese": return true;
                case "phraseEnglish": return false;
                case "candidateFontDelta": return -2;
                case "days": return 30;
                case "fuzzy.an_ang": return true;
                default: return key.fallback;
            }
        });
    }

    private static int changed(int n) {
        return ((n / 8 + 1) % 3) * 8 + (7 - n % 8);
    }

    private static void write(String name, byte[] bytes) throws IOException {
        Files.write(BASE.resolve(name), bytes, StandardOpenOption.CREATE_NEW);
        check(Arrays.equals(read(name), bytes));
    }

    private static byte[] read(String name) throws IOException {
        Path file = BASE.resolve(name);
        check(Files.isRegularFile(file, LinkOption.NOFOLLOW_LINKS)
                && Files.size(file) <= SettingsBackup.MAX_BYTES);
        return Files.readAllBytes(file);
    }

    private static byte[] merge(byte[] tsv, byte[] here) throws IOException {
        check(SettingsBackup.isPortable(tsv));
        Map<SettingsBackup.Key,Object> values = SettingsBackup.mergePortable(tsv, here);
        return SettingsBackup.encode(values::get);
    }

    private static void exercise(String mode, int n) throws IOException {
        String suffix = "-" + n + ".tsv";
        byte[] local = fixture(n);
        byte[] phone = SettingsBackup.encodePortable(local);
        if (mode.equals("--seed")) {
            write("local" + suffix, local);
            write("phone" + suffix, phone);
            return;
        }
        check(Arrays.equals(local, read("local" + suffix)));
        check(Arrays.equals(phone, read("phone" + suffix)));
        byte[] desk = read("desk" + suffix);
        byte[] merged = merge(desk, local);
        check(Arrays.equals(merged, fixture(changed(n))));
        byte[] legacy = read("legacy" + suffix);
        // A v1 sender cannot set numeric predictions. Preserve the receiver's switch.
        check(Arrays.equals(merge(legacy, local), fixture(changed(n) ^ 4)));
        String text = new String(desk, StandardCharsets.UTF_8);
        check(Arrays.equals(merged, merge(("\ufeff" + text.replace("\n", "\r\n"))
                .getBytes(StandardCharsets.UTF_8), local)));
        check(!SettingsBackup.isPortable(text.substring(0, 23).getBytes(StandardCharsets.UTF_8)));
        for (String corrupt : new String[]{text + "keyboard\tvoiceOutputMode\ti\t1\n",
                text + "clipboard\tenabled\tb\ttrue\n", text + "\n", text.substring(0, 23)}) {
            try {
                SettingsBackup.mergePortable(corrupt.getBytes(StandardCharsets.UTF_8), local);
                throw new AssertionError("Accepted a corrupt import");
            } catch (IOException expected) {
                check(Arrays.equals(local, read("local" + suffix)));
            }
        }
        if (mode.equals("--merge")) {
            write("merged" + suffix, merged);
            write("back" + suffix, SettingsBackup.encodePortable(merged));
        } else {
            check(Arrays.equals(merged, read("merged" + suffix)));
            check(Arrays.equals(SettingsBackup.encodePortable(merged), read("back" + suffix)));
        }
    }

    public static void main(String[] args) throws IOException {
        check(args.length == 1);
        String mode = args[0];
        if (mode.equals("--seed")) Files.createDirectory(BASE);
        else check(mode.equals("--merge") || mode.equals("--reopen"));
        check(Files.isDirectory(BASE, LinkOption.NOFOLLOW_LINKS) && BASE.toRealPath().equals(BASE));
        for (int n = 0; n < 24; ++n) {
            exercise(mode, n);
            System.out.println("PASS mobile " + mode + " " + n);
        }
    }
}
