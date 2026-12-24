"""Encrypted connections: servers with good and bad certificates in a network of their own, seen by wget, by the Web Viewer and by a program of a developer."""
import os, re, ssl, time
import certs, novafs, town
from testkit import *

BIG = bytes((i * 7 + (i >> 8)) & 255 for i in range(3000000)); OLD, NEW = ssl.TLSVersion.TLSv1_2, ssl.TLSVersion.TLSv1_3
def place(houses, authority, name):
    """A machine image that trusts this authority, and the network."""
    img = own_image(name, ({},)); f, off, _ = novafs.open_image(img, 'r+b'); fs = novafs.NovaFS(f, off); fs.write('etc/certificates.pem', authority.pem.encode()); fs.close(); return img, town.Town(houses)
def server(authority, name, answer, **kw):
    """The ports of one computer: encrypted and not. kw: for the certificate, the rest for the server"""
    s = {k: kw.pop(k) for k in ('oldest', 'newest', 'weak') if k in kw}; kw.setdefault('hosts', [name]); return {443: town.pages(answer, town.context(authority.server(name, **kw), TMP, **s)), 80: town.pages(answer)}
def tool_file(name, text):
    p = os.path.join(TMP, name); open(p, 'w', newline='\n').write(text); return p
def online(v): return wait(lambda: '192.168.178.23' in v.sh('ifconfig'), 10)

