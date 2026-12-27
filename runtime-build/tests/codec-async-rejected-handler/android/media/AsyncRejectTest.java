package android.media;
import android.os.Handler;
import java.util.concurrent.TimeUnit;
public final class AsyncRejectTest {
 static int pass,fail;static void check(boolean b,String n){if(b){System.out.println("PASS "+n);pass++;}else{System.out.println("FAIL "+n);fail++;}}
 static void stop(MediaCodec c,MediaCodecAsync a){synchronized(c){a.release();}}
 public static void main(String[] args)throws Exception{
  MediaCodec c=new MediaCodec();c.freeInputBuffers.add(3);c.freeInputBuffers.add(4);Handler h=new Handler();MediaCodecAsync a=new MediaCodecAsync(c,new MediaCodec.Callback(){},h);
  synchronized(c){a.start();}if(!h.attempts.await(2,TimeUnit.SECONDS))throw new AssertionError("no post attempt");Thread.sleep(100);
  synchronized(c){check(c.freeInputBuffers.size()==2&&c.freeInputBuffers.contains(3)&&c.freeInputBuffers.contains(4),"rejected first input callback preserves queued buffers");check(c.outputCalls==0,"reject does not continue dequeuing output");}
  stop(c,a);
  MediaCodec o=new MediaCodec();o.nextOutput=2;Handler h2=new Handler();MediaCodecAsync a2=new MediaCodecAsync(o,new MediaCodec.Callback(){},h2);
  synchronized(o){a2.start();}if(!h2.attempts.await(2,TimeUnit.SECONDS))throw new AssertionError("no output post attempt");Thread.sleep(100);
  synchronized(o){check(o.releasedOutput==1,"rejected output callback releases buffer without render");check(o.outputCalls==1,"async pump stops draining after rejection");}
  stop(o,a2);
  MediaCodec f=new MediaCodec();f.nextOutput=-2;Handler h3=new Handler();MediaCodecAsync a3=new MediaCodecAsync(f,new MediaCodec.Callback(){},h3);
  synchronized(f){a3.start();}if(!h3.attempts.await(2,TimeUnit.SECONDS))throw new AssertionError("no format post attempt");Thread.sleep(100);
  synchronized(f){check(f.outputCalls==1,"rejected format callback stops further drain");}
  stop(f,a3);
    MediaCodec ok=new MediaCodec();ok.freeInputBuffers.add(7);Handler h4=new Handler();h4.accepting=true;java.util.concurrent.atomic.AtomicInteger got=new java.util.concurrent.atomic.AtomicInteger(-1);
  MediaCodecAsync a4=new MediaCodecAsync(ok,new MediaCodec.Callback(){public void onInputBufferAvailable(MediaCodec c,int i){got.set(i);}},h4);
  synchronized(ok){a4.start();}if(!h4.attempts.await(2,TimeUnit.SECONDS))throw new AssertionError("no valid post");
  Runnable delivered=h4.posted.poll();check(delivered!=null,"accepted callback queued");if(delivered!=null)delivered.run();
  check(got.get()==7,"valid input callback delivers original index");stop(ok,a4);
  // Accept one callback but leave it queued; reject the next post in the same generation.
  MediaCodec stale=new MediaCodec();stale.freeInputBuffers.add(8);stale.freeInputBuffers.add(9);
  java.util.concurrent.CountDownLatch rejected=new java.util.concurrent.CountDownLatch(1);
  java.util.concurrent.atomic.AtomicInteger posts=new java.util.concurrent.atomic.AtomicInteger();
  java.util.concurrent.atomic.AtomicInteger staleDelivered=new java.util.concurrent.atomic.AtomicInteger();
  Handler h5=new Handler(){
   @Override public boolean post(Runnable r){
    if(posts.incrementAndGet()==1){posted.add(r);return true;}
    rejected.countDown();return false;
   }
  };
  MediaCodecAsync a5=new MediaCodecAsync(stale,new MediaCodec.Callback(){
   public void onInputBufferAvailable(MediaCodec c,int i){staleDelivered.incrementAndGet();}
  },h5);
  synchronized(stale){a5.start();}
  try{
   if(!rejected.await(2,TimeUnit.SECONDS))throw new AssertionError("no second rejected post");
   // The pump holds this monitor across post(), rejection handling, and pause().
   // Acquiring it now waits until that handling has completed.
   Runnable old;
   synchronized(stale){old=h5.posted.poll();check(old!=null,"previous accepted callback is still queued");}
   if(old!=null)old.run();
   check(staleDelivered.get()==0,"callback queued before rejection is stale");
  }finally{stop(stale,a5);}
System.out.println("passed="+pass+" failed="+fail);if(fail>0)System.exit(1);
 }
}
