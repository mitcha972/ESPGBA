"""Destructive local-board stress test. Requires the final-check raw backups.
Restore ROM/save/NVS backups after running; never use on an unbacked-up board.
"""
import concurrent.futures
import http.client
import json
from pathlib import Path
import re
import socket
import threading
import time
import traceback
import serial
from esptool.reset import HardReset
from wifi_smoke import wlan, connect, request, status, upload_headers

OUT = Path(__file__).resolve().parents[4] / 'hardware-artifacts' / 'gbajit-test' / 'final-check'
assert (OUT/'backup/manifest.json').is_file(), 'Back up games, saves and NVS first.'
STATE = r'(?:STATE_LOADED|STATE_SAVED) frame=(\d+) ticks=(\d+) ram=([0-9a-f]+) backup=([0-9a-f]+) screen=([0-9a-f]+)[\r\n]'
report = {'passed':False, 'checks':[], 'wifi_restored':False}

class Console:
    def __init__(self):
        self.port=serial.Serial(None,115200,timeout=.1)
        self.port.dtr=self.port.rts=False; self.port.port='COM9'; self.port.open()
        self.text=''; self.stop=False
        self.log=(OUT/'stress-serial.log').open('w',encoding='utf-8')
        self.thread=threading.Thread(target=self.read,daemon=True); self.thread.start()
    def read(self):
        while not self.stop:
            value=self.port.read(self.port.in_waiting or 1).decode('utf-8',errors='replace')
            if value: self.text+=value; self.log.write(value); self.log.flush()
    def wait(self,pattern,start,seconds=40):
        end=time.monotonic()+seconds
        while time.monotonic()<end:
            match=re.search(pattern,self.text[start:])
            if match:return match
            if re.search(r'Guru Meditation|assert failed|CORRUPT HEAP',self.text[start:]):
                raise AssertionError(self.text[start:][-2500:])
            time.sleep(.03)
        raise AssertionError((pattern,self.text[start:][-1800:]))
    def cmd(self,text,pattern):
        start=len(self.text); self.port.write(text); return self.wait(pattern,start)
    def reset(self):
        start=len(self.text); HardReset(self.port)(); self.wait(r'HOME: \d+ games;[^\r\n]*[\r\n]',start)
    def close(self):
        self.stop=True;self.thread.join(2);self.port.close();self.log.close()

def passed(message):
    report['checks'].append(message); print('PASS:',message,flush=True)

def launch(console,id):
    console.cmd(f'select {id}\n'.encode(),rf'> \[{id}\][^\r\n]*[\r\n]')
    console.cmd(b'run\n',r'GAME READY:[^\r\n]*[\r\n]')

def load(console):
    start=len(console.text);console.port.write(b'load\n')
    state=console.wait(STATE,start).groups()
    console.wait(r'OPTIONS:[^\r\n]*STATE LOADED[^\r\n]*[\r\n]',start)
    return state

