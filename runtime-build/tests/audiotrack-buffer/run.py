#!/usr/bin/env python3
"""Compile the real AudioTrack ByteBuffer overload with a recording test sink."""
import pathlib, re, sys, tempfile, subprocess
source = pathlib.Path(sys.argv[1]).read_text()
m = re.search(r"(?ms)^\s*public int write\(ByteBuffer audioData, int sizeInBytes, int writeMode\) \{.*?^\t\}", source)
if not m:
    raise SystemExit("AudioTrack ByteBuffer overload not found")
prefix = """
import java.nio.ByteBuffer;import java.util.Arrays;
public final class AudioTrackBufferMethod {
 static final int ERROR_BAD_VALUE=-2,WRITE_BLOCKING=0,WRITE_NON_BLOCKING=1;
 int calls=0;Integer nextResult=null;byte[] last;
 int write(byte[] bytes,int off,int len,int mode){calls++;last=Arrays.copyOfRange(bytes,off,off+len);return nextResult==null?len:nextResult;}
"""
with tempfile.TemporaryDirectory() as tmp:
    path = pathlib.Path(tmp)
    (path/"AudioTrackBufferMethod.java").write_text(prefix+m.group()+"\n}\n")
    fixture = pathlib.Path(__file__).with_name("BufferContractTest.java")
    subprocess.run(["javac", "-d", tmp, str(path/"AudioTrackBufferMethod.java"), str(fixture)], check=True)
    subprocess.run(["java", "-cp", tmp, "BufferContractTest"], check=True)
