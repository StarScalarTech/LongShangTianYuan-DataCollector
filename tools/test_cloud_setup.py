"""Offline exercise of successful provisioning and rollback, no serial device."""
import copy,json
from unittest.mock import patch
import cloud_setup as c
def test():
 base={'DTUTASK':'0,"SOCK"','MQTT':'"oldserver",1883','MQTTAUTH':'"previous","a","b",""',
       'MQTTPLATFORM':'"normal"','DTUREG':'0,"",""','DTUHEART':'0,0,"",""','MQTTWILL':'0,"",1,0,""'}
 for k in ('MQTTPUB','MQTTSUB'):base[k]={i:'"old",1' if i==1 else '"",0' for i in range(1,9)}
 d=c.validate(dict(host='example.org',topic='',client='',user='test',password='dummy',port='1883',interval='60'))
 for fail in ('','auth','timeout'):
  state=copy.deepcopy(base)
  timer=[0];story=[]
  def req(p,cmd):
   if cmd=='upload hold':return 'OK',b'pause'
   if cmd=='backup save':return 'OK',b'{"state":"verified"}'
   if cmd.startswith('upload'):
    if ' ' in cmd:timer[0]=int(cmd.split()[1])
    return 'OK',json.dumps(dict(seconds=timer[0],sent=1,skipped=0)).encode()
   if cmd=='sensors':return 'OK',b'{"weather":{"status":"ok"}}'
   if cmd=='info':return 'OK',b'{"baud":115200}'
   ans=''
   if cmd=='at AT+CEREG?':ans='+CEREG: 1'
   elif cmd=='at AT+DTUSTATE=4':ans='+DTUSTATE: 4,'+('0' if fail=='timeout' else '1')
   elif '=' in cmd:
    k,arg=cmd[6:].split('=',1)
    if arg=='4?':
     ans='+'+k+': 4'
     if isinstance(state[k],dict):ans+=''.join('\r\n'+str(i)+','+v for i,v in state[k].items())
     else:ans+=','+state[k]
    elif fail=='auth' and k=='MQTTAUTH' and 'dummy' in arg:return 'OK',b'ERROR'
    elif isinstance(state[k],dict):state[k][1]=arg[4:]
    else:state[k]=arg[2:]
   return 'OK',('\r\n'+ans+'\r\nOK\r\n').encode()
  with patch.object(c,'request',req),patch.object(c.time,'sleep'),patch.object(c.time,'monotonic',side_effect=range(1000)):
   try:
    msg=c.wizard(None,'start',d,story.append)
    assert not fail and timer[0]==60 and state['DTUTASK']=='1,"MQTT"'
    c.wizard(None,'stop',{},story.append)
    assert timer[0]==0
   except c.SetupError as e:
    assert fail and '已恢复' in str(e) and state==base and timer[0]==0,str(e)
  assert 'dummy' not in str(story)
  print(fail or 'start/stop','passed')
if __name__=='__main__':test()
