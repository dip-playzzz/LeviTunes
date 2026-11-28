import java.io.*;
import java.nio.file.*;
import java.util.*;
import java.util.jar.*;
import javax.xml.parsers.SAXParserFactory;
import org.objectweb.asm.*;
import org.xml.sax.Attributes;
import org.xml.sax.helpers.DefaultHandler;

/**
 * Rewrites calls to Java library methods that are missing on older Android
 * versions so they point at com.levitunes.yt.Compat instead.
 *
 * usage: java -cp asm.jar:. CompatPatcher [--api-versions api-versions.xml
 *            --max-api N] <outDir> <in.jar>...
 *
 * With --api-versions, calls into java/* that are newer than API N (or absent
 * from Android altogether) and were NOT rewritten are listed, so remaining
 * NoSuchMethodError candidates show up in the build log instead of on phones.
 */
public class CompatPatcher {
    private static final String COMPAT = "com/levitunes/yt/Compat";

    // owner.name+desc -> {replacement name, replacement desc}
    private static final Map<String, String[]> REWRITES = new HashMap<>();
    private static void rule(String owner, String name, String desc,
                             String shim, String shimDesc) {
        REWRITES.put(owner + "." + name + desc, new String[]{shim, shimDesc});
    }
    static {
        final String CS = "Ljava/nio/charset/Charset;";
        final String STR = "Ljava/lang/String;";
        rule("java/net/URLEncoder", "encode", "(" + STR + CS + ")" + STR,
                "urlEncode", "(" + STR + CS + ")" + STR);
        rule("java/net/URLDecoder", "decode", "(" + STR + CS + ")" + STR,
                "urlDecode", "(" + STR + CS + ")" + STR);
        rule("java/io/InputStream", "readAllBytes", "()[B",
                "readAllBytes", "(Ljava/io/InputStream;)[B");
        rule("java/io/InputStream", "transferTo", "(Ljava/io/OutputStream;)J",
                "transferTo", "(Ljava/io/InputStream;Ljava/io/OutputStream;)J");

        final String COLL = "Ljava/util/stream/Collector;";
        final String FN = "Ljava/util/function/Function;";
        rule("java/util/stream/Collectors", "toUnmodifiableList", "()" + COLL,
                "toUnmodifiableList", "()" + COLL);
        rule("java/util/stream/Collectors", "toUnmodifiableSet", "()" + COLL,
                "toUnmodifiableSet", "()" + COLL);
        rule("java/util/stream/Collectors", "toUnmodifiableMap",
                "(" + FN + FN + ")" + COLL, "toUnmodifiableMap", "(" + FN + FN + ")" + COLL);
        rule("java/util/stream/Collectors", "toUnmodifiableMap",
                "(" + FN + FN + "Ljava/util/function/BinaryOperator;)" + COLL,
                "toUnmodifiableMap",
                "(" + FN + FN + "Ljava/util/function/BinaryOperator;)" + COLL);
        rule("java/util/stream/Stream", "toList", "()Ljava/util/List;",
                "streamToList", "(Ljava/util/stream/Stream;)Ljava/util/List;");
        rule("java/util/Optional", "stream", "()Ljava/util/stream/Stream;",
                "optionalStream", "(Ljava/util/Optional;)Ljava/util/stream/Stream;");
        rule("java/util/Optional", "isEmpty", "()Z",
                "optionalIsEmpty", "(Ljava/util/Optional;)Z");
        rule("java/util/Optional", "orElseThrow", "()Ljava/lang/Object;",
                "optionalOrElseThrow", "(Ljava/util/Optional;)Ljava/lang/Object;");
        rule("java/util/Objects", "requireNonNullElse",
                "(Ljava/lang/Object;Ljava/lang/Object;)Ljava/lang/Object;",
                "requireNonNullElse",
                "(Ljava/lang/Object;Ljava/lang/Object;)Ljava/lang/Object;");
        rule("java/util/Objects", "requireNonNullElseGet",
                "(Ljava/lang/Object;Ljava/util/function/Supplier;)Ljava/lang/Object;",
                "requireNonNullElseGet",
                "(Ljava/lang/Object;Ljava/util/function/Supplier;)Ljava/lang/Object;");
        rule("java/util/List", "copyOf", "(Ljava/util/Collection;)Ljava/util/List;",
                "listCopyOf", "(Ljava/util/Collection;)Ljava/util/List;");
        rule("java/util/Set", "copyOf", "(Ljava/util/Collection;)Ljava/util/Set;",
                "setCopyOf", "(Ljava/util/Collection;)Ljava/util/Set;");
        rule("java/util/Map", "copyOf", "(Ljava/util/Map;)Ljava/util/Map;",
                "mapCopyOf", "(Ljava/util/Map;)Ljava/util/Map;");
        rule("java/util/function/Predicate", "not",
                "(Ljava/util/function/Predicate;)Ljava/util/function/Predicate;",
                "predicateNot",
                "(Ljava/util/function/Predicate;)Ljava/util/function/Predicate;");
        for (String owner : new String[]{"java/lang/CharSequence",
                "java/lang/StringBuilder", "java/lang/StringBuffer"})
            rule(owner, "isEmpty", "()Z",
                    "charSequenceIsEmpty", "(Ljava/lang/CharSequence;)Z");
    }


    // ---- optional API-level report -------------------------------------
    static final class ApiClass {
        int since = 1;
        List<String> supers = new ArrayList<>();
        Map<String, Integer> methods = new HashMap<>();
    }
    static Map<String, ApiClass> api;
    static int maxApi = 30;
    static final TreeMap<String, String> report = new TreeMap<>();

