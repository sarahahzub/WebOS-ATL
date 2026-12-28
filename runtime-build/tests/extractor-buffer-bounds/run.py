import pathlib, re, subprocess, sys
source=pathlib.Path(sys.argv[1]).read_text()
m=re.search(r"(?ms)^\s*public int readSampleData\(ByteBuffer byteBuf, int offset\) \{.*?^\t\}",source)
if not m: raise SystemExit("readSampleData missing")
d=pathlib.Path(sys.argv[2]); d.mkdir(parents=True,exist_ok=True)
(d/"ExtractorFixture.java").write_text("""import java.nio.*;
class ExtractorFixture {
 long h=1; long[] info={0,0,4,0}; int calls; boolean available=true;
 boolean current(){return available;}
 int nRead(long handle, ByteBuffer buf, byte[] arr, int off, int cap){
  calls++; if(off<0 || cap<4) return -1;
  if(buf!=null){ByteBuffer x=buf.duplicate(); x.clear(); for(int i=0;i<4;i++)x.put(off+i,(byte)(i+1));}
  else for(int i=0;i<4;i++)arr[off+i]=(byte)(i+1);
  return 4;
 }
"""+m.group()+"\n}\n")
subprocess.run(["javac","-d",str(d),str(d/"ExtractorFixture.java"),str(pathlib.Path(__file__).with_name("ExtractorBoundsTest.java"))],check=True)
subprocess.run(["java","-cp",str(d),"ExtractorBoundsTest"],check=True)
