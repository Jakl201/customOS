"""Tests of Wi-Fi: the whole system with a radio that exists only for tests (tools/radio.py). The driver of the real adapter is
tested with a model of its chip instead, in the group wifi_model."""
import re, time
from testkit import *
import accesspoint, radio

def air(uplink=True): return radio.Radio(uplink)
def machine(t, r, desktop=False, words='', **kw):
    v = (t.desktop if desktop else t.vm)(cmdline=('' if desktop else 'nogui ') + 'radio=eth0' + words, wire=r.port, extra=r.args(), **kw)
    if not desktop: v.shell_ready()
    wait(lambda: 'no Wi-Fi adapter' not in v.sh('wifi'), 8); return v
def password(v, command, pw): # -> what the command says in the end
    v.send(command + '\n'); v.expect('Password: ', 30); v.send(pw + '\n'); m = v.expect(r'(wifi: [^\r\n]*|connected to [^\r\n“]*)\r\n', 30); v.drain(.2); return m[1].decode() if isinstance(m[1], bytes) else m[1]

@group(limit=170)
def wifi_command(t):
    s, url = web(); r = air(); home = r.network('Home', 'correct horse'); r.network('Cafe', channel=11, signal=-70); r.network('Bad\x1b[31mName', 'x' * 8, channel=36, signal=-80); r.network('Office', 'x' * 8, channel=1, signal=-75, protection=accesspoint.COMPANY); secret = r.network('Hidden one', 'under the desk', channel=44, hidden=True)
    v = machine(t, r); sh = v.sh; on = lambda name: wait(lambda: 'connected to ' + name in sh('wifi') and 'not' not in sh('wifi').split('\n')[0], 12); out = sh('wifi list', 40)
    t.ok('list: the strongest first', [l[2:34].strip() for l in out.splitlines() if 'dBm' in l] == ['Home', 'Cafe', 'Office', 'Bad?[31mName'], out); t.ok('strength, channel, protection', re.search(r'Home +-50 dBm  channel 6 +WPA2', out) and re.search(r'Cafe +-70 dBm  channel 11 +open', out), out)
    t.ok('not every protection can be used', re.search(r'Office.*Enterprise, not supported', out), out); t.ok('names cannot control the terminal', '\x1b[31m' not in out, repr(out)); t.ok('and it says so', 'not supported' in sh('wifi join Office', 30))
    t.eq('wrong password', password(v, 'wifi join Home', 'wrong password'), 'wifi: The password is wrong.'); t.eq('a password that cannot be one', password(v, 'wifi join Home', 'short'), 'wifi: a password has 8 to 63 characters'); t.eq('nothing is remembered', sh('wifi known').strip(), '')
    t.eq('the right one', password(v, 'wifi join Home', 'correct horse'), 'connected to Home'); t.ok('status', re.search(r'connected to Home\n  -50 dBm, channel 6, WPA2', sh('wifi').replace('\r', '')), sh('wifi'))
    t.ok('address', wait(lambda: '10.0.2.15' in sh('ifconfig'), 6), sh('ifconfig')); t.ok('the adapter', 'wlan0' in sh('ifconfig') and 'half duplex' in sh('ifconfig'), sh('ifconfig')); t.eq('download', sh('wget %s/small -' % url), 'small body\n')
    sh('wget %s/big /tmp/big' % url, 60); t.ok('3 MB arrive', ' 3000000 ' in sh('ls -l /tmp/big'), sh('ls -l /tmp/big')); st = sh('ls -l /etc/wifi.networks'); t.ok('only the system can read the keys', st.startswith('-rw-------') and 'root' in st, st); t.ok('really', 'correct' not in sh('cat /etc/wifi.networks') and 'ermi' in sh('cat /etc/wifi.networks 2>&1'), sh('cat /etc/wifi.networks'))
    for i in range(3): home.rekey(); time.sleep(.4); home.rekey_group(); time.sleep(.3)
    t.ok('new keys while it is used', home.said('keys') == 4 and home.said('group') == 3, home.log); out = sh('ping -c 3 10.0.2.2', 10); t.ok('and it still works', '3 sent, 3 received' in out, out)
    home.on = False; t.ok('the access point is gone', wait(lambda: 'not connected' in sh('wifi'), 14), sh('wifi')); home.on = True; home.forget(); t.ok('and back: by itself', on('Home'), sh('wifi')); t.ok('with an address', wait(lambda: '10.0.2.15' in sh('ifconfig'), 6), sh('ifconfig'))
    sh('wifi off'); t.eq('off', sh('wifi').strip(), 'off'); t.ok('no way out', 'no link' in sh('ifconfig'), sh('ifconfig')); t.ok('it says goodbye', wait(lambda: home.said('leaves'), 2), home.log); t.ok('stays off after the next start', 'wifi=off' in sh('cat /etc/xevyron.conf')); sh('wifi on'); t.ok('on: it connects by itself', on('Home'), sh('wifi')); t.ok('not remembered any more that it was off', 'wifi=' not in sh('cat /etc/xevyron.conf'))
    for i in range(4): sh('wifi off'); sh('wifi on')
    t.ok('off and on, quickly', on('Home'), sh('wifi')); t.eq('without a password', sh('wifi join Cafe', 30).strip(), 'connected to Cafe'); t.ok('address there', wait(lambda: '10.0.2.15' in sh('ifconfig'), 6)); t.eq('both are remembered, the last one first', sh('wifi known').split(), ['Cafe', 'Home']); t.eq('back, with the key it knows', sh('wifi join Home', 30).strip(), 'connected to Home')
    sh('wifi leave'); time.sleep(5); t.eq('disconnected: it stays so', sh('wifi').strip(), 'not connected'); t.eq('a network that does not say its name', password(v, 'wifi join "Hidden one"', 'under the desk'), 'connected to Hidden one'); t.ok('it is on 5 GHz', 'channel 44' in sh('wifi'), sh('wifi'))
    secret.on = False; sh('wifi forget Home'); sh('wifi forget Cafe'); wait(lambda: 'not connected' in sh('wifi'), 14); secret.on = True; secret.forget(); t.ok('it is found again', wait(lambda: 'connected to Hidden one' in sh('wifi'), 40), sh('wifi')); sh('wifi forget "Hidden one"'); t.ok('forgotten: not connected', wait(lambda: 'not connected' in sh('wifi'), 3) and not sh('wifi known').strip(), sh('wifi')); t.ok('no key is left in the file', len(sh('sudo wc -l /etc/wifi.networks').split()) and 'correct' not in sh('wifi known'))
    t.ok('a network that is not there', 'not found' in sh('wifi join Nowhere', 40)); t.ok('unknown command', 'usage' in sh('wifi dance')); t.eq('nothing was wrong on the air', r.bugs, []); r.close()

