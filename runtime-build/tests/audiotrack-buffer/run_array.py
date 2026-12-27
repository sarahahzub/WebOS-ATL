#!/usr/bin/env python3
"""Exercise the actual AudioTrack explicit-mode array overloads with a recording sink."""
import pathlib, re, sys, tempfile, subprocess
source = pathlib.Path(sys.argv[1]).read_text()
methods = []
for kind in ("byte", "short", "float"):
    m = re.search(r"(?ms)^\s*public int write\("+kind+r"\[\] audioData, int [^,]+, int [^,]+, int writeMode\) \{.*?^\t\}", source)
    if not m:
        raise SystemExit(kind+" overload missing")
    methods.append(m.group())
prefix = """
public final class AudioTrackArrayMethods {
 static final int ERROR_BAD_VALUE=-2,ERROR_INVALID_OPERATION=-3,WRITE_BLOCKING=0,WRITE_NON_BLOCKING=1,ENCODING_PCM_FLOAT=4;
 int calls=0,sinkMode=-1,write_nonblocking=0,audioFormat=4,inChannels=2;
 int write(byte[] bytes,int off,int len){calls++;sinkMode=write_nonblocking;return len;}
 int write(short[] bytes,int off,int len){calls++;sinkMode=write_nonblocking;return len;}
 short[] convertFrames(float[] f,short[] s,int off,int frames){return new short[frames*2];}
 int writeNative(short[] o,int n){calls++;sinkMode=write_nonblocking;return n;}
"""
with tempfile.TemporaryDirectory() as tmp:
    path=pathlib.Path(tmp)
    (path/"AudioTrackArrayMethods.java").write_text(prefix+"\n".join(methods)+"\n}\n")
    fixture=pathlib.Path(__file__).with_name("ArrayModeContractTest.java")
    subprocess.run(["javac","-d",tmp,str(path/"AudioTrackArrayMethods.java"),str(fixture)],check=True)
    subprocess.run(["java","-cp",tmp,"ArrayModeContractTest"],check=True)
