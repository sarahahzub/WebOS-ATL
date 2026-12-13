# linkredir.py [SECONDS]: linktest case 2 on the TV: http://127.0.0.1:18765/redir answers 302 with an atltest:// link,
# as a sign-in page's server does (loopback only, stops by itself after SECONDS, default 120)
import http.server, sys, time
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(302)
        self.send_header('Location', 'atltest://redirect?code=2&state=s2')
        self.send_header('Content-Length', '0')
        self.end_headers()
    def log_message(self, *a):
        print('linkredir:', self.command, self.path, flush=True)
s = http.server.HTTPServer(('127.0.0.1', 18765), H)
s.timeout = 1
end = time.time() + float(sys.argv[1] if len(sys.argv) > 1 else 120)
while time.time() < end:
    s.handle_request()
