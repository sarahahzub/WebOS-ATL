#!/usr/bin/env python3
"""natives.py ATL_SOURCE: the Java methods marked native that have no C function. Calling one throws UnsatisfiedLinkError.

A method that nothing calls yet is listed in KNOWN; anything else that is missing makes this fail."""
import os, re, sys

KNOWN = {  # class: why it does not matter
    'android/atl/SkiaCanvas': 'registered by libatlskia.so',
    'android/content/res/AssetManager': 'hidden, not called', 'android/content/res/StringBlock': 'not used', 'android/content/res/XmlBlock': 'not used',
    'android/database/sqlite/SQLiteConnection': 'hidden', 'android/database/sqlite/SQLiteDebug': 'hidden',
    'android/graphics/BitmapFactory': 'not called', 'android/graphics/BlendModeColorFilter': 'not called', 'android/graphics/PorterDuffColorFilter': 'not called',
    'android/graphics/SweepGradient': 'not called', 'android/hardware/usb/UsbDeviceConnection': 'registered by android_hardware_usb.c',
    'android/os/Process': 'hidden', 'android/os/SystemClock': 'hidden', 'android/os/Trace': 'tracing is off',
    'android/view/KeyCharacterMap': 'not called', 'android/view/MotionEvent': 'hidden, or for events with a history',
    'com/google/android/gles_jni/GLImpl': 'queries and arrays in fixed point, matrix palettes',
}
MUST = {'com/google/android/gles_jni/GLImpl': r'gl(Gen|Bind|Delete)Buffers?$|gl(?!Get)\w+f$|_glGetString', 'android/os/Process': r'sendSignal|readProcLines'}


def files(root, ends):
    for d, _, names in os.walk(root):
        if 'generated_headers' not in d:
            for n in names:
                if n.endswith(ends):
                    yield os.path.join(d, n)


def missing(src):
    c = set()
    for f in files(os.path.join(src, 'api-impl-jni'), ('.c', '.cpp', '.h')):
        text = open(f, errors='replace').read()
        c |= set(re.findall(r'\bJava_\w+', text))
        for suffix in re.findall(r'^NAMES\((\w+),', text, re.M):
            c |= {'Java_com_google_android_gles_1jni_GLImpl_gl' + v + suffix for v in ('Gen', 'Delete')}
    base = os.path.join(src, 'api-impl')
    for f in files(base, '.java'):
        text = re.sub(r'/\*.*?\*/|//[^\n]*', '', open(f, errors='replace').read(), flags=re.S)
        cls = os.path.relpath(f, base)[:-5]
        pre = 'Java_' + cls.replace('_', '_1').replace('/', '_')
        for name in re.findall(r'\bnative\b[^;(){}=]*?\b(\w+)\s*\([^)]*\)\s*(?:throws [\w., ]+)?;', text):
            n = name.replace('_', '_1')
            if not any(x == pre + '_' + n or x.startswith(pre + '_' + n + '__') or re.fullmatch(re.escape(pre) + r'_00024\w*_' + re.escape(n) + r'(__\w+)?', x) for x in c):
                yield cls, name


bad = 0
for cls, name in sorted(set(missing(os.path.join(sys.argv[1], 'src')))):
    if cls not in KNOWN or re.search(MUST.get(cls, '$^'), name):
        print('no C function:', cls, name)
        bad += 1
print('FAIL' if bad else 'PASS')
sys.exit(bad > 0)
