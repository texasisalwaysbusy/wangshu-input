package org.wangshu.ime;

import android.content.res.AssetManager;
import android.os.Bundle;
import android.os.SystemClock;

import com.k2fsa.sherpa.onnx.OnlineModelConfig;
import com.k2fsa.sherpa.onnx.OnlineRecognizer;
import com.k2fsa.sherpa.onnx.OnlineRecognizerConfig;
import com.k2fsa.sherpa.onnx.OnlineStream;

import java.io.ByteArrayOutputStream;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.Arrays;

/**
 * Full androidTest only. One explicit test-APK fixture and one verified profile.
 * No paths from arguments, app model directories, permissions or editor actions.
 * Assets are intentionally absent from source control. A missing input blocks
 * the measurement. Never try another model or the system recognizer.
 */
public final class VoiceProfileReplay {
    private static final int RATE = 16000, BLOCK = 1600;
    private static final String ROOT = "voice-replay/";
    private static final String[] FILES = {"encoder.onnx", "decoder.onnx", "joiner.onnx", "tokens.txt"};

    private enum Profile {
        P("production", "zipformer", 8000, new int[]{181895032, 13876452, 3228404, 56317},
            "8fa764187a261844f859d7143ebaa563af5d10adfece4c18a8f414c88cba2a9b",
            "2e3b5ec371f8899ee6acd829fd753ba45772df57a91bdf37cde3136354e7db7d",
            "1ed689c5ed19dbaa725d9d191bb4822b5f4855a39e1ffd28cbc1f340d25b2ee0",
            "a8e0e4ec53810e433789b54a5c0134a7eaa2ffca595a6334d54c00da858841d3"),
        X("xasr-dev", "zipformer2", 30720, new int[]{155278641, 11309084, 2581422, 58806},
            "908596dcc137a73b95be908ca55e88caa1b3dbbe8027c171615f4b0609c5eb1e",
            "a1cbc9eac2d5e3fb6617a218c67ad6daaa7f4e0fd225f08b2c22ab0413c8c257",
            "aedb7fa697b2ab43f20499826fff7c997eea7d67db77be97769aeeeb726e63b3",
            "b818a60878b9aae978cbb8ad594acbd403d76d1af2e31ef4197c84e2dbdba27c");

        final String id, type;
        final int tail;
        final int[] sizes;
        final String[] hashes;

        Profile(String id, String type, int tail, int[] sizes, String... hashes) {
            this.id=id;
            this.type=type;
            this.tail=tail;
            this.sizes=sizes;
            this.hashes=hashes;
        }

        String path(int index) { return ROOT + id + "/" + FILES[index]; }

        void verify(AssetManager assets) throws IOException, NoSuchAlgorithmException {
            byte[] buffer = new byte[65536];
            for (int i=0; i<FILES.length; ++i) {
                MessageDigest digest=MessageDigest.getInstance("SHA-256");
                int size=0;
                try (InputStream file=assets.open(path(i), AssetManager.ACCESS_STREAMING)) {
                    int n;
                    while ((n=file.read(buffer))!=-1) {
                        if (n<=0 || n>sizes[i]-size) throw new IOException("model length");
                        digest.update(buffer,0,n);
                        size+=n;
                    }
                }
                if (size!=sizes[i] || !hashes[i].equals(hex(digest.digest())))
                    throw new IOException("model identity");
            }
        }
    }

    // Fixed, public 16 kHz PCM16 RIFF exports. The hash includes the canonical
    // 44-byte header. Keep the same input identities as the desktop comparison.
    private enum Input {
        ZH("public-zh", 95040, "3676b013416da33ed5980365243e2e8fd23a030c4c0315c1378c7a1c3d1970bb"),
        EN("public-en", 53120, "de9d67b465bcf3d9b0c4324192c06b9539491e33b791895b39b2d96ac410dcd6"),
        MIXED("public-mixed", 132160, "3cbad6f6ef160d979825cf6b2c7d72d16663a6102e5040a79dc7d0a09a1bb2b0"),
        PULSE("synthetic-pulse", 80000, "c14b10d661c216fcff3814fd1b7e0a9f48be1ec009e5a8e731386e7ba73cbd1d"),
        TONE("synthetic-tone", 64000, "465f89d90dd4d371099d1030366bf4c237836a0f3c6731946c7a4aea68aa74dd"),
        SILENCE("silence-1s", RATE, null);

        final String id, hash;
        final int frames;
        Input(String id, int frames, String hash) {
            this.id=id;
            this.frames=frames;
            this.hash=hash;
        }

