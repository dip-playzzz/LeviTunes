package com.levitunes.yt;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.UnsupportedEncodingException;
import java.net.URLDecoder;
import java.net.URLEncoder;
import java.nio.charset.Charset;

/**
 * Stand-ins for Java library methods that only exist on newer Android
 * releases (API 33+). tools/CompatPatcher rewrites calls to the originals in
 * NewPipeExtractor and its dependencies so they land here instead; without
 * this, older phones fail with NoSuchMethodError.
 */
public final class Compat {
    private Compat() {}

    public static String urlEncode(String s, Charset cs) {
        try {
            return URLEncoder.encode(s, cs.name());
        } catch (UnsupportedEncodingException e) {
            throw new IllegalStateException(e);
        }
    }

    public static String urlDecode(String s, Charset cs) {
        try {
            return URLDecoder.decode(s, cs.name());
        } catch (UnsupportedEncodingException e) {
            throw new IllegalStateException(e);
        }
    }

    public static byte[] readAllBytes(InputStream in) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[8192];
        int n;
        while ((n = in.read(buf)) >= 0) out.write(buf, 0, n);
        return out.toByteArray();
    }

    public static long transferTo(InputStream in, OutputStream out) throws IOException {
        byte[] buf = new byte[8192];
        long total = 0;
        int n;
        while ((n = in.read(buf)) >= 0) {
            out.write(buf, 0, n);
            total += n;
        }
        return total;
    }
}
