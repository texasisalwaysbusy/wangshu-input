package org.wangshu.ime;

import android.content.ContentResolver;
import android.net.Uri;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/** A selected backup is acknowledged only after reopening the same document. */
final class VerifiedBackup {
    static void write(ContentResolver resolver, Uri uri, byte[] bytes) throws IOException {
        try (OutputStream out = resolver.openOutputStream(uri, "wt")) {
            if (out == null) throw new IOException("Missing output stream");
            out.write(bytes);
            out.flush();
        } catch (IOException | RuntimeException error) {
            throw new IOException("未能确认备份写入，请保留原备份。", error);
        }

        try (InputStream in = resolver.openInputStream(uri)) {
            if (in == null) throw new IOException("Missing input stream");
            byte[] block = new byte[8192];
            int offset = 0;
            while (offset < bytes.length) {
                int count = in.read(block, 0, Math.min(block.length, bytes.length - offset));
                if (count <= 0) throw new IOException("Incomplete readback");
                for (int index = 0; index < count; index++) {
                    if (block[index] != bytes[offset + index]) throw new IOException("Backup byte mismatch");
                }
                offset += count;
            }
            if (in.read() != -1) throw new IOException("Unexpected trailing backup data");
        } catch (IOException | RuntimeException error) {
            throw new IOException("写入后未能核实文件内容。请保留原备份，重新选择文件前先核对导出结果。", error);
        }
    }

    private VerifiedBackup() {}
}
