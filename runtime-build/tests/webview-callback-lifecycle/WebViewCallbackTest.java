import java.util.*;

public class WebViewCallbackTest {
  static int checks, failures;
  static void check(String name, boolean condition) {
    checks++;
    System.out.println((condition ? "PASS " : "FAIL ") + name);
    if (!condition) failures++;
  }
  public static void main(String[] args) {
    CbeFixture f = new CbeFixture();
    ArrayList<String> values = new ArrayList<>();
    f.evaluate(f.view, "1+1", values::add);
    f.evaluate(f.view, "2+2", values::add);
    check("two outstanding evaluations", f.pending() == 2);
    check("no premature callback", values.isEmpty());
    f.simulateReadEnd();
    f.flushCallbacks();
    check("EOF releases pending evaluations", f.pending() == 0);
    check("EOF completes both pending callbacks with null", values.equals(Arrays.asList("null", "null")));
    check("renderer loss reported", f.view.gone == 1);
    f.simulateReadEnd();
    f.flushCallbacks();
    check("repeated disconnect does not duplicate callbacks or renderer loss", values.size() == 2 && f.view.gone == 1);
    f.evaluate(f.view, "3+3", values::add);
    f.flushCallbacks();
    check("evaluation after disconnect answers null", values.size() == 3 && "null".equals(values.get(2)));
    check("evaluation after disconnect is not retained", f.pending() == 0);
    int sent = f.written;
    f.evaluate(f.view, "4+4", null);
    check("no writes after disconnect", sent == f.written);

    CbeFixture u = new CbeFixture();
    u.load(u.view, "one");
    check("no user agent sent for an app that sets none", u.sent.toString().equals("load one\n"));
    u.view.settings.ua = "app/1";
    u.load(u.view, "two");
    u.load(u.view, "three");
    check("the app's user agent goes before the page, once", u.sent.toString().equals("load one\nua app/1\nload two\nload three\n"));
    u.view.settings.ua = "android";
    u.sent.setLength(0);
    u.load(u.view, "four");
    check("the engine gets its own user agent back", u.sent.toString().equals("ua \nload four\n"));

    CbeFixture w = new CbeFixture();
    ArrayList<String> writeValues = new ArrayList<>();
    w.evaluate(w.view, "1", writeValues::add);
    w.failWrite = true;
    w.evaluate(w.view, "2", writeValues::add);
    w.flushCallbacks();
    check("write failure releases all pending callbacks", w.pending() == 0);
    check("write failure answers null exactly twice", writeValues.equals(Arrays.asList("null", "null")));
    check("write failure reports renderer loss", w.view.gone == 1);
    w.simulateReadEnd();
    w.flushCallbacks();
    check("read EOF following write failure does not complete twice", writeValues.size() == 2 && w.view.gone == 1);

    CbeFixture z = new CbeFixture();
    ArrayList<String> flushValues = new ArrayList<>();
    z.failFlush = true;
    z.evaluate(z.view, "1+1", flushValues::add);
    z.flushCallbacks();
    check("flush failure clears pending callback", z.pending() == 0);
    check("flush failure answers null", flushValues.equals(Arrays.asList("null")));

    CbeFixture complete = new CbeFixture();
    ArrayList<String> completedValues = new ArrayList<>();
    complete.evaluate(complete.view, "1+1", completedValues::add);
    complete.evaluate(complete.view, "2+2", completedValues::add);
    complete.simulateReply(1, "2");
    complete.simulateReply(1, "duplicate");
    complete.flushCallbacks();
    check("successful JavaScript result delivered once", completedValues.equals(Arrays.asList("2")) && complete.pending() == 1);
    complete.simulateReadEnd();
    complete.flushCallbacks();
    complete.simulateReply(2, "late");
    complete.flushCallbacks();
    check("disconnect completes only remaining evaluation", completedValues.equals(Arrays.asList("2", "null")) && complete.pending() == 0);

    CbeFixture race = new CbeFixture();
    ArrayList<String> racingValues = new ArrayList<>();
    race.disconnectDuringOwns = true;
    race.evaluate(race.view, "1+1", racingValues::add);
    race.flushCallbacks();
    check("disconnect during evaluation registration answers once", racingValues.equals(Arrays.asList("null")));
    check("disconnect during evaluation registration leaves no callback or write", race.pending() == 0 && race.written == 0);

    CbeFixture beforeClaim = new CbeFixture() {
      @Override synchronized boolean claim(WebView v) { simulateReadEnd(); return super.claim(v); }
    };
    beforeClaim.owner = new java.lang.ref.WeakReference<WebView>(null);
    check("first load rejects claim if helper closed before claim", !beforeClaim.load(beforeClaim.view, "https://example.invalid/"));
    beforeClaim.flushCallbacks();
    check("no command sent after close before first claim", beforeClaim.written == 0);

    CbeFixture afterClaim = new CbeFixture() {
      @Override synchronized boolean claim(WebView v) { boolean ok = super.claim(v); simulateReadEnd(); return ok; }
    };
    afterClaim.owner = new java.lang.ref.WeakReference<WebView>(null);
    afterClaim.load(afterClaim.view, "https://example.invalid/");
    afterClaim.flushCallbacks();
    check("close after successful first claim reports renderer loss", afterClaim.view.gone == 1);
    check("no command sent after close after claim", afterClaim.written == 0);

    CbeFixture n = new CbeFixture();
    ArrayList<String> otherValues = new ArrayList<>();
    n.evaluate(new WebView(), "1+1", otherValues::add);
    n.flushCallbacks();
    check("nonowner still gets null", otherValues.equals(Arrays.asList("null")) && n.pending() == 0);
    check("nonowner has not closed engine", n.view.gone == 0);
    n.evaluate(n.view, "2+2", null);
    check("fire-and-forget still sends without retaining callback", n.written > 0 && n.pending() == 0);
    System.out.println(checks + " checks, " + failures + " failures");
    if (failures != 0) System.exit(1);
  }
}