"""Bounded, pipelined ST-LINK VCP stress test; stock @echo, @ping and read-only requests."""
import argparse,random,string,time,serial,threading,json,hashlib
from ml307c_console import request
def frame(payload):
    return b'ML1 OK %d\r\n'%len(payload)+payload
def batch(index,count,length):
    rng=random.Random(index)
    req=bytearray();rsp=bytearray()
    for i in range(index,index+count):
        if length==0 and i%4==0:
            req+=b'@ping\n';rsp+=frame(b'pong');continue
        n=length or rng.choice((12,19,49,100,237,370))
        msg=(f'{i:08x}:'+hashlib.shake_256(str(i).encode()).hexdigest(n))[:n].encode()
        req+=b'@echo '+msg+b'\n';rsp+=frame(msg)
    return bytes(req),bytes(rsp)
def stress(p,count,length,window):
    start=time.monotonic()
    tx=rx=diff=first=0
    for i in range(0,count,window):
        q,r=batch(i,min(window,count-i),length)
        buf=bytearray()
        def reader():
            while len(buf)<len(r):
                part=p.read(min(8192,len(r)-len(buf)))
                if not part:break
                buf.extend(part)
        t=threading.Thread(target=reader)
        t.start()
        n=p.write(q)
        t.join()
        assert n==len(q)
        tx+=n;rx+=len(buf)
        if buf!=r:
            diff+=1
            if diff==1:first=i
            if not buf:break
    dt=time.monotonic()-start
    print(json.dumps(dict(commands=min(count,i+window),length=length,window=window,tx=tx,rx=rx,failed_batches=diff,
                          first_bad_batch_start=first if diff else None,elapsed=round(dt,3),tx_KBs=round(tx/dt/1000,2),rx_KBs=round(rx/dt/1000,2))),flush=True)
    return diff==0
if __name__=='__main__':
    a=argparse.ArgumentParser()
    a.add_argument('--port',default='COM13')
    a.add_argument('--count',type=int,default=10000)
    a.add_argument('--length',type=int,default=0)
    a.add_argument('--window',type=int,default=64)
    a.add_argument('--tx-only',action='store_true')
    args=a.parse_args()
    if not (1<=args.count<=1000000 and 0<=args.length<=378 and 1<=args.window<=512):a.error('invalid range')
    with serial.Serial(args.port,1000000,timeout=.8,write_timeout=10) as p:
        p.reset_input_buffer()
        if args.tx_only:
            q,r=batch(0,args.count,args.length)
            print('expected',len(q),len(r),hashlib.sha256(r[-32768:]).hexdigest(),flush=True)
            start=time.monotonic()
            print('written',p.write(q),'elapsed',time.monotonic()-start,flush=True)
            time.sleep(.4)
            print('PC available',p.in_waiting)
        else:
            def counters():
                s,b=request(p,'vcp')
                assert s=='OK'
                return json.loads(b)
            before=counters()
            print('before',before,flush=True)
            ok=stress(p,args.count,args.length,args.window)
            after=counters()
            print('after',after,flush=True)
            if not ok or any(after[k]!=before[k] for k in ['drop','ore','fe','ne','pe','tx_timeout']):raise SystemExit(1)