        byte[] read(AssetManager assets) throws IOException, NoSuchAlgorithmException {
            if (this==SILENCE) return new byte[RATE*2];
            int expected=44+2*frames;
            ByteArrayOutputStream bytes=new ByteArrayOutputStream(expected);
            try (InputStream wav=assets.open(ROOT+"wav/"+id+".wav", AssetManager.ACCESS_STREAMING)) {
                byte[] buffer=new byte[8192];
                int n;
                while ((n=wav.read(buffer))!=-1) {
                    if (n<=0 || n>expected-bytes.size()) throw new IOException("WAV length");
                    bytes.write(buffer,0,n);
                }
            }
            byte[] data=bytes.toByteArray();
            if (data.length!=expected || !hash.equals(hex(MessageDigest.getInstance("SHA-256").digest(data))))
                throw new IOException("WAV identity");
            return Arrays.copyOfRange(data,44,expected);
        }
    }

    private static String hex(byte[] bytes) {
        StringBuilder text=new StringBuilder(2*bytes.length);
        for (byte b:bytes) text.append(Character.forDigit((b&255)>>>4,16)).append(Character.forDigit(b&15,16));
        return text.toString();
    }

    private static Bundle blocked(String why) {
        Bundle out=new Bundle();
        out.putString("status","BLOCKED");
        out.putString("result",why);
        return out;
    }

