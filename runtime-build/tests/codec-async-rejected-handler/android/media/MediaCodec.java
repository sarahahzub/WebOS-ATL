package android.media;
import java.util.ArrayDeque;
import java.util.Queue;
public class MediaCodec {
 long native_codec=1;
 final Queue<Integer> freeInputBuffers=new ArrayDeque<>();
 int processCalls=0,outputCalls=0,releasedOutput=0,nextOutput=-1;
 void tryProcessInputBuffer(){processCalls++;}
 int dequeueOutputBufferOnce(BufferInfo info){outputCalls++;int r=nextOutput;nextOutput=-1;return r;}
 MediaFormat getOutputFormat(){return new MediaFormat();}
 public void releaseOutputBuffer(int index,boolean render){if(render)throw new AssertionError("unexpected render");releasedOutput++;}
 public static class BufferInfo {}
 public static class CodecException extends RuntimeException {public CodecException(String s){super(s);}}
 public static abstract class Callback {
  public void onInputBufferAvailable(MediaCodec c,int i){}
  public void onOutputBufferAvailable(MediaCodec c,int o,BufferInfo b){}
  public void onOutputFormatChanged(MediaCodec c,MediaFormat f){}
  public void onError(MediaCodec c,CodecException e){}
 }
}
