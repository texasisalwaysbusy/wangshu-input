package org.wangshu.ime;

import android.content.Context;
import android.content.res.AssetManager;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;

public class RecoveryProbe {
    public static void main(String[] args) throws Exception {
        Path directory = Path.of(args[1]);
        AssetManager assets = new AssetManager(args[0]);
        Context context = new Context(directory.toFile(), assets);
        if ("retry".equals(args[2])) {
            Path target = directory.resolve("ime-data/pinyin.tsv");
            byte[] previous = Files.readAllBytes(target);
            assets.damaged = "pinyin.tsv";
            try {
                DataFiles.initialize(context);
                throw new AssertionError("accepted damaged packaged resource");
            } catch (IOException expected) {
                if (DataFiles.ready || DataFiles.entries != 0 || DataFiles.failure.isEmpty())
                    throw new AssertionError("unexpected failed initialization state");
                if (!Arrays.equals(previous, Files.readAllBytes(target)))
                    throw new AssertionError("failed validation replaced target");
            }
            assets.damaged = "";
        }

        long count = DataFiles.initialize(context);
        String[] page = NativeBridge.lookup("nihao", 0);
        boolean hasAlpha = Arrays.asList(NativeBridge.symbols("")).contains("α");
        if (count != Long.parseLong(args[3]) || !DataFiles.ready || !DataFiles.failure.isEmpty()
                || page.length < 2 || !"你好".equals(page[0]) || !hasAlpha)
            throw new AssertionError("incomplete dictionary");
        int opens = assets.opens;
        System.out.printf("entries=%d first=%s alpha=%b heavy_asset_opens=%d initialization_ms=%d%n",
                count, page[0], hasAlpha, opens, DataFiles.loadMilliseconds);
        if (DataFiles.initialize(context) != count || opens != assets.opens)
            throw new AssertionError("warm initialization reopened dictionary assets");
    }
}