@group(90)
def tls_servers(t):
    """What wget says to all kinds of servers."""
    a = certs.Authority(); middle = certs.Authority('Middle', a); stranger = certs.Authority('Somebody <b>Else'); seen = []
    def answer(path, host, spoken):
        seen.append((path, host, spoken))
        if path == '/big': return 200, [], BIG
        if path == '/there': return 302, ['Location: /here'], b''
        if path == '/other': return 302, ['Location: //old.example/here'], b''
        if path == '/down': return 302, ['Location: http://plain.example/here'], b''
        if path == '/chunks': return lambda w: (w.sendall(b'HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n' + b''.join(b'%x\r\n%s\r\n' % (len(c), c) for c in (b'one ', b'two ' * 9000, b'end')) + b'0\r\n\r\n'), w.bye(), w.pipe.close())
        if path == '/open': return lambda w: (w.sendall(b'HTTP/1.1 200 OK\r\n\r\nuntil the end'), w.bye(), w.pipe.close())
        if path == '/cut': return lambda w: (w.sendall(b'HTTP/1.1 200 OK\r\n\r\nonly the first ha'), w.pipe.close()) # somebody on the way cuts the connection; that must not look like the end
        return 200, [], ('%s %s %s' % (path, host, spoken)).encode()
    one = lambda n, who=a, **kw: server(who, n, answer, **kw)
    houses = {'good.example': one('good.example', middle), 'old.example': one('old.example', newest=OLD), 'new.example': one('new.example', oldest=NEW), 'a.wild.example': one('a.wild.example', hosts=['*.wild.example']), 'a.b.wild.example': one('a.b.wild.example', hosts=['*.wild.example']),
        'number.example': one('number.example', ips=['192.168.178.45']), 'stranger.example': one('stranger.example', stranger), 'name.example': one('name.example', hosts=['else.example']), 'past.example': one('past.example', days=(-300, -2)), 'future.example': one('future.example', days=(3, 30)),
        'sha1.example': one('sha1.example', how='sha1', weak=True), 'client.example': one('client.example', use='1.3.6.1.5.5.7.3.2'), 'plain.example': {80: town.pages(answer), 443: lambda p: (p.recv(), p.sendall(b'HTTP/1.1 400 X\r\n\r\n'), p.close())}, 'silent.example': {443: lambda p: p.recv()}, 'closed.example': {}, 'gone.example': {443: lambda p: (p.recv(), p.reset())}}
    leaf = middle.server('x', hosts=['leafonly.example']); parts = leaf.split('-----BEGIN '); houses['leafonly.example'] = {443: town.pages(answer, town.context('-----BEGIN '.join(parts[:2] + parts[3:]), TMP))}
    img, net = place(houses, a, 'tls'); v = t.vm(image=img, snapshot=False, cmdline='nogui', wire=net.port); sh = v.sh; t.ok('the network is there', online(v)); get = lambda n, path='/x', way='https': sh('wget %s://%s%s -' % (way, n, path), 30).strip()
    t.eq('TLS 1.3, signed by an authority below the trusted one', get('good.example'), '/x good.example TLSv1.3'); t.eq('TLS 1.2', get('old.example'), '/x old.example TLSv1.2'); t.eq('a server that speaks nothing older than 1.3', get('new.example'), '/x new.example TLSv1.3'); t.eq('without encryption as before', get('plain.example', way='http'), '/x plain.example http')
    t.eq('a certificate for all names of a place', get('a.wild.example'), '/x a.wild.example TLSv1.3'); t.ok('but not for those further down', 'belongs to another computer' in get('a.b.wild.example')); t.eq('a certificate for a number', get(net.address('number.example')), '/x %s TLSv1.3' % net.address('number.example')); t.ok('and not for another number', 'belongs to another computer' in get(net.address('good.example')))
    for n, what in (('stranger', 'signed by nobody this computer trusts'), ('leafonly', 'signed by nobody this computer trusts'), ('name', 'belongs to another computer'), ('past', 'not valid at this time'), ('future', 'not valid at this time'), ('sha1', 'not safe enough'), ('client', 'not safe enough')):
        before = len(seen); out = get(n + '.example'); t.ok('refused: ' + n, what in out, out); t.eq('nothing was asked: ' + n, len(seen), before)
    out = get('stranger.example'); t.ok('it says who has signed, without the signs of HTML', 'It says: “Somebody ?b?Else”' in out, out)
    t.ok('no encryption where it was asked for', 'no agreement about the encryption' in get('plain.example')); t.ok('a closed port', 'connection refused' in get('closed.example')); t.ok('a server that hangs up', 'connection reset' in get('gone.example')); t.ok('a name nobody has', 'not found' in get('nobody.example'))
    a_ = time.time(); out = get('silent.example'); t.ok('a server that says nothing: 15 seconds', 'timed out' in out and 13 < time.time() - a_ < 20, (out, time.time() - a_))
    t.eq('sent on to another place', get('good.example', '/there'), '/here good.example TLSv1.3'); t.eq('to another server, still encrypted', get('good.example', '/other'), '/here old.example TLSv1.2'); t.eq('and to one without encryption', get('good.example', '/down'), '/here plain.example http')
    for n in ('good.example', 'old.example'): out = sh('wget https://%s/big /tmp/b' % n, 30); r = sh('wc -c /tmp/b'); t.ok('3 MB from ' + n, '3000000 bytes' in out and r.startswith('3000000'), (out, r))
    out = sh('wget https://good.example/chunks /tmp/c; wc -c /tmp/c; tail -c 7 /tmp/c'); t.ok('in pieces', '36007 /tmp/c' in out, out); t.eq('until the server says that this was all', get('good.example', '/open'), 'until the end'); out = get('good.example', '/cut'); t.ok('a connection that is cut is no end', 'connection reset' in out and 'half' not in out, out)
    out = sh(' & '.join('wget https://%s/big /home/p%d' % (n, i) for i, n in enumerate(('good.example', 'old.example', 'new.example', 'good.example'))), 60); t.ok('four connections at the same time', wait(lambda: sh('wc -c /home/p0 /home/p1 /home/p2 /home/p3').count('3000000') == 4, 20), out); sh('sync')
    v.close(); f, off, _ = novafs.open_image(img, 'rb'); fs = novafs.NovaFS(f, off); t.eq('and every byte is right', [fs.read(fs.find('home/p%d' % i) or fs.find('users/user/p%d' % i)) == BIG for i in range(4)], [True] * 4); f.close()
    net = town.Town(houses); v = t.vm(image=img, snapshot=False, cmdline='nogui', wire=net.port, extra=['-rtc', 'base=2001-05-05T12:00:00']); online(v); out = v.sh('date; wget https://good.example/x -'); t.ok('with a wrong clock it speaks of the clock', '2001' in out and 'is the clock right?' in out, out)

