"""Offline regression for ST-LINK renumbering without replaying writes."""
import types, time, unittest
from unittest.mock import patch
import station

class Recovery(unittest.TestCase):
    def test_reconnect(self):
        port=types.SimpleNamespace(vid=0x483,pid=0x3754,device='COM13',serial_number='A')
        log=[]
        link=station.Link('COM13')
        def request(p,cmd):
            log.append(cmd)
            if cmd=='info':
                return 'OK',b'{"board":"LSTY_H7_4G","console":2}'
            if cmd=='config' and log.count('config')==1:
                link.tasks.put('write')
                port.device='COM99'
                raise OSError()
            if cmd=='sensors': link.stop.set()
            return 'OK',b'{}'
        with patch.object(station,'comports',return_value=[port]), patch.object(station.serial,'Serial') as ser, patch.object(station,'request',request):
            link.start()
            link.join(7)
            link.stop.set()
            self.assertEqual(log,['info','config','info','config','sensors'])
            self.assertEqual([x.args for x in ser.call_args_list],[('COM13',1000000),('COM99',1000000)])
if __name__=='__main__': unittest.main()
