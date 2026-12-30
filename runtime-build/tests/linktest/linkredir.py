# linkredir.py [SECONDS]: linktest case 2 on the TV: http://127.0.0.1:18765/redir answers 302 with an atltest:// link,
# as a sign-in page's server does; case 4: /cookies sets cookies as one does (loopback only, stops by itself after
# SECONDS, default 120)
import http.server, sys, time
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == '/cookies':
            self.send_response(200)
            for c in ('sid=new-1; HttpOnly; Max-Age=9999; Path=/', 'old=old-2; HttpOnly; Max-Age=9999; Path=/',
                      'deep=no; Max-Age=9999; Path=/other', 'late=no; Max-Age=0; Path=/'):
                self.send_header('Set-Cookie', c)
            self.send_header('Content-Type', 'text/html')
            self.send_header('Content-Length', '7')
            self.end_headers()
            self.wfile.write(b'cookies')
            return
        if self.path == '/churn':
            b = (b"<script>var n=0;setInterval(function(){n++;document.cookie='a='+n+';max-age=999';"
                 b"document.cookie='b='+n+';max-age=999'},30)</script>churn")
            self.send_response(200)
            self.send_header('Content-Type', 'text/html')
            self.send_header('Content-Length', str(len(b)))
            self.end_headers()
            self.wfile.write(b)
            return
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