def serial_stress(console):
    console.reset()
    for game in (2,1):
        launch(console,game); expected=load(console)
        for cycle in range(10):
            console.cmd(b'resume\n',r'GAME RESUMED[^\r\n]*[\r\n]')
            if cycle==2:
                console.port.write((b'bad-'+b'x'*512+b'\x00\n')*20)
                time.sleep(1)
                console.port.write(b'\n')
            if cycle%2==0:
                for button in ('start','a','right','b'):
                    console.cmd(('press '+button+'\n').encode(),rf'KEY: {button}[^\r\n]*[\r\n]')
            console.cmd(b'menu\n',r'OPTIONS:[^\r\n]*[\r\n]')
            console.cmd(b's\r\n',r'OPTIONS: selected=2[^\r\n]*[\r\n]')
            console.cmd(b'w\n',r'OPTIONS: selected=1[^\r\n]*[\r\n]')
            assert load(console)==expected
            if cycle%2==0:
                start=len(console.text);console.port.write(b'save\n')
                assert console.wait(STATE,start).groups()==expected
                console.wait(r'OPTIONS:[^\r\n]*STATE SAVED[^\r\n]*[\r\n]',start)
        console.cmd(b'exit\n',r'HOME: 2 games;[^\r\n]*[\r\n]')
        passed(f'Game {game}: 10 pause/resume/load cycles, 5 save replacements, button and serial overflow floods')
    launch(console,2); expected=load(console)
    console.cmd(b'resume\n',r'GAME RESUMED[^\r\n]*[\r\n]');time.sleep(1)
    console.cmd(b'menu\n',r'OPTIONS:[^\r\n]*[\r\n]')
    console.cmd(b'save\n',r'OPTIONS:[^\r\n]*SAVING[^\r\n]*[\r\n]')
    console.reset();launch(console,2);assert load(console)==expected
    console.cmd(b'exit\n',r'HOME: 2 games;[^\r\n]*[\r\n]')
    passed('Reset during save preserves the previous snapshot and both games')

def raw_exchange(data):
    with socket.create_connection(('192.168.4.1',80),timeout=8) as sock:
        sock.settimeout(8);sock.sendall(data)
        try:return sock.recv(4096)
        except (OSError,TimeoutError):return b''

def fixture():
    data=bytearray(512);data[:4]=bytes.fromhex('feffffea');data[0xb2]=0x96
    data[0xbd]=(-sum(data[0xa0:0xbd])-0x19)&255
    return data

