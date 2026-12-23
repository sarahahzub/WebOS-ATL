"""Downloader codes and links: what the phone page is told, without the network."""
import io
import json
from pathlib import Path
import sys
import tempfile
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "manager"))
import nrmgr as m

# the parts of go.aftvnews.com's pages that matter, as served in December 2026
GOES_TO = '<a href="x">x</a><script>if(seconds < 0){\n window.location = "%s";\n loadingdots();}</script>'
MISSING = "<p>The Short URL (or Code) that you entered does not exist.</p>"


def answer(text):
    def urlopen(request, timeout):
        asked.append(request.full_url)
        if isinstance(text, Exception):
            raise text
        return io.BytesIO(text.encode() if isinstance(text, str) else text)
    return patch.object(m.urllib.request, "urlopen", urlopen)


def post(path, body, authed=True):
    data = json.dumps(body).encode()
    sent = []

    class Request:
        headers = {"Content-Length": str(len(data))}
        rfile = io.BytesIO(data)

        def authed(self):
            return authed

        def send(self, code, reply, *args):
            sent.append((code, json.loads(reply)))

    request = Request()
    request.path = path
    m.H.do_POST(request)
    return sent[0]


asked = []
with tempfile.TemporaryDirectory() as td:
    m.APPS, m.WORK = td, td + "/work"
    m.log = m.status = lambda *args: None

    for served, link in (("https://example.com/a.apk", "https://example.com/a.apk"),
                         ("http://example.com/get?id=1&copy=2", "http://example.com/get?id=1&copy=2"),
                         (r"https:\/\/example.com\/b.apk", "https://example.com/b.apk")):
        with answer(GOES_TO % served):
            assert post("/api/code", {"code": "3915738"}) == (200, {"ok": True, "msg": "", "url": link})
    assert set(asked) == {"https://go.aftvnews.com/3915738"}

    # not a code: nothing is asked
    asked.clear()
    with answer(GOES_TO % "https://example.com/a.apk"):
        for code in ("", "12a", "../p/faq", "1" * 13, "\u0661\u0662"):
            assert not m.code_link(code)[0]
        assert post("/api/code", {"code": "1"}, authed=False)[0] == 403
    assert not asked

    for served, message in ((MISSING, "does not exist"), ("<html>new layout</html>", "gave no link"),
                            (GOES_TO % "javascript:alert(1)", "gave no link"),
                            (GOES_TO % r"https://example.com/\x41", "Could not look up"),
                            (OSError("no network"), "no network"),
                            (m.http.client.IncompleteRead(b""), "Could not look up")):
        with answer(served):
            code, reply = post("/api/code", {"code": "42"})
            assert code == 200 and not reply["ok"] and message in reply["msg"] and "url" not in reply, reply

    with patch.object(m, "_install_file", return_value=(True, "installed")) as install:
        for page in (b"<!DOCTYPE html><html>", b"\xef\xbb\xbf\r\n <html>"):
            with answer(page):
                reply = post("/api/url", {"url": "https://example.com/downloads"})[1]
            assert reply == {"ok": False, "msg": m.WEB_PAGE, "page": True}
        install.assert_not_called()
        asked.clear()
        with answer(b"PK\x03\x04"):
            for link in ("https://example.com/My App.apk?n=a b&s=%2F+", "https://b\u00fccher.example/\u00e9.apk"):
                assert post("/api/url", {"url": link})[1] == {"ok": True, "msg": "installed"}
        assert asked == ["https://example.com/My%20App.apk?n=a%20b&s=%2F+", "https://b\u00fccher.example/%C3%A9.apk"]
    assert not list(Path(m.WORK).iterdir())
print("PASS: Downloader codes, web page links and link encoding")