    // Invoked by the fixed Full-only test dispatcher. No target Context needed.
    public static Bundle run(AssetManager assets,String model,String flow,String fixture) {
        Profile profile=null;
        for (Profile p:Profile.values()) if (p.id.equals(model)) profile=p;
        Input input=null;
        for (Input i:Input.values()) if (i.id.equals(fixture)) input=i;
        if (profile==null || input==null || !("file".equals(flow)||"stream".equals(flow)))
            return blocked("Explicit allow-listed profile, flow and fixture required");
        try {
            byte[] bytes=input.read(assets);
            profile.verify(assets);
            Bundle out=new Bundle();
            out.putString("profile",profile.id);
            out.putString("flow",flow);
            out.putString("fixture",input.id);
            out.putString("pcmSha256",hex(MessageDigest.getInstance("SHA-256").digest(bytes)));
            out.putString("modelSha256",String.join(",",profile.hashes));
            out.putString("modelType",profile.type);
            out.putInt("frames",input.frames);
            out.putInt("tailSamples",profile.tail);

            OnlineRecognizerConfig config=new OnlineRecognizerConfig();
            // Report a change to the actual Java defaults rather than silently
            // compensating for a production/file mismatch inside the test.
            if (config.getFeatConfig().getSampleRate()!=RATE || config.getFeatConfig().getFeatureDim()!=80
                    || config.getFeatConfig().getDither()!=0)
                return blocked("Unexpected Android feature defaults");
            out.putString("features","16000 Hz, 80 bins, dither 0");
            OnlineModelConfig selected=config.getModelConfig();
            selected.getTransducer().setEncoder(profile.path(0));
            selected.getTransducer().setDecoder(profile.path(1));
            selected.getTransducer().setJoiner(profile.path(2));
            selected.setTokens(profile.path(3));
            selected.setModelType(profile.type);
            selected.setNumThreads(2);
            selected.setProvider("cpu");
            config.setEnableEndpoint(false);
            config.setDecodingMethod("modified_beam_search");
            config.setMaxActivePaths(4);
            long before=SystemClock.elapsedRealtime();
            OnlineRecognizer recognizer=new OnlineRecognizer(assets,config);
            try {
                out.putLong("loadMs",SystemClock.elapsedRealtime()-before);
                short[] pcm=new short[input.frames];
                ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN).asShortBuffer().get(pcm);
                new Session(recognizer,pcm,out).decode("stream".equals(flow),profile.tail);
            } finally {
                recognizer.release();
            }
            assessReplay(out);
            return out;
        } catch (FileNotFoundException unavailable) {
            return blocked("Missing test APK asset");
        } catch (IOException | NoSuchAlgorithmException invalid) {
            return blocked("Test asset unavailable or identity mismatch");
        } catch (LinkageError | OutOfMemoryError | RuntimeException unavailable) {
            return blocked("Test decoder unavailable: "+unavailable.getClass().getSimpleName());
        }
    }

    // Fixture-level checks only. Never alter decoder output, including known
    // false positives in unguarded file flows. This is not an editor policy.
    static void assessReplay(Bundle out) {
        String raw=out.getString("raw");
        boolean negative=switch (out.getString("fixture")) {
            case "silence-1s","synthetic-pulse","synthetic-tone" -> true;
            case "public-zh","public-en","public-mixed" -> false;
            default -> throw new IllegalArgumentException("Unknown replay fixture");
        };
        boolean preview=out.getInt("firstPreviewFrame")!=-1
                || !out.getString("firstPreview").isEmpty() || !out.getString("lastPreview").isEmpty();
        boolean failed=negative ? preview || !raw.isEmpty() : isBlank(raw);
        out.putString("screen",negative?"negative-empty":"speech-present");
        out.putString("status",failed?"FAIL":"PASS");
        out.putString("result",!failed?"Single offline test-asset replay completed":
                negative?"Unexpected preview or transcript for non-speech":"Empty speech transcript");
        out.putString("accuracy","NOT_RUN");
    }

    private static boolean isBlank(String text) {
        for (int i=0;i<text.length();++i) {
            char c=text.charAt(i);
            if (!Character.isWhitespace(c) && !Character.isSpaceChar(c) && c!=0x85) return false;
        }
        return true;
    }

    private static final class Session {
        final OnlineRecognizer decoder;
        final short[] pcm;
        final Bundle receipt;
        OnlineStream stream;
        int through, start, firstFrame=-1;
        String first="", last="";
        long guard;
        boolean blocked;

        Session(OnlineRecognizer decoder, short[] pcm, Bundle receipt) {
            this.decoder=decoder;
            this.pcm=pcm;
            this.receipt=receipt;
        }

        void restart(int offset) {
            OnlineStream old=stream;
            stream=decoder.createStream("");
            if (old!=null) old.release();
            start=through=offset;
        }

        void drain() { while (decoder.isReady(stream)) decoder.decode(stream); }

        void feed(int end,boolean chunks) {
            while (through<end) {
                int n=chunks?Math.min(BLOCK,end-through):end-through;
                float[] samples=new float[n];
                for (int i=0;i<n;++i) samples[i]=pcm[through+i]/32768f;
                stream.acceptWaveform(samples,RATE);
                through+=n;
                if (chunks) drain();
            }
        }

        boolean capture() {
            guard=NativeBridge.createToneGuard();
            if (guard==0) throw new IllegalStateException("tone guard unavailable");
            for (int begin=0;begin<pcm.length;begin+=BLOCK) {
                int limit=Math.min(begin+BLOCK,pcm.length);
                short[] part=Arrays.copyOfRange(pcm,begin,limit);
                int decision=NativeBridge.observeTone(guard,part,part.length);
                blocked=decision==-1;
                if (decision>0) restart(decision);
                feed(NativeBridge.decodableToneEnd(guard),true);
                // Sample at every block, independent of device UI scheduling.
                last=decision<0?"":decoder.getResult(stream).getText().trim();
                if (firstFrame<0 && !last.isEmpty()) {
                    firstFrame=limit;
                    first=last;
                }
            }
            int end=NativeBridge.endTone(guard);
            if (blocked || end-start<BLOCK) return false;
            if (end<through) restart(start);
            feed(end,true);
            return true;
        }

        void decode(boolean streaming,int tail) {
            long before=SystemClock.elapsedRealtime();
            try {
                restart(0);
                boolean accepted=true;
                if (streaming) accepted=capture();
                else feed(pcm.length,false);
                long released=SystemClock.elapsedRealtime();
                String text="";
                if (accepted) {
                    // OfflineVoice.transcribe and CaptureDecoder.finish both
                    // signal end after padding and before their last drain.
                    stream.acceptWaveform(new float[tail],RATE);
                    stream.inputFinished();
                    drain();
                    text=decoder.getResult(stream).getText();
                }
                long done=SystemClock.elapsedRealtime();
                receipt.putLong("decodeMs",done-before);
                receipt.putLong("finishMs",done-released);
                receipt.putBoolean("accepted",accepted);
                receipt.putInt("firstPreviewFrame",firstFrame);
                receipt.putString("firstPreview",first);
                receipt.putString("lastPreview",last);
                receipt.putString("raw",text);
                receipt.putString("trimmed",text.trim());
                receipt.putString("numbers",VoiceNumberFormat.apply(text.trim()));
            } finally {
                try { if (stream!=null) stream.release(); }
                finally { if (guard!=0) NativeBridge.destroyToneGuard(guard); }
            }
        }
    }
}
