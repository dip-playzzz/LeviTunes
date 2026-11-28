package com.levitunes.yt;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.UnsupportedEncodingException;
import java.net.URLDecoder;
import java.net.URLEncoder;
import java.nio.charset.Charset;
import java.util.ArrayList;
import java.util.Collection;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.NoSuchElementException;
import java.util.Objects;
import java.util.Optional;
import java.util.Set;
import java.util.function.BinaryOperator;
import java.util.function.Function;
import java.util.function.Predicate;
import java.util.function.Supplier;
import java.util.stream.Collector;
import java.util.stream.Collectors;
import java.util.stream.Stream;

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

    // ---- java.util.stream / collections (Java 10-16, API 33+) ----

    public static <T> Collector<T, ?, List<T>> toUnmodifiableList() {
        return Collectors.collectingAndThen(Collectors.toList(),
                Collections::unmodifiableList);
    }

    public static <T> Collector<T, ?, Set<T>> toUnmodifiableSet() {
        return Collectors.collectingAndThen(Collectors.toSet(),
                Collections::unmodifiableSet);
    }

    public static <T, K, U> Collector<T, ?, Map<K, U>> toUnmodifiableMap(
            Function<? super T, ? extends K> key,
            Function<? super T, ? extends U> value) {
        return Collectors.collectingAndThen(Collectors.toMap(key, value),
                Collections::unmodifiableMap);
    }

    public static <T, K, U> Collector<T, ?, Map<K, U>> toUnmodifiableMap(
            Function<? super T, ? extends K> key,
            Function<? super T, ? extends U> value,
            BinaryOperator<U> merge) {
        return Collectors.collectingAndThen(Collectors.toMap(key, value, merge),
                Collections::unmodifiableMap);
    }

    public static <T> List<T> streamToList(Stream<T> stream) {
        return Collections.unmodifiableList(
                new ArrayList<>(stream.collect(Collectors.toList())));
    }

    public static <T> Stream<T> optionalStream(Optional<T> o) {
        return o.isPresent() ? Stream.of(o.get()) : Stream.empty();
    }

    public static boolean optionalIsEmpty(Optional<?> o) {
        return !o.isPresent();
    }

    public static <T> T optionalOrElseThrow(Optional<T> o) {
        if (!o.isPresent()) throw new NoSuchElementException("No value present");
        return o.get();
    }

    public static <T> T requireNonNullElse(T obj, T defaultObj) {
        return obj != null ? obj : Objects.requireNonNull(defaultObj, "defaultObj");
    }

    public static <T> T requireNonNullElseGet(T obj, Supplier<? extends T> supplier) {
        if (obj != null) return obj;
        return Objects.requireNonNull(
                Objects.requireNonNull(supplier, "supplier").get(), "supplier.get()");
    }

    @SuppressWarnings("unchecked")
    public static <E> List<E> listCopyOf(Collection<? extends E> c) {
        return Collections.unmodifiableList(new ArrayList<E>(c));
    }

    public static <E> Set<E> setCopyOf(Collection<? extends E> c) {
        return Collections.unmodifiableSet(new HashSet<E>(c));
    }

    public static <K, V> Map<K, V> mapCopyOf(Map<? extends K, ? extends V> m) {
        return Collections.unmodifiableMap(new HashMap<K, V>(m));
    }

    public static <T> Predicate<T> predicateNot(Predicate<? super T> target) {
        @SuppressWarnings("unchecked")
        Predicate<T> p = (Predicate<T>) Objects.requireNonNull(target).negate();
        return p;
    }

    public static boolean charSequenceIsEmpty(CharSequence cs) {
        return cs.length() == 0;
    }
}
