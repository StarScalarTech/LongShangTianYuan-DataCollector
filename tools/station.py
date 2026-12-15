"""H7 Field Station • ST-LINK VCP desktop client."""
import csv, json, queue, threading, time, tkinter as tk
from datetime import datetime
from tkinter import ttk, filedialog, messagebox, scrolledtext
from collections import deque
import serial
from cloud_setup import wizard,validate,SetupError
from serial.tools.list_ports import comports
from ml307c_console import request
from flash_fonts import FlashPort, FONTS, CRC

BG='#eef3f7'; INK='#132c40'; MUTED='#5d7285'; TEAL='#00796e'; WHITE='#ffffff'
FONT='Microsoft YaHei UI'
METRICS=[('温度','°C','temp_c_x10',10,'#d56a32'),('相对湿度','%RH','rh_x10',10,'#137cb8'),
         ('CO₂','ppm','co2_ppm',1,TEAL),('大气压','kPa','pressure_kpa_x10',10,'#7158b3'),
         ('光照','lx','lux',1,'#997008')]
SOIL=[('含水率','%','moisture_x10',10),('土温','°C','temp_c_x10',10),('电导率','µS/cm','ec_us_cm',1),
      ('pH','','ph_x10',10),('盐度','原值','salinity',1),('TDS','原值','tds',1)]
def stamp():
    return datetime.now().strftime('%Y-%m-%d %H:%M:%S')
def label(parent,text='',size=10,color=INK,bold=False,**kw):
    return tk.Label(parent,text=text,bg=parent['bg'],fg=color,font=(FONT,size,'bold' if bold else 'normal'),**kw)
def btn(parent,text,fn,primary=False):
    return tk.Button(parent,text=text,command=fn,bg=TEAL if primary else '#e3edf3',
                     fg=WHITE if primary else INK,activebackground='#b5ded9',relief='flat',
                     font=(FONT,10),cursor='hand2',padx=13,pady=5,bd=0)
def row(parent,bg=WHITE,pad=8):
    r=tk.Frame(parent,bg=bg)
    r.pack(fill='x',pady=pad)
    return r
def left(widget,pad=5):
    widget.pack(side='left',padx=pad)
    return widget
def combo(parent,values,width=10):
    box=ttk.Combobox(parent,values=values,width=width,state='readonly',font=(FONT,10))
    if values: box.current(0)
    return left(box)
def save_rows(path,rows):
    with open(path,'w',encoding='utf-8-sig',newline='') as f:
        writer=csv.writer(f)
        writer.writerow(['电脑时间','通道','采集序号','板端毫秒','温度°C','湿度%RH','CO2 ppm','气压kPa','光照lx',
                         '含水率%','土温°C','EC µS/cm','pH','盐度原值','TDS原值','氮暂存','磷暂存','钾暂存'])
        writer.writerows(rows)

