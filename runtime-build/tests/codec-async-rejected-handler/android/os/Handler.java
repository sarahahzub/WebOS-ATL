package android.os;
import java.util.concurrent.CountDownLatch;
public class Handler {
 public volatile boolean accepting=false; public final java.util.concurrent.ConcurrentLinkedQueue<Runnable> posted=new java.util.concurrent.ConcurrentLinkedQueue<>();
 public final CountDownLatch attempts=new CountDownLatch(1);
 public Handler(){}
 public Handler(Object looper){}
 public boolean post(Runnable r){if(accepting)posted.add(r);attempts.countDown();return accepting;}
}