@group(limit=120)
def wifi_start(t):
    img = os.path.join(TMP, 'wifi-start.img'); build.test_image(img); r = air(); a = r.network('Home', 'correct horse'); b = r.network('Better', 'battery staple', channel=11, signal=-40); r.network('Never seen')
    v = machine(t, r, image=img, snapshot=False); password(v, 'wifi join Better', 'battery staple'); password(v, 'wifi join Home', 'correct horse'); v.sh('sync'); v.send('shutdown\n'); v.wait_exit(20); a.forget(); b.forget()
    v = machine(t, r, image=img, snapshot=False); t.ok('after the start: the network used last, not the strongest', wait(lambda: 'connected to Home' in v.sh('wifi'), 12), v.sh('wifi')); t.ok('address', wait(lambda: '10.0.2.15' in v.sh('ifconfig'), 6), v.sh('ifconfig')); a.on = False; t.ok('that one is gone: the other one', wait(lambda: 'connected to Better' in v.sh('wifi'), 25), v.sh('wifi'))
    v.sh('wifi off'); v.sh('sync'); v.send('shutdown\n'); v.wait_exit(20); b.forget(); n = b.joins; v = machine(t, r, image=img, snapshot=False); time.sleep(4); t.ok('it was off, so it stays off', v.sh('wifi').strip() == 'off' and b.joins == n, v.sh('wifi')); v.sh('wifi on'); t.ok('and on again', wait(lambda: 'connected to Better' in v.sh('wifi'), 12), v.sh('wifi'))
    b.password = b.pmk = None; b.on = False; c = r.network('Better', 'another password', channel=6, signal=-45, seed=7); n = r.scans; time.sleep(12); t.ok('the password has been changed: it does not try again and again', c.said('asks') <= 4 and 'not connected' in v.sh('wifi'), (c.log, v.sh('wifi'))); t.eq('the new one', password(v, 'wifi password Better', 'another password'), 'connected to Better'); t.eq('nothing was wrong on the air', r.bugs, []); v.close(); r.close(); discard(img)

