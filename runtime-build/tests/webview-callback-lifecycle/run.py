import pathlib, re, subprocess, sys
source = pathlib.Path(sys.argv[1]).read_text()
out = pathlib.Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)

def method(name, required=True):
    m = re.search(r"(?ms)^\t(?:private )?(?:synchronized )?(?:void|boolean) " + name + r"\([^\n]*\) \{.*?^\t\}", source)
    if not m and required:
        raise SystemExit("method missing: " + name)
    return m.group() if m else ""

# EOF/exception tail of the actual CbeEngine reader.
m = re.search(r'(?ms)while \(\(line = in\.readLine\(\)\) != null\)\s+event\(line\);\s+\} catch \(Exception e\) \{\s+\}\n(.*?)^\t\t\t\}\n\t\t\};', source)
if not m:
    raise SystemExit("reader close path missing")
result = re.search(r'(?ms)^\t\t\t\t\tfinal ValueCallback<String> cb;\n(\t\t\t\t\tsynchronized \(evals\) \{.*?^\t\t\t\t\t\})\n.*?^\t\t\t\t\tif \(cb != null\)\n(.*?^\t\t\t\t\t\t\}, 0\);)', source)
if not result:
    raise SystemExit("reply callback path missing")
reply = "final ValueCallback<String> cb;\n" + result.group(1).replace('o.getInt("i")', "id") + "\nif (cb != null)\n" + result.group(2)
members = []
for marker in ("private volatile boolean closed", "private int nextEval", "private String userAgent", "private final Map<Integer, ValueCallback<String>> evals"):
    match = next((line for line in source.splitlines() if marker in line), None)
    if not match:
        raise SystemExit("member missing: " + marker)
    members.append(match)
fixture = """import java.io.*;
import java.util.*;
import java.lang.ref.WeakReference;
import java.nio.charset.StandardCharsets;

class android { static class view { static class View { static final int VISIBLE = 0; } } }
class WebSettings { String ua = "android"; String getUserAgentString() { return ua; } }
class WebView {
  final WebSettings settings = new WebSettings();
  WebSettings getSettings() { return settings; }
  static String androidUserAgent() { return "android"; }
  int gone;
  boolean isAttachedToWindow() { return false; }
  int getVisibility() { return android.view.View.VISIBLE; }
  void internalRendererGone(boolean crashed) { gone++; }
}
interface ValueCallback<T> { void onReceiveValue(T value); }
class CbeFixture {
  static final String TAG = "fixture: ";
  final WebView view = new WebView();
  WeakReference<WebView> owner = new WeakReference<WebView>(view);
  final ArrayDeque<Runnable> posted = new ArrayDeque<Runnable>();
  boolean failWrite, failFlush, disconnectDuringOwns;
  int written;
  final OutputStream out = new OutputStream() {
    public void write(int b) throws IOException {
      if (failWrite) throw new IOException("test write error");
      written++;
      sent.append((char) b);
    }
    public void flush() throws IOException {
      if (failFlush) throw new IOException("test flush error");
    }
  };
  boolean owns(WebView v) { if (disconnectDuringOwns) { disconnectDuringOwns = false; simulateReadEnd(); } return owner.get() == v; }
  String oneLine(String s) { return s; }
  String url;
  String mapUrl(WebView v, String s) { return s; }
  String localOrigin(WebView v, String s) { return s; }
  void show(WebView v) {}
  boolean cookiesStale;
  final StringBuilder sent = new StringBuilder();
  void post(Runnable r, long delay) { posted.add(r); }
  void flushCallbacks() { while (!posted.isEmpty()) posted.removeFirst().run(); }
  int pending() { synchronized (evals) { return evals.size(); } }
  void simulateReply(int id, final String json) {
""" + reply + "\n  }\n  void simulateReadEnd() {\n" + m.group(1) + "\n  }\n" + "\n".join(members) + "\n" + "\n".join(method(n, n != "connectionClosed") for n in ("send", "evaluate", "connectionClosed", "claim", "userAgent", "load")) + "\n}\n"
(out / "CbeFixture.java").write_text(fixture)
subprocess.run(["javac", "-d", str(out), str(out / "CbeFixture.java"), str(pathlib.Path(__file__).with_name("WebViewCallbackTest.java"))], check=True)
subprocess.run(["java", "-cp", str(out), "WebViewCallbackTest"], check=True)