class Link(threading.Thread):
    """Single owner of serial port. No automatic replay of user commands."""
    def __init__(self,name):
        super().__init__(daemon=True)
        self.name_port=name
        self.tasks=queue.Queue(16)
        self.events=queue.Queue()
        self.stop=threading.Event()
        self.ready=threading.Event()
        self.auto=True
        self.interval=1
    def run(self):
        try:
            ident=next(((x.vid,x.pid,x.serial_number) for x in comports()
                        if x.device==self.name_port and x.vid==0x0483 and x.serial_number),None)
            while not self.stop.is_set():
                try:
                    self.session()
                    return
                except (OSError,RuntimeError,json.JSONDecodeError):
                    self.ready.clear()
                    if not ident: raise
                    self.events.put(('#retry','ERROR','通信中断，等待原 ST-LINK 重连。请核对未确认的操作。'.encode()))
                    while not self.stop.wait(4):
                        match=[x.device for x in comports() if (x.vid,x.pid,x.serial_number)==ident]
                        if len(match)==1:
                            self.name_port=match[0]
                            break
        except Exception as e:
            self.events.put(('#error','ERROR',str(e).encode()))
        finally: self.events.put(('#closed','',''.encode()))

    def session(self):
        self.tasks=queue.Queue(16)
        with serial.Serial(self.name_port,1000000,timeout=5,write_timeout=2) as p:
            p.reset_input_buffer()
            st,data=request(p,'info')
            info=json.loads(data)
            if st!='OK' or info.get('board')!='LSTY_H7_4G' or info.get('console')!=2:
                raise ValueError('请检查设备与固件版本')
            self.events.put(('info',st,data))
            self.tasks.put_nowait('config')
            self.ready.set()
            self.events.put(('#step','OK',('已连接 '+self.name_port).encode()))
            due=0
            while not self.stop.is_set():
                try: cmd=self.tasks.get(timeout=.08)
                except queue.Empty:
                    if not self.auto or time.monotonic()<due: continue
                    cmd='sensors'
                if self.stop.is_set(): break
                if isinstance(cmd,tuple):
                    action,d=cmd
                    def notify(msg):self.events.put(('#step','OK',msg.encode()))
                    try:
                        result=wizard(p,action,d,notify)
                        self.events.put(('#cloud','OK',result.encode()))
                    except SetupError as e:self.events.put(('#cloud','ERROR',str(e).encode()))
                    except Exception:self.events.put(('#cloud','ERROR','设备通信失败，请重新连接并核对配置。'.encode()))
                    finally:d.clear()
                    continue
                if cmd=='#crc':
                    p.timeout=45
                    try:
                        flash=FlashPort(p)
                        for name,offset,length,expected in FONTS:
                            if self.stop.is_set(): break
                            actual=flash.request(CRC,offset,length)
                            ok=actual==expected and flash.read(offset,4)==b'FNT2'
                            self.events.put((cmd,'OK' if ok else 'ERROR',f'{name}  CRC32 {actual:08X}'.encode()))
                    finally: p.timeout=5
                    continue
                st,data=request(p,cmd)
                if self.stop.is_set():break
                if cmd=='sensors': due=time.monotonic()+self.interval
                self.events.put((cmd,st,data))