@group(90)
def tls_programs(t):
    """tls.h for developers, with both compilers, and a computer that trusts only the authorities of the world."""
    import xevcc; from test_developer import with_files; from test_users import login
    a = certs.Authority(); answer = lambda path, host, spoken: (200, [], ('%s %s' % (host, spoken)).encode()); houses = {n: server(a, n, answer) for n in ('good.example', 'two.example')}
    elf = TMP + '/secret'; t.eq('tools/xevcc.py makes the program', xevcc.compile_link(['-w', '-o', elf, 'tools/xcc/secret.c']), 0); img = with_files('secret', {'clang': elf, 'secret.c': 'tools/xcc/secret.c', 'ca.pem': tool_file('secret-ca.pem', a.pem)}); net = town.Town(houses)
    v = t.vm(image=img, snapshot=False, cmdline='nogui', wire=net.port); login(v, 'user', 'secret'); sh = lambda c, s=40: v.sh(c, s); online(v); sh('cd /home/src; chmod 755 clang'); out = sh('./clang good.example'); t.ok('an unknown authority is refused and named', 'refused: the certificate is signed by nobody this computer trusts (Test Authority of Xevyron OS)' in out, out)
    out = sh('cp ca.pem /etc/certificates.pem'); t.ok('a user cannot make the computer trust somebody', 'denied' in out or 'not permitted' in out, out); sh('sudo cp ca.pem /etc/certificates.pem'); t.eq('the administrator can', sh('./clang good.example').strip(), 'TLSv1.3, 0: good.example TLSv1.3')
    out = sh('xcc -o own secret.c && ./own good.example && ./own two.example'); t.ok('compiled by xcc', out.count('TLSv1.3, 0:') == 2 and 'warning' not in out, out); n = sh('grep -c BEGIN /sys/certificates.pem'); t.ok('the list of the world is there', int(re.search(r'\d+', n)[0]) > 100, n)
    sh('sudo mv /sys/certificates.pem /sys/away.pem'); t.eq('the own list is enough', sh('./clang good.example').strip(), 'TLSv1.3, 0: good.example TLSv1.3'); sh('sudo rm /etc/certificates.pem'); out = sh('./clang good.example'); t.ok('without any list nobody is trusted', 'refused: the list of trusted authorities is missing' in out, out)

