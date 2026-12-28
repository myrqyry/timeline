#!/usr/bin/env python3
"""Verify capture integrity, local links and actual responsive Pages rendering."""
import argparse, hashlib, json, re, struct, subprocess, tempfile, threading, http.server
from pathlib import Path
from html.parser import HTMLParser
from urllib.parse import urlsplit, unquote

ROOT=Path(__file__).resolve().parents[1]
SITE=ROOT/'site'
class Links(HTMLParser):
    def __init__(self):
        super().__init__();self.ids=set();self.refs=[];self.shots=set();self.images=[]
    def handle_starttag(self,tag,attrs):
        a=dict(attrs)
        if 'id' in a:
            assert a['id'] not in self.ids, f'duplicate ID {a["id"]}'
            self.ids.add(a['id'])
        for key in ('href','src'):
            if key in a and a[key]: self.refs.append(a[key])
        if tag=='img' and a.get('src'):
            assert a.get('alt'), 'Image needs alt'
            self.images.append(a['src'])
        if tag=='a' and 'shot' in a.get('class','').split():
            assert a.get('data-title'), 'Screenshot needs title'
            self.shots.add(a['href'])
def verify():
    html=(SITE/'index.html').read_text();p=Links();p.feed(html)
    assert not re.search(r'/home/|/Users/|/tmp/|http://localhost',html)
    for uri in p.refs:
        loc=urlsplit(uri)
        if loc.scheme:
            assert loc.scheme=='https', uri
            continue
        assert not loc.path.startswith('/'), f'Absolute local path: {uri}'
        if not loc.path and loc.fragment:
            assert loc.fragment in p.ids, f'Broken anchor {uri}'
        elif loc.path:
            f=(SITE/unquote(loc.path)).resolve()
            assert f.is_relative_to(SITE) and f.is_file(),uri
    rows=json.loads((SITE/'screenshots/manifest.json').read_text())
    assert len(rows)==11 and len({r['file'] for r in rows})==len(rows)
    assert set(r['file'] for r in rows)=={x.name for x in (SITE/'screenshots').glob('*.png')}
    assert {'screenshots/'+r['file'] for r in rows}==p.shots
    assert len({r['sha256'] for r in rows})==len(rows)
    probe=hashlib.sha256((ROOT/'tests/native/showcase-probe.cpp').read_bytes()).hexdigest()
    revisions=set()
    for row in rows:
        name=row['file'];assert re.fullmatch(r'[a-z-]+\.png',name)
        raw=(SITE/'screenshots'/name).read_bytes()
        assert raw.startswith(b'\x89PNG\r\n\x1a\n')
        assert hashlib.sha256(raw).hexdigest()==row['sha256'],name
        assert struct.unpack('>II',raw[16:24])==(row['width'],row['height'])
        assert row['receipt']=='PASS' and row['capture_mode']=='native_obs_capture'
        assert row['probe_sha256']==probe and re.fullmatch(r'[0-9a-f]{64}',row['module_sha256'])
        rev=row['source_revision'];assert re.fullmatch(r'[0-9a-f]{40}',rev);revisions.add(rev)
    assert len(revisions)==1
    # Docs commits needn't recapture. Native source changes must.
    rev=revisions.pop()
    subprocess.run(['git','diff','--quiet',rev,'--','src','CMakeLists.txt','data'],cwd=ROOT,check=True)
    assert (SITE/'fonts/OFL.txt').is_file()
    assert (SITE/'.nojekyll').is_file()
    print('PASS: screenshot manifest, source revision, local URLs, 11 distinct PNGs, font license')
def browser(executable, evidence):
    from playwright.sync_api import sync_playwright
    mount='/timeline/'
    class Handler(http.server.SimpleHTTPRequestHandler):
        def translate_path(self, path):
            loc=urlsplit(path).path
            if not loc.startswith(mount): return str(SITE/'__outside__')
            return super().translate_path('/'+loc[len(mount):])
        def log_message(self,*a): pass
    from functools import partial
    with http.server.ThreadingHTTPServer(('127.0.0.1',0),partial(Handler,directory=str(SITE))) as server:
        threading.Thread(target=server.serve_forever,daemon=True).start()
        with sync_playwright() as p:
            b=p.chromium.launch(headless=True,executable_path=executable)
            for w,h in [(1440,900),(390,844),(320,740)]:
                page=b.new_page(viewport={'width':w,'height':h})
                errors=[]
                page.on('pageerror',lambda e:errors.append(str(e)))
                page.on('response',lambda r:errors.append(f'{r.status} {r.url}') if r.status>=400 else None)
                page.on('requestfailed',lambda r:errors.append(r.url))
                page.goto(f'http://127.0.0.1:{server.server_port}{mount}')
                page.evaluate("""async () => {await document.fonts.ready;for(const i of document.querySelectorAll('main img')) {i.loading='eager';await i.decode();}}""")
                assert page.evaluate("document.fonts.check('700 24px Bricolage')")
                assert page.evaluate('document.documentElement.scrollWidth<=innerWidth'),f'page overflow at {w}'
                assert page.locator('.lessons article').count()==7
                links=page.locator('a.shot')
                assert links.count()==11
                if evidence:
                    evidence.mkdir(parents=True,exist_ok=True);page.screenshot(path=str(evidence/f'page-{w}.png'),full_page=True)
                first=links.first;first.focus();first.press('Enter')
                modal=page.locator('#lightbox');assert modal.is_visible()
                page.locator('#lightbox-img').evaluate('(i)=>i.decode()')
                old=page.locator('#lightbox-title').inner_text()
                page.keyboard.press('ArrowRight');assert page.locator('#lightbox-title').inner_text()!=old
                page.locator('#lightbox-img').evaluate('(i)=>i.decode()')
                page.keyboard.press('ArrowLeft');assert page.locator('#lightbox-title').inner_text()==old
                assert modal.evaluate('(d)=>d.scrollWidth<=d.clientWidth+1')
                page.keyboard.press('Escape');assert not modal.is_visible()
                assert first.evaluate('(a)=>document.activeElement===a')
                # Every capture, including the standard theme variant, loads.
                for i in range(links.count()):
                    link=links.nth(i);link.click()
                    page.locator('#lightbox-img').evaluate('(i)=>i.decode()')
                    page.keyboard.press('Escape')
                assert not errors,errors
                print(f'PASS: Chromium {w}x{h}, all screenshots, keyboard navigation and responsive layout')
                page.close()
            b.close()
if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('--browser',action='store_true');p.add_argument('--executable');p.add_argument('--evidence',type=Path)
    a=p.parse_args();verify()
    if a.browser:browser(a.executable,a.evidence)
