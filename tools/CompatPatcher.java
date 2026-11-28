import java.io.*;
import java.nio.file.*;
import java.util.*;
import java.util.jar.*;
import org.objectweb.asm.*;

/**
 * Rewrites calls to Java library methods that are missing on older Android
 * versions so they point at com.levitunes.yt.Compat instead.
 *
 * usage: java -cp asm.jar:. CompatPatcher <outDir> <in.jar>...
 */
public class CompatPatcher {
    private static final String COMPAT = "com/levitunes/yt/Compat";

    // owner + name + desc -> {static replacement name, replacement desc}
    private static final Map<String, String[]> REWRITES = new HashMap<>();
    static {
        REWRITES.put("java/net/URLEncoder.encode(Ljava/lang/String;Ljava/nio/charset/Charset;)Ljava/lang/String;",
                new String[]{"urlEncode", "(Ljava/lang/String;Ljava/nio/charset/Charset;)Ljava/lang/String;"});
        REWRITES.put("java/net/URLDecoder.decode(Ljava/lang/String;Ljava/nio/charset/Charset;)Ljava/lang/String;",
                new String[]{"urlDecode", "(Ljava/lang/String;Ljava/nio/charset/Charset;)Ljava/lang/String;"});
        REWRITES.put("java/io/InputStream.readAllBytes()[B",
                new String[]{"readAllBytes", "(Ljava/io/InputStream;)[B"});
        REWRITES.put("java/io/InputStream.transferTo(Ljava/io/OutputStream;)J",
                new String[]{"transferTo", "(Ljava/io/InputStream;Ljava/io/OutputStream;)J"});
    }

    static int patched;

    static byte[] patchClass(byte[] in) {
        ClassReader reader = new ClassReader(in);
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
                        if (r != null && (op == Opcodes.INVOKESTATIC
                                || op == Opcodes.INVOKEVIRTUAL)) {
                            patched++;
                            super.visitMethodInsn(Opcodes.INVOKESTATIC, COMPAT,
                                    r[0], r[1], false);
                            return;
                        }
                        super.visitMethodInsn(op, owner, n, d, itf);
                    }
                };
            }
        }, 0);
        return writer.toByteArray();
    }

    public static void main(String[] args) throws IOException {
        Path out = Paths.get(args[0]);
        Files.createDirectories(out);
        for (int i = 1; i < args.length; i++) {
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
    }
}
