package org.wangshu.ime;

import android.content.SharedPreferences;
import java.io.IOException;
import java.util.ArrayList;
import java.util.List;

/** Faults at the SharedPreferences memory/disk boundary, without a clipboard or device. */
public final class SettingsPublicationChecks {
    private static int passed, failed;

    private static void check(boolean ok, String label) {
        if (ok) passed++; else failed++;
        System.out.println((ok ? "PASS " : "FAIL ") + label);
    }

    private static AppPreferencesChecks.Memory backing(AppPreferencesChecks.Owner owner) {
        return owner.getSharedPreferences(AppPreferences.FILE, 0);
    }

    private static SharedPreferences capture(AppPreferencesChecks.Owner owner, String group) {
        return AppPreferences.open(owner, group);
    }

    private static void captureCases(String group) {
        AppPreferencesChecks.Owner owner = new AppPreferencesChecks.Owner();
        SharedPreferences prefs = capture(owner, group);
        AppPreferencesChecks.Memory raw = backing(owner);
        List<Boolean> observed = new ArrayList<>();
        SharedPreferences.OnSharedPreferenceChangeListener listener = (p, k) -> {
            if ("enabled".equals(k)) observed.add(p.getBoolean(k, false));
        };
        prefs.registerOnSharedPreferenceChangeListener(listener);
        raw.fail = true;
        check(!prefs.edit().putBoolean("enabled", true).commit(), group + " reports failed enable");
        check(raw.getBoolean(group + ":enabled", false), group + " failure fixture staged true in backing memory");
        check(!prefs.getBoolean("enabled", false) && !observed.contains(true),
            group + " failed enable is invisible to readers and listeners");
        check(!capture(new AppPreferencesChecks.Owner(owner.disk), group).getBoolean("enabled", false),
            group + " failed enable remains off after reopening the old disk model");

        owner = new AppPreferencesChecks.Owner();
        prefs = capture(owner, group);
        check(prefs.edit().putBoolean("enabled", true).commit() &&
            capture(new AppPreferencesChecks.Owner(owner.disk), group).getBoolean("enabled", false),
            group + " successful explicit enable reopens as enabled");
        backing(owner).fail = true;
        check(!prefs.edit().putBoolean("enabled", false).commit() && !prefs.getBoolean("enabled", true),
            group + " failed disable stops the current process");
        AppPreferencesChecks.Owner reopened = new AppPreferencesChecks.Owner(owner.disk);
        SharedPreferences reopenedPrefs = capture(reopened, group);
        check(!reopenedPrefs.getBoolean("enabled", false) && AppPreferences.writable(reopened),
            group + " failed disable leaves capture off after reopening while other settings remain writable");
        check(reopenedPrefs.edit().putBoolean("enabled", true).commit() &&
            capture(new AppPreferencesChecks.Owner(owner.disk), group).getBoolean("enabled", false),
            group + " new explicit enable can replace earlier unconfirmed consent");

        owner = new AppPreferencesChecks.Owner();
        prefs = capture(owner, group);
        raw = backing(owner);
        raw.throwCommit = true; // The fake writes disk, then throws before returning acknowledgement.
        boolean saved;
        try { saved = prefs.edit().putBoolean("enabled", true).commit(); }
        catch (RuntimeException unconfirmed) { saved = false; }
        check(!saved && !capture(new AppPreferencesChecks.Owner(owner.disk), group).getBoolean("enabled", false),
            group + " disk bytes without positive acknowledgement cannot enable capture");

        owner = new AppPreferencesChecks.Owner();
        prefs = capture(owner, group);
        check(prefs.edit().putBoolean("enabled", true).commit(), group + " setup confirmed consent");
        backing(owner).fail = true;
        check(!AppPreferences.open(owner, "keyboard").edit().putInt("cursorStepDp", 26).commit(),
            group + " unrelated failed settings write pauses later settings writes");
        check(!prefs.edit().putBoolean("enabled", false).commit() && !prefs.getBoolean("enabled", true) &&
            !capture(new AppPreferencesChecks.Owner(owner.disk), group).getBoolean("enabled", false),
            group + " off request during a settings pause still suppresses capture after reopen");

        owner = new AppPreferencesChecks.Owner();
        prefs = capture(owner, group);
        String syncProperty = "wangshu.hostTest.directorySync";
        String initialSync = System.getProperty(syncProperty);
        backing(owner).afterCommit = () -> System.setProperty(syncProperty, "fail");
        try {
            check(!prefs.edit().putBoolean("enabled", true).commit() && !prefs.getBoolean("enabled", true) &&
                !capture(new AppPreferencesChecks.Owner(owner.disk), group).getBoolean("enabled", false),
                group + " failed marker removal acknowledgement restores the pending file");
        } finally {
            if(initialSync==null)System.clearProperty(syncProperty);
            else System.setProperty(syncProperty, initialSync);
        }
    }

    public static void main(String[] args) throws Exception {
        captureCases("clipboard");
        captureCases("candidate-learning");
        AppPreferencesChecks.Owner owner = new AppPreferencesChecks.Owner();
        SharedPreferences prefs = AppPreferences.open(owner, "keyboard");
        prefs.edit().putInt("candidateFontDelta", 2).commit();
        byte[] before = AppPreferences.snapshot(owner);
        AppPreferencesChecks.Memory raw = backing(owner);
        raw.fail = true;
        var changed = SettingsBackup.decode(SettingsBackup.encode(key ->
            key.name.equals("candidateFontDelta") ? -2 : key.fallback));
        boolean rejected = false;
        try { AppPreferences.restore(owner, before, changed); }
        catch (IOException unconfirmed) { rejected = true; }
        check(rejected && prefs.getInt("candidateFontDelta", 0) == 2,
            "unconfirmed restore does not publish new values to the keyboard");
        int count = raw.commits;
        raw.fail = false;
        check(!prefs.edit().putInt("cursorStepDp", 25).commit() && raw.commits == count,
            "a later editor cannot publish the failed restore by accident");
        SharedPreferences reopened = AppPreferences.open(new AppPreferencesChecks.Owner(owner.disk), "keyboard");
        check(reopened.getInt("candidateFontDelta", 0) == 2, "last confirmed value reopens after failed restore");

        AppPreferencesChecks.Owner callbackOwner = new AppPreferencesChecks.Owner();
        SharedPreferences callbackPrefs = AppPreferences.open(callbackOwner, "keyboard");
        callbackPrefs.edit().putInt("candidateFontDelta", 1).commit();
        List<Integer> reentrantReads = new ArrayList<>();
        backing(callbackOwner).afterCommit = () -> {
            reentrantReads.add(callbackPrefs.getInt("candidateFontDelta", 0));
            check(!callbackPrefs.edit().putInt("cursorStepDp", 32).commit(), "reentrant edit cannot write a staged snapshot");
        };
        check(callbackPrefs.edit().putInt("candidateFontDelta", 4).commit() &&
            reentrantReads.equals(List.of(1)) && callbackPrefs.getInt("candidateFontDelta", 0) == 4,
            "reentrant reader sees the old value until successful acknowledgement");
        System.out.println("TOTAL " + passed + " PASS, " + failed + " FAIL; synthetic preferences and disk model");
        if (failed != 0) throw new AssertionError("settings publication");
    }
}
