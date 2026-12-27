public final class ArrayModeContractTest {
 static int pass,fail;static void check(boolean b,String n){if(b){System.out.println("PASS "+n);pass++;}else{System.out.println("FAIL "+n);fail++;}}
 public static void main(String[] args){
  AudioTrackArrayMethods b=new AudioTrackArrayMethods();
  check(b.write(new byte[8],0,4,99)==-2&&b.calls==0,"invalid byte mode never enters sink");
  AudioTrackArrayMethods s=new AudioTrackArrayMethods();
  check(s.write(new short[8],0,4,99)==-2&&s.calls==0,"invalid short mode never enters sink");
  AudioTrackArrayMethods f=new AudioTrackArrayMethods();
  check(f.write(new float[8],0,4,99)==-2&&f.calls==0,"invalid float mode never enters sink");
  AudioTrackArrayMethods nb=new AudioTrackArrayMethods();
  check(nb.write(new byte[8],0,4,1)==4&&nb.calls==1&&nb.sinkMode==1&&nb.write_nonblocking==0,"byte nonblocking flag passed and cleared");
  AudioTrackArrayMethods ns=new AudioTrackArrayMethods();
  check(ns.write(new short[8],0,4,0)==4&&ns.calls==1&&ns.sinkMode==0,"short blocking flag preserved");
  AudioTrackArrayMethods nf=new AudioTrackArrayMethods();
  check(nf.write(new float[8],0,4,1)==4&&nf.calls==1&&nf.sinkMode==1&&nf.write_nonblocking==0,"float nonblocking flag passed and cleared");
  System.out.println("passed="+pass+" failed="+fail);if(fail>0)System.exit(1);
 }
}
