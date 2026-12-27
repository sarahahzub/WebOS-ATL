import java.nio.ByteBuffer;
import java.util.Arrays;
public final class BufferContractTest {
 static int pass,fail;static void check(boolean b,String n){if(b){System.out.println("PASS "+n);pass++;}else{System.out.println("FAIL "+n);fail++;}}
 static void invalid(ByteBuffer b,int size,int mode,String label){ AudioTrackBufferMethod m=new AudioTrackBufferMethod();int pos=b==null?-1:b.position();try{int n=m.write(b,size,mode);check(n==-2&&m.calls==0&&(b==null||b.position()==pos),label);}catch(RuntimeException e){check(false,label+" threw "+e.getClass().getSimpleName());}}
 public static void main(String[] args){
  invalid(null,2,0,"null rejected without sink write");
  invalid(ByteBuffer.allocateDirect(8),-1,0,"negative direct size rejected");
  ByteBuffer heap=ByteBuffer.allocate(16);heap.position(2);heap.limit(6);invalid(heap,8,0,"heap size beyond limit rejected");
  ByteBuffer direct=ByteBuffer.allocateDirect(16);direct.position(2);direct.limit(6);invalid(direct,8,0,"direct size beyond limit rejected");
  invalid(ByteBuffer.allocate(8),4,99,"unknown write mode rejected");
  AudioTrackBufferMethod m=new AudioTrackBufferMethod();ByteBuffer b=ByteBuffer.wrap(new byte[]{1,2,3,4,5,6});b.position(2);m.nextResult=2;check(m.write(b,4,1)==2&&b.position()==4&&Arrays.equals(m.last,new byte[]{3,4,5,6}),"heap partial write advances by actual bytes");
  AudioTrackBufferMethod n=new AudioTrackBufferMethod();ByteBuffer db=ByteBuffer.allocateDirect(8);db.put(new byte[]{1,2,3,4,5,6});db.flip();db.position(1);n.nextResult=3;check(n.write(db,4,0)==3&&db.position()==4&&Arrays.equals(n.last,new byte[]{2,3,4,5}),"direct partial write returns real count");
  AudioTrackBufferMethod z=new AudioTrackBufferMethod();ByteBuffer rb=ByteBuffer.wrap(new byte[]{1,2,3,4}).asReadOnlyBuffer();rb.position(1);z.nextResult=-6;check(z.write(rb,2,1)==-6&&rb.position()==1,"error preserves read-only position");
  AudioTrackBufferMethod q=new AudioTrackBufferMethod();ByteBuffer slice=ByteBuffer.wrap(new byte[]{9,8,7,6,5});slice.position(2);slice=slice.slice();q.nextResult=2;check(q.write(slice,2,0)==2&&slice.position()==2&&Arrays.equals(q.last,new byte[]{7,6}),"array offset preserved");
  AudioTrackBufferMethod e=new AudioTrackBufferMethod();ByteBuffer empty=ByteBuffer.allocateDirect(0);e.nextResult=0;check(e.write(empty,0,1)==0&&empty.position()==0,"empty write permitted");
  AudioTrackBufferMethod zh=new AudioTrackBufferMethod();ByteBuffer hb=ByteBuffer.allocate(8);hb.position(2);zh.nextResult=0;
  check(zh.write(hb,4,1)==0&&hb.position()==2&&zh.calls==1,"full heap sink returns zero without advancing");
  AudioTrackBufferMethod zd=new AudioTrackBufferMethod();ByteBuffer nonempty=ByteBuffer.allocateDirect(8);nonempty.position(2);zd.nextResult=0;
  check(zd.write(nonempty,4,1)==0&&nonempty.position()==2&&zd.calls==1,"full direct sink returns zero without advancing");
  System.out.println("passed="+pass+" failed="+fail);if(fail>0)System.exit(1);
 }
}
