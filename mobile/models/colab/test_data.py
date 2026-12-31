"""Checks of data.py without the internet: python test_data.py"""
import collections
import io
import json
import os
import tempfile
import zipfile

from PIL import Image

import data

failed = 0


def check(name, ok):
    global failed
    failed += not ok
    print(('ok      ' if ok else 'FAILED  ') + name)


def jpeg(w, h):
    out = io.BytesIO()
    Image.new('RGB', (w, h), (90, 90, 90)).save(out, 'JPEG')
    return out.getvalue()


def test_sizes():
    small = jpeg(600, 400)
    check('a small picture stays as it is', data.smaller(small) == (small, (600, 400)))
    got, size = data.smaller(jpeg(3650, 2044))
    check('a large one is made smaller', Image.open(io.BytesIO(got)).size == (1280, 717) and size == (3650, 2044))
    check('a damaged one is left out', data.smaller(b'no picture') is None and data.smaller(small[:300]) is None)


def test_parts(d):
    asked = []

    def load(i):
        asked.append(i)
        return [(f'{i}.jpg', b'x' * 100)]
    s = lambda: data.Set('a', f'{d}/to', f'{d}/work', 10)
    check('all parts', s().write(list(range(25)), load, 3, lambda i: {'n': i}) == 25 and sorted(os.listdir(f'{d}/to')) == ['a-01.zip', 'a-02.zip', 'a-03.zip', 'a.json'])
    z = zipfile.ZipFile(f'{d}/to/a-03.zip')
    check('pictures and labels', z.testzip() is None and z.namelist() == [f'{i}.jpg' for i in range(20, 25)] + ['labels.jsonl'])
    check('labels in order', [json.loads(x)['n'] for x in z.read('labels.jsonl').decode().splitlines()] == list(range(20, 25)))
    asked.clear()
    with open(f'{d}/to/a-02.zip', 'r+b') as f:
        f.truncate(500)                                       # a stop in the middle of copying
    check('only the damaged part again', s().write(list(range(25)), load, 3) == 25 and sorted(asked) == list(range(10, 20)))
    check('nothing left behind', not os.listdir(f'{d}/work'))


def test_lost(d):
    def load(i):
        if i >= 12:
            raise data.Lost('away')
        return [(f'{i}.jpg', b'x')]
    s = data.Set('b', f'{d}/to', f'{d}/work', 10)
    try:
        s.write(list(range(60)), load, 2)
        check('a lost source is noticed', False)
    except data.Lost:
        check('a lost source is noticed', True)
    now = s.finished()
    check('what was there is kept', list(now['parts']) == ['b-01.zip'] and not now['complete'])
    few = data.Set('c', f'{d}/to', f'{d}/work', 100)
    check('single missing pictures do not matter', few.write(list(range(100)), lambda i: None if i % 20 == 0 else [(str(i), b'x')], 2) == 95)


def test_full(d):
    real = data.shutil.disk_usage
    data.shutil.disk_usage = lambda p: collections.namedtuple('U', 'total used free')(15e9, 15e9, 0.5e6)
    try:
        data.Set('d', f'{d}/to', f'{d}/work', 10).write([1], lambda i: [('1', b'x')], 1)
        check('stops before the Drive is full', False)
    except data.Full as e:
        check('stops before the Drive is full', not os.path.exists(f'{d}/to/d-01.zip') and 'free space' in str(e))
    finally:
        data.shutil.disk_usage = real


def test_package(d):
    """A large file whose sending breaks off in the middle is finished from there."""
    import http.server
    import threading
    with zipfile.ZipFile(f'{d}/big.zip', 'w') as z:
        z.writestr('a', os.urandom(3000000))
    whole, starts = open(f'{d}/big.zip', 'rb').read(), []

    class Server(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            start = int((self.headers.get('Range') or 'bytes=0-').split('=')[1].split('-')[0])
            starts.append(start)
            self.send_response(206 if start else 200)
            self.send_header('Content-Length', str(len(whole) - start))
            if start:
                self.send_header('Content-Range', f'bytes {start}-{len(whole) - 1}/{len(whole)}')
            self.end_headers()
            self.wfile.write(whole[start:] if start else whole[:1000000])

        def log_message(self, *_): pass
    server = http.server.HTTPServer(('127.0.0.1', 0), Server)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    wait, data.time.sleep = data.time.sleep, lambda s: None
    try:
        z = data.package(f'http://127.0.0.1:{server.server_port}/big.zip', f'{d}/work', 'big.zip', 0)
        check('a broken download goes on', z.testzip() is None and starts == [0, 1000000])
        z.close()
        os.remove(f'{d}/work/big.zip')
    finally:
        data.time.sleep = wait
        server.shutdown()


def test_course(d):
    """One set that fails must not stop the others, and a finished one is not loaded again."""
    done, sets = [], data.SETS
    def good(to, work, limit):
        done.append('good')
        return data.Set('good', to, work, 10).write([1], lambda i: [('1', b'x')], 1)
    def bad(to, work, limit):
        raise KeyError('new form')
    data.SETS = {'bad': (bad, 'Bad'), 'good': (good, 'Good')}
    try:
        first = data.main(['--to', f'{d}/all', '--work', f'{d}/w', '--sets', 'bad,good'])
        second = data.main(['--to', f'{d}/all', '--work', f'{d}/w', '--sets', 'good'])
    finally:
        data.SETS = sets
    check('course of the whole', (first, second, done) == (1, 0, ['good']) and 'Regents' in open(f'{d}/all/LICENCES.txt').read())


def test_page():
    here = os.path.dirname(os.path.abspath(__file__))
    page = json.load(open(f'{here}/data.ipynb'))
    code = ''.join(page['cells'][1]['source'])
    compile('\n'.join(('    ' * ((len(x) - len(x.lstrip())) // 4) + 'pass') if x.lstrip().startswith('!') else x for x in code.splitlines()), 'page', 'exec')
    check('the page asks for every set', all(f'("{n}", ' in code for n in data.SETS) and 'accelerator' not in page['metadata'])


if __name__ == '__main__':
    data.SPARE = data.Set.spare = 1e6
    test_sizes()
    with tempfile.TemporaryDirectory() as folder:
        os.makedirs(f'{folder}/to')
        os.makedirs(f'{folder}/work')
        for test in (test_parts, test_lost, test_full, test_package, test_course):
            test(folder)
    test_page()
    print('everything is fine' if not failed else f'{failed} FAILED')
    raise SystemExit(failed > 0)
