package org.wangshu.ime;

import android.app.Instrumentation;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.os.Bundle;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;

/** Test APK only. Measure the two installed base APKs before choosing a suite. */
final class InstalledApkIdentity {
    private static final long MAX_BYTES = 512L * 1024 * 1024;
    private static final char[] HEX = "0123456789abcdef".toCharArray();

    private InstalledApkIdentity() {}

    private static boolean digestArgument(String value) {
        return value != null && value.length() == 64 && value.matches("[0-9a-f]{64}");
    }

    private static File baseApk(Context context, String name) throws IOException {
        if (context == null || !name.equals(context.getPackageName())) {
            throw new IOException();
        }
        ApplicationInfo info = context.getApplicationInfo();
        // These development variants are single APKs. Never treat a match
        // on one split as a measurement of all the installed code.
        if (info == null || !name.equals(info.packageName) || info.sourceDir == null
                || (info.splitSourceDirs != null && info.splitSourceDirs.length != 0)) {
            throw new IOException();
        }
        File file = new File(info.sourceDir);
        if (!file.isAbsolute() || !file.isFile()) throw new IOException();
        return file;
    }

    private static String measure(File file) throws IOException, NoSuchAlgorithmException {
        long size = file.length();
        long modified = file.lastModified();
        if (size <= 0 || size > MAX_BYTES) throw new IOException();
        MessageDigest sha = MessageDigest.getInstance("SHA-256");
        byte[] bytes = new byte[64 * 1024];
        long total = 0;
        try (FileInputStream input = new FileInputStream(file)) {
            int count;
            while ((count = input.read(bytes)) != -1) {
                total += count;
                if (count == 0 || total > size) throw new IOException();
                sha.update(bytes, 0, count);
            }
        }
        if (total != size || file.length() != size || file.lastModified() != modified) {
            throw new IOException();
        }
        StringBuilder hex = new StringBuilder(64);
        for (byte b : sha.digest()) hex.append(HEX[(b & 255) >>> 4]).append(HEX[b & 15]);
        return hex.toString();
    }

    static Bundle check(Instrumentation test, String expectedMain, String expectedTest) {
        Bundle proof = new Bundle();
        proof.putString("identity", "BLOCKED");
        if (!digestArgument(expectedMain) || !digestArgument(expectedTest) || expectedMain.equals(expectedTest)) {
            proof.putString("result", "Two distinct lowercase SHA-256 values are required");
            return proof;
        }
        String app = BuildConfig.APPLICATION_ID;
        String runner = app + ".test";
        try {
            File mainFile = baseApk(test.getTargetContext(), app);
            File testFile = baseApk(test.getContext(), runner);
            if (mainFile.equals(testFile)) throw new IOException();
            String mainHash = measure(mainFile);
            String testHash = measure(testFile);
            if (!mainFile.equals(baseApk(test.getTargetContext(), app))
                    || !testFile.equals(baseApk(test.getContext(), runner))) {
                throw new IOException();
            }
            proof.putString("mainPackage", app);
            proof.putString("testPackage", runner);
            proof.putString("mainApkSha256", mainHash);
            proof.putString("testApkSha256", testHash);
            if (expectedMain.equals(mainHash) && expectedTest.equals(testHash)) {
                proof.putString("identity", "MATCH");
            } else {
                proof.putString("result", "Installed APK pair does not match the expected build");
            }
        } catch (IOException | NoSuchAlgorithmException | RuntimeException unavailable) {
            // Never include system paths, application contents or exception text.
            proof.putString("result", "Unable to verify both installed base APKs");
        }
        return proof;
    }
}
