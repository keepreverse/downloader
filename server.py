import os
from http.server import ThreadingHTTPServer, SimpleHTTPRequestHandler

PORT = 8000
os.chdir('wwwroot')
print(f"Serving ./wwwroot on http://127.0.0.1:{PORT}  (Ctrl+C to stop)")
ThreadingHTTPServer(('127.0.0.1', PORT), SimpleHTTPRequestHandler).serve_forever()