def http_stress(console):
    before=connect('Wi-Fi');report['initial_library']=before
    for id in ['0','17','-1','+1','1x','4294967297','1 ','']:
        code,body=request('DELETE','/api/rom',headers={'X-ROM-ID':id})
        assert code==400,(id,code,body)
    assert status()==before
    passed('Malformed/overflowing delete IDs cannot remove an installed game')
    for name in ['bad.txt','../bad.gba','._bad.gba','bad\n.gba','x'*96+'.gba']:
        code,body=request('POST','/api/rom',b'x',upload_headers(name,512));assert code==400,(name,code,body)
    for name in ['%00.gba','%FF.gba','%C0%AF.gba','%ED%A0%80.gba','%F4%90%80%80.gba','%GG.gba']:
        headers=upload_headers('valid.gba',512);headers['X-ROM-Name']=name
        code,body=request('POST','/api/rom',b'x',headers);assert code==400,(name,code,body)
    assert status()==before
    passed('Traversal, oversized names, invalid UTF-8, malformed escapes and metadata sidecars rejected')
    requests=[b'POST /api/rom HTTP/1.1\r\nHost: x\r\nContent-Length: -1\r\n\r\n',
              b'POST /api/rom HTTP/1.1\r\nHost: x\r\nContent-Length: 512\r\nContent-Length: 1\r\n\r\nx',
              b'GET /'+b'x'*3000+b' HTTP/1.1\r\nHost: x\r\n\r\n',
              b'GET / HTTP/1.1\r\nHost: x\r\nX-Large: '+b'x'*3000+b'\r\n\r\n']
    for data in requests:raw_exchange(data)
    assert status()==before
    passed('Negative/duplicate lengths, oversized URLs and oversized HTTP headers recover')
    def one(i):
        try:
            code,body=request('GET','/api/rom' if i%2 else '/');return str(code)
        except (OSError,http.client.HTTPException):return 'connection limited'
    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
        results=list(pool.map(one,range(120)))
    report['concurrent_requests']={key:results.count(key) for key in set(results)}
    assert status()==before
    passed('120 requests from eight concurrent clients; server remains reachable')
    sockets=[]
    try:
        for _ in range(3):
            sock=socket.create_connection(('192.168.4.1',80),timeout=5);sock.sendall(b'GET / HTTP/1.1\r\nHost: x\r\n');sockets.append(sock)
        time.sleep(6)
    finally:
        for sock in sockets:sock.close()
    assert status()==before
    for _ in range(20):
        sock=socket.create_connection(('192.168.4.1',80),timeout=5);sock.sendall(b'GET / HTTP/1.1\r\nHost: x\r\n\r\n');sock.close()
    assert status()==before
    passed('Slow headers and clients disconnecting during responses do not wedge the server')
    # All following ROM mutations are temporary; raw backups are restored later.
    code,_=request('DELETE','/api/rom',headers={'X-ROM-ID':'2'});assert code==200
    original=status();data=fixture()
    for index in (3,0xb2,0xbd):
        bad=bytearray(data);bad[index]^=0x80 if index==3 else 1
        code,body=request('POST','/api/rom',bad,upload_headers('invalid.gba',len(bad)))
        assert code==400 and status()==original,(index,code,body)
    passed('Bad entry instruction, fixed byte and checksum never publish a game')
    connection=http.client.HTTPConnection('192.168.4.1',timeout=10)
    connection.putrequest('POST','/api/rom')
    for key,value in upload_headers('partial.gba',3001).items():connection.putheader(key,value)
    start=len(console.text);connection.endheaders();connection.send(data[:192])
    console.wait(r'HOME: 1 games;[^\r\n]*\[uploading\]',start)
    console.cmd(b'run\n',r'Launch blocked:[^\r\n]*[\r\n]')
    console.cmd(b'delete 1\n',r'Delete 1: ESP_ERR_INVALID_STATE')
    connection.close();assert status()==original
    passed('Serial launch/delete blocked during partial upload; abort preserves saved games')
    connection=http.client.HTTPConnection('192.168.4.1',timeout=10)
    connection.putrequest('POST','/api/rom')
    for key,value in upload_headers('reset.gba',3001).items():connection.putheader(key,value)
    start=len(console.text);connection.endheaders();connection.send(data[:192])
    console.wait(r'HOME: 1 games;[^\r\n]*\[uploading\]',start);console.reset();connection.close()
    connect('Wi-Fi');assert status()==original
    passed('Reset during upload leaves no phantom library entry')
    for i in range(15):
        code,body=request('POST','/api/rom',data,upload_headers(f'stress-{i:02d}.gba',len(data)))
        assert code==200,(i,code,body)
    full=status();assert len(full['games'])==16 and full['free']>0
    code,body=request('POST','/api/rom',data,upload_headers('seventeenth.gba',len(data)))
    assert code==507 and status()==full,(code,body)
    passed('All sixteen library slots fill correctly; seventeenth rejected despite free bytes')
    launch(console,2);console.wait(r'FPS emulated=[^\r\n]*[\r\n]',len(console.text),20)
    console.cmd(b'exit\n',r'HOME: 16 games;[^\r\n]*[\r\n]')
    passed('Small original ARM-loop test ROM launches and exits without crashing')

console=Console()
try:
    serial_stress(console)
    http_stress(console)
    assert not re.search(r'Guru Meditation|assert failed|CORRUPT HEAP|abort\(\) was called',console.text)
    report['heap_samples']=re.findall(r'HOME_HEAP[^\r\n]*',console.text)
    report['passed']=True
except BaseException as error:
    report['error']=str(error);report['traceback']=traceback.format_exc()
finally:
    console.close()
    try:
        wlan('connect','name=ProudFamily','interface=Wi-Fi')
        for _ in range(25):
            if re.search(r'^\s*Profile\s*:\s*ProudFamily\s*$',wlan('show','interfaces'),re.M): report['wifi_restored']=True;break
            time.sleep(1)
    except BaseException as error:report['restore_error']=str(error)
    (OUT/'stress.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(json.dumps(report,indent=2),flush=True)
    print('Restore backup ROM/save/NVS ranges before normal use.',flush=True)
raise SystemExit(0 if report['passed'] else 1)