@group(90)
def tls_viewer(t):
    """The Web Viewer: the lock, what it does without it, and what it refuses."""
    a = certs.Authority(); stranger = certs.Authority('Some Virus Scanner'); seen = []; red, blue = bitmap(60, 40, (220, 30, 30)), bitmap(60, 40, (30, 60, 220))
    def answer(path, host, spoken):
        seen.append((path, host, spoken))
        if path.split('?')[0] == '/red.bmp': return 200, [], red if spoken != 'http' else blue
        if path == '/away.bmp': return 302, ['Location: http://pics.example/red.bmp'], b''
        if path == '/away': return 200, [], b'<title>Away Page</title><p>Before</p><img src="/away.bmp"><p>After</p>'
        if path == '/many': return 200, [], b'<title>Many Pictures</title>' + b''.join(b'<p><img src="/red.bmp?%d"></p>' % i for i in range(8))
        if path == '/mixed': return 200, [], b'<title>Mixed Page</title><p>Picture</p><img src="http://pics.example/red.bmp"><p><a href="//pics.example/next">onward</a></p>'
        return 200, [], ('<title>%s at %s</title><p>spoken: %s</p>' % (path.strip('/').title() or 'Home', host, spoken)).encode()
    houses = {n: server(a, n, answer) for n in ('good.example', 'pics.example')}; houses.update({'bad.example': server(stranger, 'bad.example', answer), 'plain.example': {80: town.pages(answer)}, 'name.example': server(a, 'name.example', answer, hosts=['else.example'])})
    img, net = place(houses, a, 'tlsweb'); v = t.desktop(image=img, snapshot=False, wire=net.port); online(v); v.sh('/apps/browser &'); v.window('Web Viewer'); tx = v.texts; go = lambda u: (v.key('ctrl-l'), v.type(u + '\n')); title = lambda s: wait(lambda: any(w['title'] == s for w in v.windows())); says = lambda *k: wait(lambda: all(any(x in y for y in ' '.join(tx()).split('\n')) for x in k), 6)
    lock = lambda: ':lock' in tx(); go('good.example/first'); t.ok('an address without https:// is asked encrypted first', title('First at good.example') and says('TLSv1.3'), (tx(), seen)); t.ok('the lock', wait(lock) and v.sees('good.example'), tx()); t.shot(v, 'tls-lock')
    go('plain.example/second'); t.ok('a server without encryption is opened too', title('Second at plain.example'), (tx(), seen)); t.ok('and it says so', wait(lambda: not lock()) and v.sees('plain.example – not encrypted'), tx()); t.shot(v, 'tls-plain')
    go('https://plain.example/third'); t.ok('but not if https:// was asked for', says('could not be opened', 'refused the connection') and ('/third', 'plain.example', 'http') not in seen and not lock(), (tx(), seen[-3:]))
    for u in ('bad.example/', 'https://bad.example/'): n = len(seen); go(u); t.ok('a certificate nobody vouches for: ' + u, says('could not be opened', 'cannot prove who it is', 'Some Virus Scanner', 'virus scanner') and len(seen) == n and not lock(), (tx(), seen[n:]))
    t.shot(v, 'tls-refused'); go('name.example'); t.ok('a certificate for another address', says('belongs to another address'), tx())
    go('good.example/mixed'); t.ok('a picture on an encrypted page is fetched encrypted', title('Mixed Page') and wait(lambda: ('/red.bmp', 'pics.example', 'TLSv1.3') in seen) and ('/red.bmp', 'pics.example', 'http') not in seen, seen[-4:]); x, y, w, h, _ = v.find(':picture'); t.ok('and shown', wait(lambda: picture(t.shot(v, 'tls-mixed')).getpixel((x + w // 2, y + h // 2)) == (220, 30, 30)))
    go('good.example/many'); t.ok('eight pictures at the same time', title('Many Pictures') and wait(lambda: {'/red.bmp?%d' % i for i in range(8)} <= {s[0] for s in seen}) and wait(lambda: picture(t.shot(v, 'tls-many')).convert('RGB').getdata().__len__() and len([r for r in v.read() if r[4] == ':picture' and r[2:4] == (60, 40)]) >= 6), (seen[-9:], v.read()[-12:]))
    go('good.example/away'); t.ok('a picture that is moved to a place without encryption', title('Away Page') and wait(lambda: ('/red.bmp', 'pics.example', 'http') in seen)); time.sleep(1); im = picture(t.shot(v, 'tls-away')); q = v.window('Away Page'); t.ok('is not shown', v.sees('After') and not any(im.getpixel((i, j)) == (30, 60, 220) for i in range(q['x'] + 10, q['x'] + 300, 7) for j in range(q['y'] + 60, q['y'] + 300, 7)))
    go('HTTPS://good.example/fourth'); t.ok('large letters are the same', title('Fourth at good.example') and wait(lock), tx()); go('https://good.example/mixed'); title('Mixed Page')
    v.press('onward'); t.ok('a link that leaves the kind of connection open keeps it', title('Next at pics.example') and wait(lock) and seen[-1] == ('/next', 'pics.example', 'TLSv1.3'), (tx(), seen[-2:]))