class Station(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title('H7 Field Station   /   气象采集与设备调试')
        self.tk.call('tk','scaling',1.3333)
        self.geometry('1180x790'); self.minsize(980,675)
        self.configure(bg=BG)
        self.option_add('*TCombobox*Listbox.font',(FONT,10))
        self.link=None; self.rows=deque(maxlen=50000); self.points=deque(maxlen=3600)
        self.record_path=None
        self.last={}; self.updated=0; self.history=[]; self.pos=0
        self.auto=tk.BooleanVar(value=True)
        bar=tk.Frame(self,bg=INK,padx=20,pady=13); bar.pack(fill='x')
        left(label(bar,'H7  /  FIELD STATION',14,WHITE,True))
        self.state=left(label(bar,'●  未连接',10,'#aec4d5'),18)
        self.conn=btn(bar,'连接设备',self.toggle,True); self.conn.pack(side='right',padx=6)
        btn(bar,'刷新',self.refresh).pack(side='right',padx=4)
        self.port=ttk.Combobox(bar,state='readonly',width=12,font=(FONT,11))
        self.port.pack(side='right',padx=5)
        label(bar,'ST-LINK VCP   ·   1 Mbps   8N1',10,'#bad1df').pack(side='right',padx=9)
        self.refresh()
        body=tk.Frame(self,bg=BG,padx=20,pady=10); body.pack(fill='both',expand=True)
        nav=row(body,BG,3); self.tabs={}; self.nav={}
        self.footer=label(self,'请选择 ST-LINK 虚拟串口连接设备',9,MUTED,anchor='w')
        self.footer.pack(side='bottom',fill='x',padx=26,pady=(0,9))
        for name in ['实时监测','服务器上传','RS485 设置','4G 与 MQTT','串口终端','设备诊断']:
            self.tabs[name]=tk.Frame(body,bg=BG)
            self.nav[name]=left(btn(nav,name,lambda n=name:self.show(n)),3)
        self.cloud_busy=False; self.dashboard(); self.cloud(); self.settings(); self.modem(); self.terminal(); self.diagnostics()
        self.show('实时监测')
        self.protocol('WM_DELETE_WINDOW',self.close)
        self.after(80,self.pump)
    def show(self,name):
        for n,f in self.tabs.items():
            f.pack_forget()
            self.nav[n].configure(bg=INK if n==name else BG,fg=WHITE if n==name else MUTED)
        self.tabs[name].pack(fill='both',expand=True,pady=(8,0))
    def refresh(self):
        ports=sorted(comports(),key=lambda p:(p.vid!=0x483,p.device))
        self.port['values']=[p.device for p in ports]
        if ports and not self.link:self.port.current(0)
        if not ports and not self.link:self.port.set('')
    def toggle(self):
        if self.cloud_busy:return
        if self.link:
            self.link.stop.set(); self.conn.config(state='disabled'); return
        if not self.port.get():return self.note('未发现串口，请检查 USB 连接')
        self.link=Link(self.port.get()); self.sync()
        self.conn.config(state='normal')
        self.last.clear(); self.updated=0
        self.state.config(text='●  正在握手')
        self.conn.config(text='断开连接'); self.port.config(state='disabled')
        self.link.start()
    def sync(self,*_):
        if self.link:
            self.link.auto=self.auto.get(); self.link.interval=float(self.rate.get())
    def close(self):
        if self.cloud_busy:return self.note('正在与设备通信，请在完成后退出。')
        if self.link:self.link.stop.set()
        self.destroy()
    def send(self,cmd):
        if self.cloud_busy:return self.note('请等待服务器配置完成。')
        if not self.link or not self.link.ready.is_set() or self.link.stop.is_set():return self.note('请先连接设备')
        if not cmd.strip() or len(cmd)>159 or not all(32<=ord(c)<127 for c in cmd):
            return self.note('命令必须为 1–159 个可打印 ASCII 字符')
        if cmd=='#crc':self.note('正在排队校验字库，请等待四条 CRC 结果')
        if cmd=='sensors':self.manual=True
        try:self.link.tasks.put_nowait(cmd)
        except queue.Full:return self.note('命令队列已满，请稍后重试')
        if cmd!='#crc':self.note('已排队   '+cmd.split()[0])
    def note(self,s):
        self.footer.config(text=str(s).replace('\n',' ')[:135])
    def dashboard(self):
        page=self.tabs['实时监测']
        r=row(page,BG,3)
        self.health=left(label(r,'气象站   /   等待数据',11,INK,True))
        btn(r,'导出 CSV',self.export,True).pack(side='right',padx=4)
        btn(r,'立即读取',lambda:self.send('sensors')).pack(side='right',padx=4)
        self.rate=ttk.Combobox(r,values=['0.5','1','2','5','10'],width=4,state='readonly')
        self.rate.current(1); self.rate.bind('<<ComboboxSelected>>',self.sync)
        label(r,'秒').pack(side='right',padx=3); self.rate.pack(side='right')
        tk.Checkbutton(r,text='自动刷新',variable=self.auto,bg=BG,font=(FONT,10),command=self.sync).pack(side='right',padx=6)
        cards=row(page,BG,10); self.values=[]
        for i,(name,unit,key,scale,color) in enumerate(METRICS):
            cards.columnconfigure(i,weight=1,uniform='value')
            card=tk.Frame(cards,bg=WHITE); card.grid(row=0,column=i,sticky='nsew',padx=4)
            tk.Frame(card,height=3,bg=color).pack(fill='x')
            label(card,name+'   /   '+unit,10,color,True).pack(anchor='w',padx=14,pady=(10,0))
            val=label(card,'—',22,INK,True);val.pack(anchor='w',padx=14,pady=(0,10))
            self.values.append(val)
        panel=tk.Frame(page,bg=WHITE,padx=16,pady=6); panel.pack(fill='both',expand=True,padx=4)
        r=row(panel);left(label(r,'历史趋势',12,INK,True))
        self.metric=combo(r,[m[0] for m in METRICS]);self.metric.bind('<<ComboboxSelected>>',self.draw)
        self.range=combo(r,['最近 5 分钟','最近 30 分钟','最近 2 小时'],13);self.range.bind('<<ComboboxSelected>>',self.draw)
        self.stats=label(r,'',10,MUTED);self.stats.pack(side='right')
        self.canvas=tk.Canvas(panel,bg=WHITE,highlightthickness=0,height=175)
        self.canvas.pack(fill='both',expand=True);self.canvas.bind('<Configure>',self.draw)
        self.soil=label(page,'RS485_1   ·   土壤通道未启用',10,MUTED,anchor='w')
        self.soil.pack(fill='x',padx=6,pady=6)
        r=row(page,BG,2)
        self.record_btn=left(btn(r,'开始记录',self.record))
        self.count=label(r,'本次记录  0 条',10,INK,anchor='w')
        self.count.pack(fill='x',padx=6)
    def draw(self,*_):
        c=self.canvas;c.delete('all');w=c.winfo_width();h=c.winfo_height()
        if w<150 or h<80:return
        i=self.metric.current();color=METRICS[i][4]
        start=time.time()-[300,1800,7200][self.range.current()]
        pts=[(t,v[i]) for t,v in self.points if t>=start]
        if not pts:
            self.stats.config(text='');c.create_text(w/2,h/2,text='等待有效采样',fill=MUTED,font=(FONT,12));return
        vals=[v for t,v in pts];lo=min(vals);hi=max(vals)
        self.stats.config(text=f'最低  {lo:g}      平均  {sum(vals)/len(vals):.2f}      最高  {hi:g}   {METRICS[i][1]}')
        pad=max((hi-lo)*.14,1/METRICS[i][3]);lo-=pad;hi+=pad
        t0=pts[0][0]; dt=max(10,pts[-1][0]-t0)
        for j in range(5):
            y=14+j*(h-52)/4;x=72+j*(w-115)/4
            c.create_line(72,y,w-43,y,fill='#e6edf2')
            c.create_text(64,y,text=f'{hi-j*(hi-lo)/4:.2f}',anchor='e',fill=MUTED)
            c.create_text(x,h-16,text=datetime.fromtimestamp(t0+dt*j/4).strftime('%H:%M:%S'),fill=MUTED)
        xy=[(72+(t-t0)*(w-115)/dt,14+(hi-v)*(h-52)/(hi-lo)) for t,v in pts]
        if len(xy)>1:c.create_line(*xy,fill=color,width=2)
        x,y=xy[-1];c.create_oval(x-4,y-4,x+4,y+4,fill=color,outline=WHITE)

    def panel(self,page,title):
        f=tk.Frame(self.tabs[page],bg=WHITE,padx=18,pady=12)
        f.pack(fill='x',pady=5)
        label(f,title,12,INK,True).pack(anchor='w')
        return f
    def cloud(self):
        f=self.panel('服务器上传','上传气象数据到服务器')
        label(f,'填写服务器提供的连接信息。首次使用可保留默认端口、主题和间隔。',10,MUTED).pack(anchor='w',pady=4)
        grid=tk.Frame(f,bg=WHITE);grid.pack(fill='x',pady=4)
        self.fields={}
        for i,(k,title,default) in enumerate([
            ('host','服务器 IP 或域名',''),('port','端口','1883'),
            ('user','用户名',''),('password','密码',''),
            ('topic','上传主题','weather/data'),('interval','每隔多少秒上传','60'),
            ('client','客户端 ID','')]):
            y,x=divmod(i,2);x*=2
            label(grid,title,10,INK,True).grid(row=y,column=x,sticky='w',padx=(6,12),pady=7)
            entry=ttk.Entry(grid,font=(FONT,11),show='*' if k=='password' else '')
            entry.grid(row=y,column=x+1,sticky='ew',padx=(0,20),pady=7,ipady=2)
            grid.columnconfigure(x+1,weight=1)
            entry.insert(0,default); self.fields[k]=entry
        label(grid,'留空自动生成，指定设备编号时再填。',10,MUTED).grid(row=3,column=2,columnspan=2,sticky='w')
        label(f,'普通 MQTT（未加密）  ·  匿名服务器可留空账号密码  ·  4G 必须能访问此地址',10,'#95521a').pack(anchor='w',pady=4)
        r=row(f)
        self.cloud_buttons=[]
        for text,op in [('配置并开始上传','start'),('检查连接','check'),('停止定时上传','stop')]:
            self.cloud_buttons.append(left(btn(r,text,lambda a=op:self.cloud_action(a),op=='start')))
        f=self.panel('服务器上传','连接与上传状态')
        self.result=label(f,'连接设备后点击“检查连接”，查看 4G、服务器和定时发送状态。',11,TEAL,True,justify='left',wraplength=850)
        self.result.pack(anchor='w',pady=6)
        label(f,'设置保存在设备中，关闭电脑也会继续上传。停止发送会保留服务器配置。',10,MUTED).pack(anchor='w')
        label(f,'服务器实际收件请查看对应主题。设置期间请保持供电和 USB 连接。',10,MUTED).pack(anchor='w')
    def cloud_lock(self,busy):
        self.cloud_busy=busy
        for w in self.cloud_buttons+[self.conn]+list(self.fields.values()):
            w.config(state='disabled' if busy else 'normal')
    def cloud_action(self,action):
        if not self.link or not self.link.ready.is_set() or self.link.stop.is_set():
            self.result.config(text='请先点击右上方的“连接设备”。',fg='#ac4829')
            return
        if self.cloud_busy:return
        if not self.link.is_alive():
            self.result.config(text='串口连接已失效，请重新连接。',fg='#ac4829')
            return
        d={}
        if action=='start':
            try:d=validate({k:v.get() for k,v in self.fields.items()})
            except SetupError as e:
                self.result.config(text=str(e),fg='#ac4829')
                return
            prompt=(f"服务器    {d['host']}:{d['port']}\n主题    {d['topic']}\n每 {d['interval']} 秒上传一次气象数据。\n\n"
                    "这会替换模块通道 4 的服务器设置并重启通信模块，现有连接会短暂中断。"
                    "普通 MQTT 不加密，账号密码和数据会经网络明文传送。确认开始？")
            if not messagebox.askyesno('确认上传目标',prompt):return
            for k in ('client','host','topic'):
                self.fields[k].delete(0,'end');self.fields[k].insert(0,d[k])
            self.fields['password'].delete(0,'end')
        try:self.link.tasks.put_nowait((action,d))
        except queue.Full:return self.note('设备忙，请稍后重试')
        self.cloud_lock(True)
        self.result.config(text='正在读取设备，请稍候…',fg=TEAL)
    def settings(self):
        self.forms={}
        for i,(key,name,pins) in enumerate([('soil','土壤传感器','CN3   /   USART1   ·   PB14   PB15   PA12'),
                                            ('weather','气象百叶箱','CN4   /   USART3   ·   PD8   PD9   PD12')],1):
            f=self.panel('RS485 设置',f'RS485_{i}    {name}')
            label(f,pins,10,MUTED).pack(anchor='w',pady=5)
            r=row(f)
            en=combo(r,['停用','启用'],6);en.current(i-1)
            left(label(r,'地址'));addr=left(ttk.Spinbox(r,from_=1,to=254,width=5));addr.set(1)
            left(label(r,'波特率'));baud=combo(r,[4800,9600,19200,38400,57600,115200,2400,1200],8)
            left(label(r,'周期 / ms'));period=left(ttk.Spinbox(r,from_=1000,to=60000,increment=500,width=8));period.set(2000)
            self.forms[key]=(en,addr,baud,period)
            btn(r,'应用配置',lambda k=key,n=i:self.apply(k,n),True).pack(side='right')
        r=row(self.tabs['RS485 设置'],BG)
        left(btn(r,'回读配置',lambda:self.send('config')))
        left(label(r,'仅改变单片机轮询参数，重启恢复默认。应用后该通道计数清零，不修改传感器。',10,MUTED))
        self.busmsg=label(self.tabs['RS485 设置'],'',10,TEAL);self.busmsg.pack(anchor='w')
    def apply(self,key,n):
        en,addr,baud,period=self.forms[key]
        try:
            a,b,t=int(addr.get()),int(baud.get()),int(period.get())
            if not(1<=a<=254 and 1000<=t<=60000):raise ValueError
        except ValueError:return self.note('地址 1–254，周期 1000–60000 ms')
        self.send(f'bus {n} {en.current()} {a} {b} {t}')
    def modem(self):
        f=self.panel('4G 与 MQTT','ML307C   /   双串口调试')
        r=row(f); left(label(r,'模块串口'))
        self.uart=combo(r,['UART5','UART4'],8)
        self.baud=combo(r,[115200,57600,38400,19200,9600,4800],9)
        left(btn(r,'切换串口',lambda:self.send('port '+self.uart.get()[-1])))
        left(btn(r,'设置 MCU 侧波特率',lambda:self.send('baud '+self.baud.get())))
        left(btn(r,'当前状态',lambda:self.send('status')))
        r=row(f)
        for title,cmd in [('版本','at ATI'),('信号','at AT+CSQ?'),('入网','at AT+CEREG?'),('MQTT 通道 4','at AT+DTUSTATE=4'),('读取缓存','read')]:
            left(btn(r,title,lambda s=cmd:self.send(s)))
        r=row(f)
        self.at=left(ttk.Entry(r,width=56,font=('Consolas',11)));self.at.insert(0,'AT')
        self.at.bind('<Return>',lambda e:self.send('at '+self.at.get().strip()))
        left(btn(r,'发送 AT',lambda:self.send('at '+self.at.get().strip()),True))
        r=row(f)
        left(btn(r,'预览 JSON',lambda:self.send('weather')))
        left(btn(r,'单次上报',self.publish,True))
        left(label(r,'固定 UART5 · 通道 4 · 主题 1    发送结果需在订阅端确认',9,MUTED))
        self.radio=self.textarea(self.tabs['4G 与 MQTT'])
    def publish(self):
        if messagebox.askyesno('确认上报','向 ML307C 当前配置的通道 4 发送一条真实气象数据？\n请先核对目标服务器、主题和连接状态。'):
            self.send('weather_send')
    def textarea(self,page):
        t=scrolledtext.ScrolledText(page,bg=INK,fg='#dbeef7',font=('Consolas',11),wrap='word',
                                    padx=14,pady=12,relief='flat',state='disabled',height=6)
        t.pack(fill='both',expand=True,pady=6)
        return t
    def terminal(self):
        f=self.tabs['串口终端'];r=row(f,BG,3)
        for cmd in ['help','info','config','sensors','weather','status','read']:
            left(btn(r,'@'+cmd,lambda c=cmd:self.send(c)),2)
        btn(r,'清空',lambda:self.log(self.term,'',True)).pack(side='right')
        btn(r,'保存日志',self.save_log).pack(side='right',padx=6)
        r=tk.Frame(f,bg=BG);r.pack(side='bottom',fill='x',pady=6)
        left(label(r,'命令',10,INK,True))
        self.entry=ttk.Entry(r,font=('Consolas',12));self.entry.pack(side='left',fill='x',expand=True,padx=8)
        self.entry.insert(0,'@help');self.entry.bind('<Return>',self.submit)
        for event,d in [('<Up>',-1),('<Down>',1)]:
            self.entry.bind(event,lambda e,x=d:self.recall(x))
        left(btn(r,'发送 ↵',self.submit,True))
        self.term=self.textarea(f)
        self.log(self.term,'支持 @ 命令或直接输入 AT 指令。↑ ↓ 选择历史命令。自动轮询不刷屏。')
    def recall(self,d):
        self.pos=max(0,min(len(self.history),self.pos+d))
        self.entry.delete(0,'end')
        if self.pos<len(self.history):self.entry.insert(0,self.history[self.pos])
    def submit(self,*_):
        cmd=self.entry.get().strip()
        if not cmd:return
        self.history.append(cmd);self.pos=len(self.history);self.entry.delete(0,'end')
        cmd=cmd.removeprefix('@')
        if cmd=='weather_send':return self.publish()
        self.send('at '+cmd if cmd.startswith('AT') else cmd)
    def diagnostics(self):
        f=self.panel('设备诊断','STM32H7B0   /   运行状态')
        self.details=label(f,'等待设备连接',11,MUTED,justify='left');self.details.pack(anchor='w',pady=12)
        r=row(f)
        for title,cmd in [('刷新设备信息','info'),('通信测试','ping'),('校验四套字库','#crc')]:
            left(btn(r,title,lambda c=cmd:self.send(c)))
        left(label(r,'字库校验只读，执行期间暂停轮询。',9,MUTED))
        self.diag=self.textarea(self.tabs['设备诊断'])
    def log(self,t,s,clear=False):
        t.config(state='normal')
        if clear:t.delete('1.0','end')
        else:
            t.insert('end',stamp()[11:]+'   '+s.strip()+'\n')
            if int(t.index('end-1c').split('.')[0])>2000:t.delete('1.0','101.0')
            t.see('end')
        t.config(state='disabled')
    def record(self):
        if self.record_path:
            self.note('已停止写入 '+self.record_path)
            self.record_path=None
            self.record_btn.config(text='开始记录',fg=INK)
            return
        path=filedialog.asksaveasfilename(defaultextension='.csv',initialfile=datetime.now().strftime('H7_live_%Y%m%d_%H%M%S.csv'))
        if path:
            try:save_rows(path,[])
            except OSError as e:return self.note(e)
            self.record_path=path
            self.record_btn.config(text='停止记录',fg='#bb432e')
            self.note('正在记录 '+path)
    def export(self):
        if not self.rows:return self.note('暂无有效记录')
        path=filedialog.asksaveasfilename(defaultextension='.csv',initialfile=datetime.now().strftime('H7_%Y%m%d_%H%M%S.csv'))
        if path:
            if path==self.record_path:return self.note('请选择另一个文件，避免覆盖正在记录的数据')
            try:save_rows(path,self.rows);self.note('已导出 '+path)
            except OSError as e:self.note(e)
    def save_log(self):
        path=filedialog.asksaveasfilename(defaultextension='.txt',initialfile='H7_console.txt')
        if path:
            try:
                with open(path,'w',encoding='utf8') as f:f.write(self.term.get('1.0','end'))
                self.note('已保存 '+path)
            except OSError as e:self.note(e)
    def sample(self,d):
        now=stamp();self.updated=time.monotonic()
        for key,fields in [('weather',METRICS),('soil',SOIL)]:
            obj=d.get(key)
            if not obj:
                if key=='soil':self.soil.config(text='RS485_1   ·   土壤通道未启用')
                continue
            st=obj['status']; ok=st=='ok'
            desc={'ok':'正常','wait':'等待','timeout':'超时','crc':'CRC 错误','frame':'帧错误',
                  'off':'已停用','exception':'异常码 '+str(obj['ex']),'uart':'串口错误'}.get(st,st)
            state=f'{desc}   ·   成功 {obj["good"]}   失败 {obj["failed"]}'
            if key=='weather':
                self.health.config(text='气象站   /   '+state,fg=TEAL if ok else '#b44929')
                if not ok:
                    for l in self.values:l.config(text='—')
            elif not ok:self.soil.config(text='土壤   /   '+state)
            if not ok:continue
            vals=[obj[m[2]]/m[3] if m[3]!=1 else obj[m[2]] for m in fields]
            token=(obj['good'],obj['last_ms'])
            fresh=self.last.get(key)!=token
            if key=='weather':
                for l,v in zip(self.values,vals):l.config(text=str(v))
                if fresh:self.points.append((time.time(),vals));self.draw()
                data=vals+['']*9
            else:
                self.soil.config(text='土壤   /   '+'    '.join(f'{m[0]} {v}{m[1]}' for m,v in zip(fields,vals))+'   NPK暂存 '+str(obj['npk_stored']))
                data=['']*5+vals+obj['npk_stored']
            if fresh:
                self.last[key]=token
                record=[now,key,*token,*data]
                self.rows.append(record)
                if self.record_path:
                    try:
                        with open(self.record_path,'a',encoding='utf8',newline='') as f:csv.writer(f).writerow(record)
                    except OSError as e:
                        self.record()
                        self.note('记录已中断 '+str(e))
        self.count.config(text=f'缓存 {len(self.rows):,} 条   /   上限 50,000     ·     最近刷新 {now}     ·     关闭前请导出需要保留的记录')
    def dispatch(self,cmd,st,raw):
        s=raw.decode('utf8','replace').strip()
        if cmd in ('#step','#cloud'):
            self.result.config(text=s,fg=TEAL if st=='OK' else '#ac4829')
            self.note(s)
            if cmd=='#cloud':self.cloud_lock(False)
            return
        if cmd=='#retry':
            self.cloud_lock(False)
            self.state.config(text='●  等待重连')
            self.note(s)
            return
        if cmd=='#closed':
            self.cloud_lock(False)
            self.result.config(text='设备已断开。重新连接后请检查状态。',fg=MUTED)
            self.title('H7 Field Station   /   未连接')
            self.link=None;self.conn.config(text='连接设备',state='normal');self.port.config(state='readonly')
            self.state.config(text='●  未连接',fg='#aec4d5')
            self.health.config(text='气象站   /   已断开',fg=MUTED)
            self.soil.config(text='土壤   /   已断开')
            self.details.config(text='未连接')
            for l in self.values:l.config(text='—')
            return
        text=f'@{cmd}   [{st}]   {s}'
        if 'MQTTAUTH' in text.upper():text='MQTT 登录信息已隐藏   ['+st+']'
        if cmd!='sensors' or st!='OK' or self.manual:
            self.log(self.term,text);self.note(text)
        if cmd=='sensors':self.manual=False
        if cmd in ('info','ping','#crc','#error'):self.log(self.diag,text)
        if cmd.split()[0] in ('at','read','weather_send','weather','status','port','baud'):
            self.log(self.radio,text)
        if st!='OK':return
        if cmd=='info':
            d=json.loads(s)
            self.title('H7 Field Station   /   '+self.port.get()+'   ·   LSTY_H7_4G')
            self.state.config(text='●  '+self.port.get()+' 已连接',fg='#74e2c6')
            self.uart.set('UART'+str(d['uart']));self.baud.set(str(d['baud']))
            self.details.config(text=f'{d["board"]}     ·     {d["cpu_mhz"]} MHz     ·     运行 {d["tick_ms"]/1000:.1f} s     ·     控制台 v{d["console"]}\n'
                f'Flash JEDEC   {d["jedec"]}      /      UART{d["uart"]}   {d["baud"]} bps      /      模块接收丢失计数   {d["rx_loss"]}')
        elif cmd=='config' or cmd.startswith('bus '):
            for k,(enabled,addr,baud,period) in json.loads(s).items():
                a,b,c,d=self.forms[k];a.current(enabled);b.set(addr);c.set(baud);d.set(period)
            self.busmsg.config(text='已回读设备参数   '+stamp())
            if cmd.startswith('bus '):self.last.pop('weather' if cmd.startswith('bus 2 ') else 'soil',None)
        elif cmd=='sensors':self.sample(json.loads(s))
    manual=False
    def pump(self):
        try:
            while self.link:
                try:event=self.link.events.get_nowait()
                except queue.Empty:break
                self.dispatch(*event)
            if self.link and self.updated and time.monotonic()-self.updated>max(5,self.link.interval*2+1):
                self.health.config(text='气象站   /   刷新已暂停或超时，显示上次读数',fg='#b44929')
        except Exception as e:self.note('响应解析异常  '+str(e))
        finally:self.after(80,self.pump)

if __name__=='__main__':
    import ctypes
    ctypes.windll.user32.SetProcessDPIAware()
    import sys
    app=Station()
    if '--manual' not in sys.argv:
        matches=[p.device for p in comports() if p.vid==0x483 and p.pid==0x3754]
        if len(matches)==1:
            app.port.set(matches[0])
            app.after(250,app.toggle)
    if '--cloud' in sys.argv:app.show('服务器上传')
    app.mainloop()
