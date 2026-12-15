"""Single-channel MQTT provisioning. Credentials never enter the UI event queue."""
import csv,ipaddress,json,re,secrets,time
from ml307c_console import request

class SetupError(Exception): pass

def validate(values):
    d=values.copy()
    host=d['host'].strip().removeprefix('mqtt://')
    try:
        a=ipaddress.ip_address(host)
        if a.is_unspecified or a.is_loopback or a.is_multicast:
            raise SetupError('请填写 4G 网络能访问的服务器地址，不能使用本机回环地址。')
    except ValueError:
        if host.lower()=='localhost' or re.fullmatch('[0-9.]+',host) or not all(
                re.fullmatch(r'[a-zA-Z0-9](?:[a-zA-Z0-9-]{0,61}[a-zA-Z0-9])?',v) for v in host.split('.')):
            raise SetupError('地址请只填 IP 或域名，端口单独填写。当前仅支持普通 MQTT。')
    d['host']=host
    d['client']=d['client'].strip() or 'h7-'+secrets.token_hex(6)
    d['topic']=d['topic'].strip() or 'weather/data'
    for key in ['host','topic','client','user','password']:
        value=d[key]
        if not value.isascii() or not value.isprintable() or any(c in value for c in ('"',',','\\','<#')):
            raise SetupError('参数请使用可打印英文字符，不含双引号、逗号、反斜杠或模块占位符。')
    if any(c in d['topic'] for c in '+#'):raise SetupError('上传主题不能含 + 或 #。')
    if d['password'] and not d['user']:raise SetupError('使用密码时请同时填写用户名。')
    for key,low,high in [('port',1,65535),('interval',5,86400)]:
        try:d[key]=int(d[key])
        except ValueError:raise SetupError('请输入数字端口和上传间隔。')
        if not low<=d[key]<=high:raise SetupError('端口范围 1–65535，间隔 5–86400 秒。')
    if d['port']==8883:raise SetupError('此向导仅支持普通 MQTT，不能连接常用的 TLS 端口 8883。')
    if any(len(cmd)>380 for cmd in settings(d)):raise SetupError('地址、主题或认证信息过长。')
    return d

def settings(d):
    return ['AT+MQTTPLATFORM=4,"normal"',
            'AT+MQTT=4,"{host}",{port}'.format(**d),
            'AT+MQTTAUTH=4,"{client}","{user}","{password}",""'.format(**d),
            'AT+MQTTPUB=4,1,"{topic}",1'.format(**d),'AT+MQTTSUB=4,1,"",0']

def parse(raw,key):
    rows={}
    for line in raw.splitlines():
        line=line.strip()
        if line.startswith('+'+key+':'):line=line.partition(':')[2].strip()
        if re.match(r'^\d+\s*,',line):
            num,*fields=next(csv.reader([line],skipinitialspace=True))
            rows[int(num)]=fields
    return rows

