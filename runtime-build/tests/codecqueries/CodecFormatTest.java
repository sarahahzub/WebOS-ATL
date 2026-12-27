import android.media.*;
import java.util.Set;
public class CodecFormatTest {
 static int pass;
 static void check(String n,boolean v){if(!v)throw new AssertionError(n);pass++;System.out.println("PASS "+n);}
 public static void main(String[] args) {
  MediaCodecList list=new MediaCodecList(MediaCodecList.REGULAR_CODECS);
  MediaCodecInfo.CodecCapabilities v=null,a=null;
  for(MediaCodecInfo c:list.getCodecInfos())for(String t:c.getSupportedTypes()){if(t.equals("video/avc"))v=c.getCapabilitiesForType(t);if(t.equals("audio/mp4a-latm"))a=c.getCapabilitiesForType(t);}
  MediaFormat f=MediaFormat.createVideoFormat("video/avc",640,360);
  check("clear format",v.isFormatSupported(f));
  check("clear decoder",list.findDecoderForFormat(f)!=null);
  MediaFormat standardRate=new MediaFormat(f);standardRate.setInteger("frame-rate",30);
  check("normal integer frame rate",v.isFormatSupported(standardRate)&&list.findDecoderForFormat(standardRate)!=null);
  standardRate.setFloat("frame-rate",29.97f);
  check("normal fractional frame rate",v.isFormatSupported(standardRate)&&list.findDecoderForFormat(standardRate)!=null);
  standardRate.setInteger("frame-rate",0);
  check("zero integer frame rate means unknown",v.isFormatSupported(standardRate)&&list.findDecoderForFormat(standardRate)!=null);
  standardRate.setFloat("frame-rate",0f);
  check("zero fractional frame rate means unknown",v.isFormatSupported(standardRate)&&list.findDecoderForFormat(standardRate)!=null);
  standardRate.setFloat("frame-rate",-1f);
  check("negative frame rate rejected",!v.isFormatSupported(standardRate)&&list.findDecoderForFormat(standardRate)==null);
  standardRate.setFloat("frame-rate",Float.POSITIVE_INFINITY);
  check("infinite frame rate rejected",!v.isFormatSupported(standardRate));
  MediaFormat uhd=MediaFormat.createVideoFormat("video/avc",3840,2160);uhd.setInteger("frame-rate",0);
  check("unknown rate does not bypass unsupported dimensions",!v.isFormatSupported(uhd)&&list.findDecoderForFormat(uhd)==null);
  standardRate.setFloat("frame-rate",Float.NaN);
  check("nonfinite frame rate rejected",!v.isFormatSupported(standardRate));
  MediaFormat huge=MediaFormat.createVideoFormat("video/avc",100000,100000);
  check("huge size rejected",!v.isFormatSupported(huge));
  check("huge decoder absent",list.findDecoderForFormat(huge)==null);
  MediaFormat rate=new MediaFormat(f);rate.setInteger("frame-rate",10000);
  check("huge frame rate rejected",!v.isFormatSupported(rate));
  check("huge rate decoder absent",list.findDecoderForFormat(rate)==null);
  MediaFormat bad=MediaFormat.createAudioFormat("audio/mp4a-latm",48000,2);
  check("different MIME rejected",!v.isFormatSupported(bad));
  check("valid audio",a.isFormatSupported(bad));
  MediaFormat b=new MediaFormat(bad);b.setInteger("sample-rate",10000000);check("invalid audio sample rate",!a.isFormatSupported(b));
  b=new MediaFormat(bad);b.setInteger("channel-count",999);check("invalid audio channels",!a.isFormatSupported(b));
  check("null format",!v.isFormatSupported(null));
  check("unknown MIME no decoder",list.findDecoderForFormat(MediaFormat.createVideoFormat("video/invalid",640,360))==null);
  Set<String> features=f.getFeatures(),keys=f.getKeys();
  f.setFeatureEnabled("secure-playback",true);
  check("secure feature stored",f.containsFeature("secure-playback")&&f.getFeatureEnabled("secure-playback"));
  check("feature view updated",features.contains("secure-playback")&&!keys.contains("feature-secure-playback"));
  check("secure remains unsupported",!v.isFeatureSupported("secure-playback")&&!v.isFormatSupported(f));
  check("secure decoder absent",list.findDecoderForFormat(f)==null);
  check("copy preserves feature",new MediaFormat(f).getFeatureEnabled("secure-playback"));
  check("view remove backed",features.remove("secure-playback")&&!f.containsFeature("secure-playback"));
  try{f.getFeatureEnabled("secure-playback");throw new AssertionError("absent should throw");}catch(IllegalArgumentException expected){check("missing feature exception",true);}
  f.setFeatureEnabled("secure-playback",false);check("explicit false stored",f.containsFeature("secure-playback")&&!f.getFeatureEnabled("secure-playback"));
  check("clear decoder if explicitly not requesting secure",v.isFormatSupported(f)&&list.findDecoderForFormat(f)!=null);
  f.removeFeature("secure-playback");check("remove feature",!f.containsFeature("secure-playback"));
  f.setFeatureEnabled("unknown-feature",true);check("unknown requested feature rejected",!v.isFormatSupported(f)&&list.findDecoderForFormat(f)==null);
  f.getFeatures().clear();check("clear backed feature view",!f.containsFeature("unknown-feature")&&v.isFormatSupported(f));
  check("normal keys retained",f.getKeys().contains("width"));
  System.out.println("PASS="+pass);
 }
}
