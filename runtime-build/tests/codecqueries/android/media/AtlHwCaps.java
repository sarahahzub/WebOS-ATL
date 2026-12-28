package android.media;
final class AtlHwCaps{
 static class Limit{int w=1920,h=1088;}
 static boolean active(){return false;}static boolean decodes(String mime){return false;}
 static boolean hdr(){return false;}static int[] dolbyVisionProfiles(){return new int[0];}
 static Limit limit(String mime){return null;}static boolean uhdOptIn(){return false;}static int webos(){return 3;}
}