def wizard(p,action,d,notify):
    def ask(cmd):
        status,b=request(p,cmd)
        if status!='OK':raise SetupError('设备没有完成指令，请检查串口、模块和传感器。')
        return b.decode('ascii','replace')
    def at(cmd):
        raw=ask('at '+cmd)
        if 'OK' not in raw.split():raise SetupError('模块未接受 '+re.split('[=?]',cmd)[0]+'，请检查参数。')
        return raw
    def get(k):
        rows=parse(at('AT+'+k+'=4?'),k)
        if k in ('MQTTPUB','MQTTSUB'):
            if set(rows)!=set(range(1,9)):raise SetupError('无法核对完整的主题列表。')
            return rows
        if 4 not in rows:raise SetupError('无法读取通道 4 的 '+k+' 设置。')
        return rows[4]
    def online():
        return parse(at('AT+DTUSTATE=4'),'DTUSTATE').get(4)==['1']
    def wait_ready(require_online):
        time.sleep(5)
        until=time.monotonic()+38
        while time.monotonic()<until:
            try:
                if not require_online:
                    at('AT')
                    return
                if online():return
            except SetupError:pass
            time.sleep(1)
        raise SetupError('连接超时，请检查公网可达性、端口、账号、密码和客户端 ID。')
    if action=='stop':
        plan=json.loads(ask('upload 0'))
        if plan['seconds']:raise SetupError('停用失败，请回读状态。')
        return '已停止定时发送，保留服务器设置和模块连接。'
    ask('port 5')
    if json.loads(ask('info'))['baud']!=115200:ask('baud 115200')
    plan=json.loads(ask('upload'))
    plan_before=plan['seconds']
    if action=='check':
        notify('正在检查网络和服务器连接…')
        task=get('DTUTASK')
        net=at('AT+CEREG?')
        csq=at('AT+CSQ?')
        sig=re.search(r'CSQ:\s*(\d+)',csq)
        registered=bool(re.search(r'CEREG:\s*(?:\d+,)?[15]\s*(?:\r|\n|$)',net))
        connected=task==['1','MQTT'] and online()
        where='未启用 MQTT'
        if task==['1','MQTT']:
            h,port=get('MQTT')[:2]
            where=f'{h}:{port}   /   {get("MQTTPUB")[1][0]}'
        return ('4G '+('已注册' if registered else '未注册')+'    信号 '+(sig[1] if sig and sig[1]!='99' else '未知')+
                '    服务器'+('已连接' if connected else '未连接')+'    '+where+'\n'+summary(plan))
    notify('1 / 4   检查气象读数、物联网卡和现有配置…')
    weather=json.loads(ask('sensors'))['weather']
    if weather['status']!='ok':raise SetupError('气象站暂时没有有效读数，请检查 RS485_2。')
    if not re.search(r'CEREG:\s*(?:\d+,)?[15]\s*(?:\r|\n|$)',at('AT+CEREG?')):
        raise SetupError('4G 尚未注册，请检查物联网卡、信号和流量。')
    keys=['DTUTASK','MQTTPLATFORM','MQTT','MQTTAUTH','MQTTPUB','MQTTSUB']
    old={k:get(k) for k in keys}
    if old['DTUTASK'][0]=='1' and old['DTUTASK'][1]!='MQTT':
        raise SetupError('通道 4 已用于其他业务，未修改。')
    if any(get(k)[0]!='0' for k in ['MQTTWILL','DTUREG','DTUHEART']) or any(
            old['MQTTSUB'][i][0] for i in range(2,9)):
        raise SetupError('通道存在自定义订阅、遗嘱、注册包或心跳，请先在高级设置中核对。')
    def undo_cmd(k):
        a=old[k]
        if k in ['MQTTPUB','MQTTSUB']:args=f'1,"{a[1][0]}",{a[1][1]}'
        elif k=='MQTT':args=f'"{a[0]}",{a[1]}'
        elif k=='DTUTASK':args=f'{a[0]},"{a[1]}"'
        else:args=','.join('"'+x+'"' for x in a)
        return 'AT+'+k+'=4,'+args
    undo=[undo_cmd(k) for k in keys[1:]+keys[:1]]
    if any(len(x)>380 or not x.isprintable() for x in undo):raise SetupError('原配置无法安全备份，已取消。')
    committed=False
    disable='AT+DTUTASK=4,0,"SOCK"'
    try:
        ask('upload hold')
        notify('2 / 4   设置服务器和登录信息…')
        for cmd in [disable]+settings(d):at(cmd)
        if (get('MQTT')[:2]!=[d['host'],str(d['port'])] or
            get('MQTTAUTH')!=[d['client'],d['user'],d['password'],''] or
            get('MQTTPUB')[1]!=[d['topic'],'1'] or get('MQTTSUB')[1][0] or
            get('MQTTPLATFORM')!=['normal']):
            raise SetupError('配置回读不一致，可能存在长度限制或特殊字符。')
        at('AT+DTUTASK=4,1,"MQTT"')
        notify('3 / 4   模块重新入网，等待服务器接受登录…')
        at('AT+RESET')
        wait_ready(True)
        notify('4 / 4   已连接，正在启动定时上传…')
        seconds=d['interval']
        notify('正在把已验证的服务器配置备份到板载 Flash…')
        backup=json.loads(ask('backup save'))
        if backup.get('state') not in ('verified','degraded'):
            raise SetupError('服务器配置备份未通过校验。')
        committed=True
        plan=json.loads(ask(f'upload {seconds}'))
        if plan['seconds']!=seconds:raise SetupError('板端未保存上传间隔。')
        warning='' if backup.get('copies')==2 else '服务器配置只有一份有效副本，设备将自动重试。\n'
        return warning+'已连接 '+d['host']+'    主题 '+d['topic']+'    客户端 '+d['client']+'\n'+summary(plan)
    except Exception as reason:
        if committed:
            raise SetupError('新服务器已保存，但周期设置未确认。请回读周期，若仍处于临时暂停，3 分钟后会重新加载已保存计划。') from None
        notify('设置未完成，正在恢复原配置，请勿断开设备…')
        try:
            ask('upload hold')
            for cmd in [disable]+undo:at(cmd)
            at('AT+RESET')
            wait_ready(False)
            if any(get(k)!=old[k] for k in keys):raise SetupError('回读失败')
            ask('upload '+str(plan_before))
        except Exception:
            raise SetupError('自动恢复未能确认，请重新连接并检查服务器和定时发送状态。') from None
        raise SetupError((str(reason) if isinstance(reason,SetupError) else '通信异常。')+' 已恢复原设置。') from None

def summary(plan):
    if not plan['seconds']:return '定时上传未开启'
    return f'每 {plan["seconds"]} 秒发送    已交给模块 {plan["sent"]} 条    等待新数据 {plan["skipped"]} 次'
