"""Test the PIN lockout: parallel attempts, a failed or unreadable counter file, expiry and restarts."""
import http.client, os, sys, tempfile, threading, time, urllib.parse
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'manager'))
import nrmgr as m


def fresh(td, name):
    m.RUN = td
    m.PIN_FAILS_FILE = os.path.join(td, name)
    m._pin_state.update(n=None, last=0.0)
    m._pin["v"] = None
    m.pin()


with tempfile.TemporaryDirectory() as td:
    m.log = lambda *a: None
    wrong = "x"

    # Parallel wrong PINs, then the right one: exactly PIN_MAX_FAILS are compared, the rest are refused unchecked.
    fresh(td, "pin-fails")
    seen = []
    real = m.secrets.compare_digest
    m.secrets.compare_digest = lambda a, b: seen.append(1) or real(a, b)
    start = threading.Barrier(40)
    out = []
    def attempt():
        start.wait()
        out.append(m.pin_attempt(wrong)[0])
    ts = [threading.Thread(target=attempt) for _ in range(40)]
    for t in ts: t.start()
    for t in ts: t.join()
    m.secrets.compare_digest = real
    assert len(seen) == m.PIN_MAX_FAILS, len(seen)
    assert out.count("wrong") == m.PIN_MAX_FAILS - 1 and out.count("locked") == 40 - m.PIN_MAX_FAILS + 1
    assert m.pin_attempt(m.pin())[0] == "locked"  # the right PIN does not open a lock
    assert open(m.PIN_FAILS_FILE).read().split()[0] == str(m.PIN_MAX_FAILS)

    # A restart keeps the lock; when it ends the next wrong PIN starts a new count; the right PIN clears it.
    m._pin_state.update(n=None, last=0.0)
    assert m.pin_attempt(m.pin())[0] == "locked"
    m._pin_state["last"] -= m.PIN_LOCK_SECONDS + 1
    assert m.pin_attempt(wrong)[0] == "wrong" and m._pin_state["n"] == 1
    assert m.pin_attempt(m.pin())[0] == "ok" and not os.path.exists(m.PIN_FAILS_FILE)

    # The counter file cannot be written: the limit still holds for this run.
    fresh(td, "missing-dir/pin-fails")
    for _ in range(m.PIN_MAX_FAILS - 1):
        assert m.pin_attempt(wrong)[0] == "wrong"
    assert m.pin_attempt(wrong)[0] == "locked" and m.pin_attempt(m.pin())[0] == "locked"
    assert not os.path.exists(m.PIN_FAILS_FILE)

    # The counter file cannot be read or parsed: PIN entry is locked, never unlimited.
    fresh(td, "bad-fails")
    Path(m.PIN_FAILS_FILE).write_text("garbage")
    assert m.pin_attempt(m.pin())[0] == "locked"
    fresh(td, "dir-fails")
    os.mkdir(m.PIN_FAILS_FILE)
    assert m.pin_attempt(m.pin())[0] == "locked"

    # The same through the threaded HTTP server.
    fresh(td, "http-fails")
    class TestServer(m.Server):
        request_queue_size = 64  # 30 connections at once; the manager's own backlog is not under test
    srv = TestServer(("127.0.0.1", 0), m.H)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    port = srv.server_address[1]
    def post(p):
        c = http.client.HTTPConnection("127.0.0.1", port, timeout=10)
        c.request("POST", "/pin", urllib.parse.urlencode({"pin": p}), {"Content-Type": "application/x-www-form-urlencoded"})
        r = c.getresponse()
        body = r.read().decode()
        c.close()
        return r.status, body
    go = threading.Barrier(30)
    res = []
    def http_attempt():
        go.wait()
        res.append(post(wrong))
    ts = [threading.Thread(target=http_attempt) for _ in range(30)]
    for t in ts: t.start()
    for t in ts: t.join()
    assert sum("Wrong PIN" in b for _, b in res) == m.PIN_MAX_FAILS - 1
    assert sum("Too many wrong PINs" in b for _, b in res) == 30 - m.PIN_MAX_FAILS + 1
    st, body = post(m.pin())
    assert st == 200 and "Too many wrong PINs" in body
    m._pin_state["last"] -= m.PIN_LOCK_SECONDS + 1
    st, _ = post(m.pin())
    assert st == 303
    srv.shutdown()
print('PIN lockout checks passed')
