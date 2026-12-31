"""Writes stand-ins for the LWJGL classes that a jar uses: each method only notes its call (Log.java).

make_stubs.py GAME.jar FOLDER. Only names and types are read from the jar."""
import struct
import sys
import zipfile
from collections import defaultdict
from pathlib import Path

LETTERS = {"I": "int", "J": "long", "F": "float", "D": "double", "Z": "boolean", "C": "char", "V": "void", "B": "byte", "S": "short"}
WHOLE = {           # classes with objects
    "org/lwjgl/LWJGLException": "public class LWJGLException extends Exception { public LWJGLException(String s) { super(s); } }",
    "org/lwjgl/opengl/DisplayMode": "public class DisplayMode { int w, h; public DisplayMode(int w, int h) { this.w = w; this.h = h; } public int getWidth() { return w; } public int getHeight() { return h; } }",
    "org/lwjgl/opengl/PixelFormat": "public class PixelFormat { public PixelFormat withDepthBits(int n) { return this; } }",
    "org/lwjgl/input/Cursor": "public class Cursor { public Cursor(int a, int b, int c, int d, int e, java.nio.IntBuffer f, java.nio.IntBuffer g) {} }",
    "org/lwjgl/opengl/ContextCapabilities": "public class ContextCapabilities { public boolean GL_ARB_multitexture, GL_ARB_occlusion_query, GL_ARB_vertex_buffer_object, GL_NV_fog_distance, OpenGL13; }",
}
ANSWERS = {
    "createByteBuffer": "return java.nio.ByteBuffer.allocateDirect(a0).order(java.nio.ByteOrder.nativeOrder());",
    "createFloatBuffer": "return createByteBuffer(4 * a0).asFloatBuffer();", "createIntBuffer": "return createByteBuffer(4 * a0).asIntBuffer();",
    "getCapabilities": "return new ContextCapabilities();", "getDesktopDisplayMode": "return new DisplayMode(640, 480);", "getDisplayMode": "return new DisplayMode(640, 480);",
    "isActive": "return true;", "glGenLists": "org.lwjgl.Log.lists += a0; return org.lwjgl.Log.lists - a0 + 1;",
    "glGenTextures": "for (int i = a0.position(); i < a0.limit(); i++) a0.put(i, ++org.lwjgl.Log.textures);", "glGetString": 'return "stub";', "gluErrorString": 'return "";',
    "getVersion": 'return "2.4.2";', "getKeyName": 'return "K" + a0;', "update": 'org.lwjgl.Log.frame("update");', "swapBuffers": 'org.lwjgl.Log.frame("swapBuffers");',
}


def constants(data):
    count, at, i = struct.unpack(">H", data[8:10])[0], 10, 1
    pool = [None] * count
    while i < count:
        tag = data[at]
        at += 1
        if tag == 1:
            n = struct.unpack(">H", data[at:at + 2])[0]
            pool[i] = data[at + 2:at + 2 + n].decode("utf-8", "replace")
            at += 2 + n
        elif tag in (7, 8, 16):
            pool[i] = (tag, struct.unpack(">H", data[at:at + 2])[0])
            at += 2
        elif tag == 15:
            at += 3
        elif tag in (5, 6):
            at += 8
            i += 1
        else:
            pool[i] = (tag, *struct.unpack(">HH", data[at:at + 4]))
            at += 4
        i += 1
    return pool


def used(jar):
    """{class: {(method, descriptor)}} of org.lwjgl."""
    found = defaultdict(set)
    with zipfile.ZipFile(jar) as z:
        for name in z.namelist():
            if name.endswith(".class"):
                pool = constants(z.read(name))
                for e in pool:
                    if isinstance(e, tuple) and e[0] in (9, 10, 11):
                        owner = pool[pool[e[1]][1]]
                        if owner.startswith("org/lwjgl/"):
                            found[owner].add((pool[pool[e[2]][1]], pool[pool[e[2]][2]]) if e[0] != 9 else None)
    return {k: sorted(v - {None}) for k, v in found.items()}


def types(text):
    out = []
    while text:
        n = len(text) - len(text.lstrip("["))
        text = text[n:]
        if text[0] == "L":
            name, text = text[1:].split(";", 1)
            name = name.replace("/", ".")
        else:
            name, text = LETTERS[text[0]], text[1:]
        out.append(name + "[]" * n)
    return out


def write(jar, folder):
    for owner, methods in used(jar).items():
        package, name = owner.rsplit("/", 1)
        text = f"package {package.replace('/', '.')};\n"
        if owner in WHOLE:
            text += WHOLE[owner] + "\n"
        else:
            text += f"public class {name} {{\n"
            for method, descriptor in methods:
                takes, gives = descriptor[1:].split(")")
                takes, gives = types(takes), types(gives)[0]
                note = "" if name == "BufferUtils" else f'org.lwjgl.Log.call("{name}.{method}"{"".join(f", a{i}" for i in range(len(takes)))}); '
                rest = 'throw new org.lwjgl.LWJGLException("no sound");' if owner == "org/lwjgl/openal/AL" and method == "create" else ANSWERS.get(method) or (
                    "" if gives == "void" else "return false;" if gives == "boolean" else "return null;" if "." in gives else "return 0;")
                fails = " throws org.lwjgl.LWJGLException" if method == "create" else ""
                text += f"    public static {gives} {method}({', '.join(f'{t} a{i}' for i, t in enumerate(takes))}){fails} {{ {note}{rest} }}\n"
            text += "}\n"
        path = Path(folder) / f"{owner}.java"
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, "utf-8", newline="\n")


if __name__ == "__main__":
    write(*sys.argv[1:])