    static void loadApi(String file) throws Exception {
        api = new HashMap<>();
        SAXParserFactory.newInstance().newSAXParser().parse(new File(file),
                new DefaultHandler() {
                    ApiClass cur;
                    @Override
                    public void startElement(String u, String l, String q, Attributes a) {
                        if (q.equals("class")) {
                            cur = new ApiClass();
                            String since = a.getValue("since");
                            if (since != null) cur.since = Integer.parseInt(since);
                            api.put(a.getValue("name"), cur);
                        } else if (cur != null && (q.equals("extends") || q.equals("implements"))) {
                            cur.supers.add(a.getValue("name"));
                        } else if (cur != null && q.equals("method")) {
                            String since = a.getValue("since");
                            cur.methods.put(a.getValue("name"),
                                    since != null ? Integer.parseInt(since) : cur.since);
                        }
                    }
                });
    }

    // Returns the API level a method became available, or -1 if unknown.
    static int sinceOf(String owner, String key, int depth) {
        ApiClass c = api.get(owner);
        if (c == null || depth > 12) return -1;
        Integer m = c.methods.get(key);
        if (m != null) return m;
        int best = -1;
        for (String sup : c.supers) {
            int v = sinceOf(sup, key, depth + 1);
            if (v >= 0 && (best < 0 || v < best)) best = v;
        }
        return best;
    }

    static void check(String owner, String name, String desc, String caller) {
        if (api == null || !owner.startsWith("java/")) return;
        if (!api.containsKey(owner)) return;
        int v = sinceOf(owner, name + desc, 0);
        if (v < 0) {
            // Constructors/Object methods on interfaces etc. are covered by
            // java/lang/Object; only flag when even that lookup fails.
            if (name.equals("<init>") || sinceOf("java/lang/Object", name + desc, 0) >= 0)
                return;
            report.putIfAbsent(owner + "." + name + desc, "not in Android API  (e.g. " + caller + ")");
        } else if (v > maxApi) {
            report.putIfAbsent(owner + "." + name + desc, "API " + v + "  (e.g. " + caller + ")");
        }
    }

    static int patched;

    static byte[] patchClass(byte[] in) {
        ClassReader reader = new ClassReader(in);
        final String callerName = reader.getClassName();
        ClassWriter writer = new ClassWriter(0);
        reader.accept(new ClassVisitor(Opcodes.ASM9, writer) {
            @Override
            public MethodVisitor visitMethod(int access, String name, String desc,
                                             String sig, String[] ex) {
                MethodVisitor mv = super.visitMethod(access, name, desc, sig, ex);
                return new MethodVisitor(Opcodes.ASM9, mv) {
                    @Override
                    public void visitMethodInsn(int op, String owner, String n,
                                                String d, boolean itf) {
                        String[] r = REWRITES.get(owner + "." + n + d);
                        // The InputStream methods are also reached through
                        // subclasses (FileInputStream.readAllBytes, ...), which
                        // inherit the API-33 method, so match those by name.
                        if (r == null && op == Opcodes.INVOKEVIRTUAL
                                && owner.startsWith("java/io/")) {
                            r = REWRITES.get("java/io/InputStream." + n + d);
                        }
                        if (r != null) {
                            patched++;
                            super.visitMethodInsn(Opcodes.INVOKESTATIC, COMPAT,
                                    r[0], r[1], false);
                            return;
                        }
                        check(owner, n, d, callerName);
                        super.visitMethodInsn(op, owner, n, d, itf);
                    }
                };
            }
        }, 0);
        return writer.toByteArray();
    }

    public static void main(String[] args) throws IOException {
        int first = 0;
        while (first < args.length && args[first].startsWith("--")) {
            if (args[first].equals("--api-versions")) {
                try {
                    loadApi(args[first + 1]);
                } catch (Exception e) {
                    System.out.println("api report disabled: " + e);
                    api = null;
                }
            } else if (args[first].equals("--max-api")) {
                maxApi = Integer.parseInt(args[first + 1]);
            }
            first += 2;
        }
        Path out = Paths.get(args[first]);
        Files.createDirectories(out);
        for (int i = first + 1; i < args.length; i++) {
            Path src = Paths.get(args[i]);
            Path dst = out.resolve(src.getFileName());
            int before = patched;
            try (JarFile jar = new JarFile(src.toFile());
                 JarOutputStream os = new JarOutputStream(Files.newOutputStream(dst))) {
                for (Enumeration<JarEntry> e = jar.entries(); e.hasMoreElements();) {
                    JarEntry entry = e.nextElement();
                    byte[] data;
                    try (InputStream is = jar.getInputStream(entry)) {
                        data = is.readAllBytes();
                    }
                    if (entry.getName().endsWith(".class")
                            && !entry.getName().startsWith("com/levitunes/yt/Compat")) {
                        data = patchClass(data);
                    }
                    JarEntry copy = new JarEntry(entry.getName());
                    os.putNextEntry(copy);
                    os.write(data);
                    os.closeEntry();
                }
            }
            System.out.println("patched " + (patched - before) + " call(s) in " + src.getFileName());
        }
        if (api != null) {
            System.out.println("=== calls newer than API " + maxApi + " still present ("
                    + report.size() + ") ===");
            for (Map.Entry<String, String> e : report.entrySet())
                System.out.println("  " + e.getKey() + "  -> " + e.getValue());
        }
    }
}
