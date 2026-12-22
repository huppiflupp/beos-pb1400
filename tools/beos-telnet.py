#!/usr/bin/env python3
"""beos-telnet.py ["COMMAND" ...]: run commands in BeOS on the PowerBook via telnet, output + exit status per command. Env HOST, LOGIN, PASSWORD, TIMEOUT (seconds per command)."""
import socket,sys,os,re,time
Z=os.environ['HOST']; L=float(os.environ.get('TIMEOUT','30')); U=os.environ['LOGIN']; P=os.environ['PASSWORD']
s=socket.create_connection((Z,23),8); s.settimeout(.5); buf=b''
def read_until(pattern,limit):
    global buf; e=time.time()+limit
    while time.time()<e:
        m=re.search(pattern,buf)
        if m: r=buf[:m.end()]; buf=buf[m.end():]; return r,m
        try: d=s.recv(4096)
        except socket.timeout: continue
        if not d: break
        i=0; out=b''
        while i<len(d):
            if d[i]==255 and i+2<len(d) and d[i+1] in(251,252,253,254):     # refuse telnet options, accept only ECHO/SGA from the server
                c,o=d[i+1],d[i+2]
                if c==253: s.sendall(bytes([255,252,o]))
                elif c==251: s.sendall(bytes([255,253 if o in(1,3) else 254,o]))
                i+=3
            else: out+=d[i:i+1]; i+=1
        buf+=out
    raise SystemExit('Timeout, last output: '+repr(buf[-400:]))
read_until(rb'(?i)login: *',12); s.sendall(U.encode()+b'\r\n'); read_until(rb'(?i)password: *',10); s.sendall(P.encode()+b'\r\n'); time.sleep(1)
s.sendall(b"PS1=; stty -echo 2>/dev/null; echo REA''DY\r\n"); read_until(rb'READY\r?\n',15)
rc=0
for n,b in enumerate(sys.argv[1:]):
    s.sendall(b.encode()+f"; echo EN''D{n}=$?\r\n".encode()); r,m=read_until(rb'END%d=(\d+)\r?\n'%n,L); rc=int(m[1])
    a=r[:m.start()].replace(b'\r',b'').decode('latin1'); a=re.sub(r"(?m)^.*EN''D\d+=.*\n",'',a); print(f'$ {b}\n{a.rstrip()}'+(f'\n[rc={rc}]' if rc else ''))
s.sendall(b'exit\r\n'); sys.exit(rc)
