package android.util;
public final class Range<T extends Comparable<T>>{
 private final T lo,hi;
 public Range(T l,T h){if(l.compareTo(h)>0)throw new IllegalArgumentException();lo=l;hi=h;}
 public static <T extends Comparable<T>> Range<T> create(T l,T h){return new Range<>(l,h);}
 public T getLower(){return lo;} public T getUpper(){return hi;}
 public boolean contains(T v){return v.compareTo(lo)>=0&&v.compareTo(hi)<=0;}
}