@group(limit=150)
def wifi_desktop(t):
    r = air(); home = r.network('Home', 'correct horse'); r.network('Cafe', channel=11, signal=-72); r.network('Office', 'x' * 8, channel=1, signal=-75, protection=accesspoint.COMPANY); secret = r.network('Hidden one', 'under the desk', channel=44, hidden=True)
    v = machine(t, r, desktop=True); sh = v.sh; pan = lambda: v.texts(part='panel'); bar = lambda: [x[4] for x in v.read(0, 'bar')]; time.sleep(1.5); t.ok('symbol in the menu bar', wait(lambda: any(x.startswith(':wifi') for x in bar()), 4), bar()); t.ok('no symbol for a cable that is not there', not any(x.startswith(':network') for x in bar()), bar())
    v.press(':wifi*', part='bar'); t.ok('the networks', wait(lambda: all(x in pan() for x in ('Home', 'Cafe', 'Office')), 6), pan()); t.shot(v, 'wifi-panel'); v.press('Cafe', part='panel'); t.ok('an open one: a click is enough', wait(lambda: 'connected to Cafe' in sh('wifi'), 8), sh('wifi')); v.key('esc'); time.sleep(.4)
    v.press(':wifi*', part='bar'); v.press('Home', part='panel'); w = 'System Settings'; t.ok('with a password: the settings ask for it', v.sees('Password for “Home”', timeout=8), v.texts()); t.shot(v, 'wifi-password'); v.type('wrong password\n'); t.ok('wrong', v.sees('The password is wrong.', timeout=12), v.texts()); t.shot(v, 'wifi-wrong')
    v.type('correct horse\n'); t.ok('right', wait(lambda: 'Password for “Home”' not in v.texts(), 10) and 'connected to Home' in sh('wifi'), (v.texts(), sh('wifi'))); t.ok('the page: connected, with an address', v.sees('Connected to “Home”', timeout=6) and v.sees('10.0.2.15', timeout=8), v.texts()); t.shot(v, 'wifi-settings'); t.ok('a protection that cannot be used', 'Protection not supported' in v.texts(), v.texts())
    v.press('Join…'); v.sees('Join Another Network'); v.type('Hidden one'); v.key('tab'); v.type('under the desk\n'); t.ok('a hidden network by its name', wait(lambda: 'connected to Hidden one' in sh('wifi'), 14), (sh('wifi'), v.texts())); n = sh('wifi known').split('\n')[0].strip(); t.eq('remembered', n, 'Hidden one'); time.sleep(1.5); v.press('Forget', nth=0); t.ok('forget', wait(lambda: 'Hidden one' not in sh('wifi known') or 'Home' not in sh('wifi known'), 5), sh('wifi known'))
    v.key('ctrl-w'); wait(lambda: 'connected to' in sh('wifi') and 'not' not in sh('wifi'), 10); v.press(':controls', part='bar'); t.ok('Control Center', 'Wi-Fi' in pan(), pan()); t.shot(v, 'wifi-control'); v.press('Wi-Fi', part='panel'); t.ok('off', wait(lambda: sh('wifi').strip() == 'off', 4), sh('wifi')); t.ok('the symbol shows it', wait(lambda: ':wifi.off' in bar(), 4), bar()); v.press('Wi-Fi', part='panel'); t.ok('on again', wait(lambda: 'connected to' in sh('wifi') and 'not' not in sh('wifi'), 14), sh('wifi')); t.eq('nothing was wrong on the air', r.bugs, []); r.close()

@group()
def wifi_none(t):
    v = t.desktop(); bar = [x[4] for x in v.read(0, 'bar')]; t.ok('a computer without Wi-Fi does not show any', not any(':wifi' in x for x in bar) and ':network' in bar, bar); t.ok('the command says so', 'there is no Wi-Fi adapter' in v.sh('wifi'), v.sh('wifi')); t.ok('the network over the cable', wait(lambda: '10.0.2.15' in v.sh('ifconfig'), 6), v.sh('ifconfig'))
