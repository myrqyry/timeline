"""Serve existing built apps locally; instrument only this isolated test response."""
import json
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import sys
import threading
from urllib.parse import urlparse

overlay, hitumote, receipt, ports = map(Path, sys.argv[1:])
lock = threading.Lock()
script = r"""
const name=new URL(location.href).searchParams.get('probe');
let previous='';
setInterval(()=>{
 const root=document.querySelector('[data-synapse-status]');
 if(!root)return;
 const target=document.querySelector('.overlay-canvas-stage canvas')||root;
 const active=root.dataset.synapseEffect==='active' && getComputedStyle(target).filter!=='none';
 const result=name+':'+root.dataset.synapseStatus+':'+(active?'1':'0');
 if(result!==previous){previous=result;fetch('/__synapse_receipt',{method:'POST',body:result}).catch(()=>{});}
},50);
"""
class Handler(SimpleHTTPRequestHandler):
    def do_GET(self):
        path=urlparse(self.path).path
        if path=='/__synapse_probe.js':
            self.send_response(200);self.send_header('Content-Type','application/javascript');self.end_headers();self.wfile.write(script.encode());return
        if path in ('/wall.html','/index.html'):
            body=(Path(self.directory)/path.lstrip('/')).read_text().replace('</body>','<script defer src="/__synapse_probe.js"></script></body>')
            encoded=body.encode();self.send_response(200);self.send_header('Content-Type','text/html');self.send_header('Content-Length',str(len(encoded)));self.end_headers();self.wfile.write(encoded);return
        super().do_GET()
    def do_POST(self):
        if self.path!='/__synapse_receipt':
            self.send_error(404);return
        size=int(self.headers.get('content-length','0'))
        if not 1<=size<=100:
            self.send_error(400);return
        row=self.rfile.read(size).decode()
        parts=row.split(':')
        if len(parts)!=3 or parts[0] not in ('overlay','hitumote','decoy','replacement') or parts[1] not in ('waiting','linked','live') or parts[2] not in ('0','1'):
            self.send_error(400);return
        with lock:
            with receipt.open('a') as f:f.write(row+'\n')
        self.send_response(204);self.end_headers()
    def log_message(self, *_): pass

servers=[ThreadingHTTPServer(('127.0.0.1',0),partial(Handler,directory=str(root))) for root in (overlay,hitumote)]
ports.write_text(json.dumps([s.server_port for s in servers]))
for server in servers:
    threading.Thread(target=server.serve_forever,daemon=True).start()
threading.Event().wait()
