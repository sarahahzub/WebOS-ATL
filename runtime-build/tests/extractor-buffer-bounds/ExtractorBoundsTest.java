import java.nio.*;
public class ExtractorBoundsTest {
 static int pass, fail;
 static void check(String n, Runnable r){try{r.run();pass++;System.out.println("PASS "+n);}catch(Throwable t){fail++;System.out.println("FAIL "+n+": "+t);}}
 static void yes(boolean b){if(!b)throw new AssertionError();}
 static void reject(ByteBuffer b,int off,Class<? extends Throwable> type){
  ExtractorFixture f=new ExtractorFixture();
  try{f.readSampleData(b,off);throw new AssertionError("not rejected");}catch(Throwable t){yes(type.isInstance(t));}
  yes(f.calls==0);
 }
 static void valid(ByteBuffer b,int off){
  ExtractorFixture f=new ExtractorFixture();
  yes(f.readSampleData(b,off)==4); yes(f.calls==1); yes(b.position()==off&&b.limit()==off+4);yes(b.get(off+3)==4);
 }
 public static void main(String[] args){
  check("negative offset never reaches native",()->reject(ByteBuffer.allocateDirect(12),-1,IllegalArgumentException.class));
  check("offset beyond capacity rejected",()->reject(ByteBuffer.allocate(12),13,IllegalArgumentException.class));
  check("null rejected before native",()->reject(null,0,NullPointerException.class));
  check("read-only direct rejected",()->reject(ByteBuffer.allocateDirect(12).asReadOnlyBuffer(),0,ReadOnlyBufferException.class));
  check("read-only heap rejected",()->reject(ByteBuffer.allocate(12).asReadOnlyBuffer(),0,ReadOnlyBufferException.class));
  check("direct with existing narrow limit",()->{ByteBuffer b=ByteBuffer.allocateDirect(12);b.limit(2);valid(b,4);});
  check("heap with existing narrow limit",()->{ByteBuffer b=ByteBuffer.allocate(12);b.limit(2);valid(b,4);});
  check("heap slice",()->{ByteBuffer b=ByteBuffer.allocate(20);b.position(3);valid(b.slice(),2);});
  check("direct normal",()->valid(ByteBuffer.allocateDirect(12),2));
  check("insufficient space",()->{ExtractorFixture f=new ExtractorFixture();yes(f.readSampleData(ByteBuffer.allocate(5),2)==-1&&f.calls==0);});
  check("end of stream",()->{ExtractorFixture f=new ExtractorFixture();f.available=false;yes(f.readSampleData(ByteBuffer.allocate(12),0)==-1&&f.calls==0);});
  System.out.println(pass+" passed, "+fail+" failed");if(fail!=0)System.exit(1);
 }
}
